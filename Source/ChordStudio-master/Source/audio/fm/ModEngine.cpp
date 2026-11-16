#include "ModEngine.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace cs::fm
{
    namespace
    {
        float clampf (float v, float lo, float hi)
        {
            return v < lo ? lo : (v > hi ? hi : v);
        }

        float waveValue (int wave, float phase, float sampleHold)
        {
            switch (wave)
            {
                case 1: return 4.0f * std::fabs (phase - 0.5f) - 1.0f;       // triangle
                case 2: return 1.0f - 2.0f * phase;                          // saw down
                case 3: return 2.0f * phase - 1.0f;                          // saw up
                case 4: return phase < 0.5f ? 1.0f : -1.0f;                  // square
                case 5: return sampleHold;                                   // sample & hold
                case 0:
                default: return std::sin (2.0f * 3.14159265358979f * phase); // sine
            }
        }
    }

    void ModConfig::reset()
    {
        macros = { 0.0f, 0.0f, 0.0f, 0.0f };
        lfos = {};
        envs = {};
        slots = {};
        numSlots = 0;
    }

    std::string ModConfig::serialize() const
    {
        std::ostringstream o;
        o << "v1";

        for (float m : macros) o << ' ' << m;

        for (const auto& l : lfos)
            o << ' ' << l.wave << ' ' << l.rateHz << ' ' << l.depth << ' ' << l.delay
              << ' ' << l.fade << ' ' << (l.sync ? 1 : 0);

        for (const auto& e : envs)
            o << ' ' << e.attack << ' ' << e.decay << ' ' << e.sustain << ' ' << e.release;

        o << ' ' << numSlots;

        for (int i = 0; i < numSlots; ++i)
            o << ' ' << slots[(size_t) i].source << ' ' << slots[(size_t) i].dest
              << ' ' << slots[(size_t) i].amount;

        return o.str();
    }

    bool ModConfig::deserialize (const std::string& text)
    {
        std::istringstream in (text);
        std::string tag;

        if (! (in >> tag) || tag != "v1")
            return false;

        ModConfig parsed;

        for (float& m : parsed.macros)
            if (! (in >> m)) return false;

        for (auto& l : parsed.lfos)
        {
            int sync = 0;
            if (! (in >> l.wave >> l.rateHz >> l.depth >> l.delay >> l.fade >> sync))
                return false;
            l.sync = sync != 0;
        }

        for (auto& e : parsed.envs)
            if (! (in >> e.attack >> e.decay >> e.sustain >> e.release))
                return false;

        int slotCount = 0;
        if (! (in >> slotCount) || slotCount < 0 || slotCount > kMaxModSlots)
            return false;

        parsed.numSlots = slotCount;

        for (int i = 0; i < slotCount; ++i)
        {
            auto& s = parsed.slots[(size_t) i];
            if (! (in >> s.source >> s.dest >> s.amount))
                return false;
        }

        *this = parsed;
        return true;
    }

    ModEngine::ModEngine()
    {
        for (auto& v : smoothedOpLevel) v = 1.0f;
        for (auto& v : smoothedOpRatio) v = 1.0f;
    }

    void ModEngine::prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        reset();
    }

    void ModEngine::reset()
    {
        lfoPhase = {};
        lfoSampleHold = {};
        lfoElapsed = {};
        lfoValue = {};
        envValue = {};
        envStage = {};
        envLevel = {};
        gate = false;
        velocity = 0.0f;
        keyTrack = 0.0f;
        randomValue = 0.0f;
        modWheel = 0.0f;
        aftertouch = 0.0f;

        for (auto& v : smoothedOpLevel) v = 1.0f;
        for (auto& v : smoothedOpRatio) v = 1.0f;
        smoothedAmp = 1.0f;
    }

    void ModEngine::setConfig (const ModConfig& newConfig)
    {
        publishedConfig = newConfig;

        const int active = cfgActive.load();
        int next = -1;

        for (int i = 0; i < 3; ++i)
        {
            const int candidate = (cfgLastPending + 1 + i + 3) % 3;

            if (candidate != active && candidate != cfgLastPending)
            {
                next = candidate;
                break;
            }
        }

        if (next < 0)
            next = (cfgLastPending + 1) % 3;

        cfgBuffers[(size_t) next] = newConfig;
        cfgLastPending = next;
        cfgPending.store (next);
        cfgPendingFlag.store (true);
    }

    void ModEngine::setMacro (int index, float value)
    {
        if (index < 0 || index >= kNumMacros)
            return;

        publishedConfig.macros[(size_t) index] = clampf (value, 0.0f, 1.0f);
        setConfig (publishedConfig);
    }

    void ModEngine::setModWheel (float value) { modWheel = clampf (value, 0.0f, 1.0f); }
    void ModEngine::setAftertouch (float value) { aftertouch = clampf (value, 0.0f, 1.0f); }

    void ModEngine::noteOn (float velocity01, int midiNote)
    {
        velocity = clampf (velocity01, 0.0f, 1.0f);
        keyTrack = clampf ((midiNote - 60) / 36.0f, -1.0f, 1.0f);

        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        randomValue = (rng / (float) 0xFFFFFFFFu) * 2.0f - 1.0f;

        gate = true;
        lfoElapsed = {};

        // Reset the phase of any LFO configured to sync on note-on.
        {
            const ModConfig& cfg = cfgBuffers[(size_t) cfgActive.load()];

            for (int i = 0; i < kNumModLfos; ++i)
                if (cfg.lfos[(size_t) i].sync)
                    lfoPhase[(size_t) i] = 0.0f;
        }

        for (int i = 0; i < kNumModEnvs; ++i)
            envStage[(size_t) i] = 1;
    }

    void ModEngine::noteOff()
    {
        gate = false;

        for (int i = 0; i < kNumModEnvs; ++i)
            if (envStage[(size_t) i] != 0)
                envStage[(size_t) i] = 4;
    }

    float ModEngine::advanceLfo (int index, float dt, const ModConfig& cfg)
    {
        auto& c = cfg.lfos[(size_t) index];
        auto& phase = lfoPhase[(size_t) index];
        auto& hold = lfoSampleHold[(size_t) index];

        lfoElapsed[(size_t) index] += dt;

        if (c.rateHz != 0.0f)
        {
            phase += c.rateHz * dt;

            if (phase >= 1.0f)
            {
                phase -= std::floor (phase);
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                hold = (rng / (float) 0xFFFFFFFFu) * 2.0f - 1.0f;
            }
        }

        float gain = 1.0f;

        if (lfoElapsed[(size_t) index] < c.delay)
            gain = 0.0f;
        else if (c.fade > 0.0f)
            gain = clampf ((lfoElapsed[(size_t) index] - c.delay) / c.fade, 0.0f, 1.0f);

        return waveValue (c.wave, phase, hold) * c.depth * gain;
    }

    float ModEngine::advanceEnv (int index, float dt, bool isGate, const ModConfig& cfg)
    {
        auto& c = cfg.envs[(size_t) index];
        auto& stage = envStage[(size_t) index];
        auto& level = envLevel[(size_t) index];

        switch (stage)
        {
            case 1: // attack
                level += dt / std::max (0.0005f, c.attack);
                if (level >= 1.0f) { level = 1.0f; stage = 2; }
                break;

            case 2: // decay toward sustain
                level -= (dt / std::max (0.0005f, c.decay)) * (1.0f - clampf (c.sustain, 0.0f, 1.0f));
                if (level <= c.sustain) { level = clampf (c.sustain, 0.0f, 1.0f); stage = 3; }
                break;

            case 3: // sustain
                if (! isGate) stage = 4;
                break;

            case 4: // release
                level -= dt / std::max (0.0005f, c.release);
                if (level <= 0.0f) { level = 0.0f; stage = 0; }
                break;

            default:
                level = 0.0f;
                break;
        }

        return level;
    }

    float ModEngine::sourceValue (int source, const ModConfig& cfg) const
    {
        switch (source)
        {
            case MS_Macro1: return cfg.macros[0];
            case MS_Macro2: return cfg.macros[1];
            case MS_Macro3: return cfg.macros[2];
            case MS_Macro4: return cfg.macros[3];
            case MS_Lfo1: return lfoValue[0];
            case MS_Lfo2: return lfoValue[1];
            case MS_Env1: return envValue[0];
            case MS_Env2: return envValue[1];
            case MS_Velocity: return velocity;
            case MS_ModWheel: return modWheel;
            case MS_Aftertouch: return aftertouch;
            case MS_KeyTrack: return keyTrack;
            case MS_Random: return randomValue;
            default: return 0.0f;
        }
    }

    void ModEngine::processFrame (int numSamples, ModOutput& out)
    {
        if (cfgPendingFlag.exchange (false))
            cfgActive.store (cfgPending.load());

        const ModConfig& cfg = cfgBuffers[(size_t) cfgActive.load()];

        const float dt = (float) (numSamples / sr);

        for (int i = 0; i < kNumModLfos; ++i)
            lfoValue[(size_t) i] = advanceLfo (i, dt, cfg);

        for (int i = 0; i < kNumModEnvs; ++i)
            envValue[(size_t) i] = advanceEnv (i, dt, gate, cfg);

        float dest[MD_Count] = {};

        for (int i = 0; i < cfg.numSlots; ++i)
        {
            const auto& s = cfg.slots[(size_t) i];

            if (s.source <= MS_None || s.source >= MS_Count || s.dest <= MD_None || s.dest >= MD_Count)
                continue;

            dest[s.dest] += sourceValue (s.source, cfg) * s.amount;
        }

        const float smooth = 1.0f - std::exp (-dt / 0.008f); // ~8 ms

        const float pitchSemis = clampf (dest[MD_Pitch] * 12.0f, -24.0f, 24.0f);
        out.masterTune = pitchSemis;

        const float targetAmp = clampf (1.0f + dest[MD_Amp], 0.0f, 2.0f);
        smoothedAmp += (targetAmp - smoothedAmp) * smooth;
        out.ampGain = smoothedAmp;

        out.cutoff = clampf (dest[MD_Cutoff], -4.0f, 4.0f);
        out.resonance = clampf (dest[MD_Resonance], -1.0f, 1.0f);
        out.pwm = clampf (dest[MD_Pwm], -1.0f, 1.0f);

        for (int i = 0; i < 6; ++i)
        {
            const float tl = clampf (1.0f + dest[MD_Op1Level + i], 0.0f, 2.0f);
            const float tr = clampf (1.0f + dest[MD_Op1Ratio + i], 0.25f, 4.0f);

            smoothedOpLevel[(size_t) i] += (tl - smoothedOpLevel[(size_t) i]) * smooth;
            smoothedOpRatio[(size_t) i] += (tr - smoothedOpRatio[(size_t) i]) * smooth;

            out.ops.opLevel[(size_t) i] = smoothedOpLevel[(size_t) i];
            out.ops.opRatio[(size_t) i] = smoothedOpRatio[(size_t) i];
        }
    }
}
