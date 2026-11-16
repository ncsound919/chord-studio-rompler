#include "CSChip.h"
#include "SineTable.h"

#include <algorithm>
#include <cmath>

namespace cs::fm
{
    namespace
    {
        int clampInt (int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

        double polyBlep (double t, double dt)
        {
            if (dt <= 0.0)
                return 0.0;

            if (t < dt)
            {
                t /= dt;
                return t + t - t * t - 1.0;
            }

            if (t > 1.0 - dt)
            {
                t = (t - 1.0) / dt;
                return t * t + t + t + 1.0;
            }

            return 0.0;
        }

        double lfoWaveValue (int wave, double phase, double sampleHold)
        {
            phase -= std::floor (phase);

            switch (wave)
            {
                case 1: return 1.0 - 4.0 * std::fabs (phase - 0.5);   // triangle
                case 2: return 1.0 - 2.0 * phase;                      // saw down
                case 3: return 2.0 * phase - 1.0;                      // saw up
                case 4: return phase < 0.5 ? 1.0 : -1.0;               // square
                case 5: return sampleHold;                             // sample & hold
                case 0:
                default: return sineLookup (phase);                    // sine
            }
        }
    }

    void CSChip::prepare (double newSampleRate)
    {
        initSineTable();
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        reset();
    }

    void CSChip::reset()
    {
        phase = {};
        lastOut = {};
        feedbackMem = {};
        env = {};
        pitchEnvState = EnvState {};
        opTimes = {};
        opLevels = {};
        pitchTimes = {};
        pitchLevels = {};
        lfoPhase = 0.0;
        lfoElapsed = 0.0;
        gate = false;
        active = false;
        midiNote = -1;
    }

    float CSChip::rateToSeconds (int rate, double rateScaleFactor)
    {
        const double r = clampInt (rate, 0, 99);
        const double base = 0.0015 * std::pow (6000.0, (99.0 - r) / 99.0);
        return static_cast<float> (base / std::max (0.25, rateScaleFactor));
    }

    float CSChip::advanceEnv (EnvState& e, const float* times, const float* levels, float dt)
    {
        auto segment = [&] (float target, float time)
        {
            const float t = time < 0.0005f ? 0.0005f : time;
            e.segElapsed += dt;

            float k = e.segElapsed / t;
            if (k > 1.0f) k = 1.0f;

            e.level = e.segStart + (target - e.segStart) * k;
            return k >= 1.0f;
        };

        auto begin = [&] (float time)
        {
            e.segStart = e.level;
            e.segElapsed = 0.0f;
            e.segTime = time < 0.0005f ? 0.0005f : time;
        };

        switch (e.stage)
        {
            case Attack:
                if (segment (levels[0], times[0]))
                {
                    e.stage = Decay1;
                    begin (times[1]);
                }
                break;

            case Decay1:
                if (segment (levels[1], times[1]))
                {
                    e.stage = Decay2;
                    begin (times[2]);
                }
                break;

            case Decay2:
                if (segment (levels[2], times[2]))
                {
                    e.stage = Sustain;
                    e.level = levels[2];
                }
                break;

            case Sustain:
                e.level = levels[2];
                break;

            case Release:
                if (segment (levels[3], times[3]))
                {
                    e.stage = Idle;
                    e.level = levels[3];
                }
                break;

            case Idle:
            default:
                e.level = levels[3];
                break;
        }

        return e.level;
    }

    void CSChip::rebuildDerived (bool resetPhases)
    {
        const auto graph = algorithmGraph (patch.algorithm());
        int carriers = 0;

        const double note = static_cast<double> (midiNote) + (patch.transpose - 24);
        baseNoteHz = 440.0 * std::exp2 ((note - 69.0) / 12.0);
        velocity01 = std::clamp (velocity01, 0.0f, 1.0f);

        for (int op = 0; op < kNumOperators; ++op)
        {
            const auto& o = patch.op[(size_t) op];

            inputFrom[(size_t) op] = graph.ops[(size_t) op].inputFrom;
            isCarrier[(size_t) op] = graph.ops[(size_t) op].carrier;
            carriers += isCarrier[(size_t) op] ? 1 : 0;
            hasFeedback[(size_t) op] = graph.ops[(size_t) op].feedback;

            if (o.oscMode == 1)
            {
                fixedHz[(size_t) op] = static_cast<double> (o.coarse) * 100.0 + static_cast<double> (o.fine);
                if (fixedHz[(size_t) op] < 1.0) fixedHz[(size_t) op] = 1.0;
                ratio[(size_t) op] = 1.0;
            }
            else
            {
                ratio[(size_t) op] = o.coarse == 0
                                         ? (o.fine > 0 ? o.fine / 100.0 : 0.5)
                                         : static_cast<double> (o.coarse) + static_cast<double> (o.fine) / 100.0;
            }

            detuneFactor[(size_t) op] = std::pow (2.0, ((o.detune - 7) * 3.0) / 1200.0);

            const double outLevel = clampInt (o.outputLevel, 0, 99) / 99.0;
            const double velGain = std::clamp (1.0 - (o.keyVelSens / 7.0) * (1.0 - velocity01), 0.0, 1.0);
            levelGain[(size_t) op] = outLevel * outLevel * velGain;

            const double bpNote = clampInt (o.breakPoint, 0, 99) / 99.0 * 127.0;
            const double octaves = std::fabs (midiNote - bpNote) / 12.0;
            const double depth = (midiNote < bpNote ? o.leftDepth : o.rightDepth) / 99.0;
            const double curveExp = 1.0 + std::clamp (midiNote < bpNote ? o.leftCurve : o.rightCurve, 0, 3);
            const double shaped = std::pow (std::min (1.0, octaves / 4.0), curveExp);
            keyScale[(size_t) op] = std::pow (10.0, -(depth * 24.0 * shaped) / 20.0);
            opSilent[(size_t) op] = levelGain[(size_t) op] * keyScale[(size_t) op] <= 0.0;

            const double rs = 1.0 + (o.rateScale / 7.0) * ((midiNote - 60.0) / 48.0);
            rateScaleFactor[(size_t) op] = std::clamp (rs, 0.25, 4.0);
            ampSens[(size_t) op] = std::clamp (o.ampModSens, 0, 3) / 3.0;

            const float r[4] = { (float) o.rate1, (float) o.rate2, (float) o.rate3, (float) o.rate4 };
            const float l[4] = { o.level1 / 99.0f, o.level2 / 99.0f, o.level3 / 99.0f, o.level4 / 99.0f };

            for (int i = 0; i < 4; ++i)
            {
                opTimes[(size_t) op][(size_t) i] = rateToSeconds ((int) r[i], rateScaleFactor[(size_t) op]);
                opLevels[(size_t) op][(size_t) i] = l[i];
            }
        }

        // Velocity always shapes the voice amplitude, independent of the
        // per-operator keyVelSens (which only adds FM brightness). Unity at
        // velocity 0.8, the reference the factory loudness trims were measured
        // against, so the bank's gain staging is unchanged.
        const double velAmp = 0.6 + 0.5 * (double) velocity01;
        carrierNorm = (1.0 / std::sqrt ((double) std::max (1, carriers))) * velAmp;

        for (int i = 0; i < 4; ++i)
        {
            pitchTimes[(size_t) i] = rateToSeconds (patch.pitchRate[(size_t) i], 1.0);
            pitchLevels[(size_t) i] = patch.pitchLevel[(size_t) i] / 99.0f;
        }

        if (resetPhases && patch.oscKeySync != 0)
        {
            phase = {};
            feedbackMem = {};
        }
    }

    double CSChip::operatorFrequency (int op, double baseHz, const OpModulation* mod) const
    {
        if (patch.op[(size_t) op].oscMode == 1)
            return fixedHz[(size_t) op] * detuneFactor[(size_t) op];

        double r = ratio[(size_t) op];

        if (mod != nullptr)
            r *= std::clamp (mod->opRatio[(size_t) op], 0.0f, 8.0f);

        return baseHz * r * detuneFactor[(size_t) op];
    }

    float CSChip::oscillator (int wave, double phase, double phaseInc)
    {
        phase -= std::floor (phase);

        switch (wave)
        {
            case 0:
                return sineLookup (phase);

            case 1:
            {
                double v = 2.0 * phase - 1.0;
                v -= polyBlep (phase, phaseInc);
                return static_cast<float> (std::clamp (v, -1.0, 1.0));
            }

            case 2:
            {
                double v = phase < 0.5 ? 1.0 : -1.0;
                v += polyBlep (phase, phaseInc);

                double half = phase + 0.5;
                half -= std::floor (half);
                v -= polyBlep (half, phaseInc);

                return static_cast<float> (std::clamp (v, -1.0, 1.0));
            }

            case 3:
            default:
            {
                double p3 = phase * 3.0;
                p3 -= std::floor (p3);
                double p5 = phase * 5.0;
                p5 -= std::floor (p5);

                const double v = 0.75 * sineLookup (phase)
                                 + 0.34 * sineLookup (p3)
                                 + 0.18 * sineLookup (p5);
                return static_cast<float> (std::clamp (v, -1.0, 1.0));
            }
        }
    }

    void CSChip::noteOn (const FMPatch& newPatch, int newMidiNote, int newVelocity)
    {
        patch = newPatch;
        midiNote = newMidiNote;
        velocity01 = static_cast<float> (clampInt (newVelocity, 0, 127)) / 127.0f;
        gate = true;
        active = true;

        rng ^= static_cast<uint32_t> (newMidiNote) * 2654435761u + 1u;

        rebuildDerived (true);

        lastOut = {};

        for (int op = 0; op < kNumOperators; ++op)
        {
            auto& e = env[(size_t) op];
            e = EnvState {};
            e.stage = Attack;
            e.level = 0.0f;
            e.segStart = 0.0f;
            e.segElapsed = 0.0f;
            e.segTime = opTimes[(size_t) op][0];
        }

        // Pitch envelope starts at its first level so a neutral envelope is flat.
        pitchEnvState = EnvState {};
        pitchEnvState.stage = Decay1;
        pitchEnvState.level = pitchLevels[0];
        pitchEnvState.segStart = pitchEnvState.level;
        pitchEnvState.segElapsed = 0.0f;
        pitchEnvState.segTime = pitchTimes[1];

        if (patch.lfoSync != 0)
            lfoPhase = 0.0;

        lfoElapsed = 0.0;
    }

    void CSChip::noteOff()
    {
        gate = false;

        for (int op = 0; op < kNumOperators; ++op)
        {
            auto& e = env[(size_t) op];

            if (e.stage != Idle)
            {
                e.stage = Release;
                e.segStart = e.level;
                e.segElapsed = 0.0f;
                e.segTime = opTimes[(size_t) op][3];
            }
        }

        if (pitchEnvState.stage != Idle)
        {
            pitchEnvState.stage = Release;
            pitchEnvState.segStart = pitchEnvState.level;
            pitchEnvState.segElapsed = 0.0f;
            pitchEnvState.segTime = pitchTimes[3];
        }
    }

    void CSChip::updatePatch (const FMPatch& newPatch)
    {
        patch = newPatch;
        rebuildDerived (false);
    }

    void CSChip::render (float* out, int numSamples, const OpModulation* mod, float masterTuneSemis)
    {
        if (out == nullptr || numSamples <= 0)
            return;

        if (! active)
        {
            std::fill (out, out + numSamples, 0.0f);
            return;
        }

        const float dt = static_cast<float> (1.0 / sampleRate);
        const double lfoHz = 0.1 * std::pow (200.0, clampInt (patch.lfoSpeed, 0, 99) / 99.0);
        const double lfoDelaySec = (clampInt (patch.lfoDelay, 0, 99) / 99.0) * 3.0;
        const double lfoPitch = (patch.lfoPitchDepth / 99.0) * 2.0;
        const double lfoAmpDepth = patch.lfoAmpDepth / 99.0;
        const double feedbackAmount = clampInt (patch.feedback, 0, 7) / 7.0;

        bool anyActive = gate;

        for (int n = 0; n < numSamples; ++n)
        {
            lfoElapsed += dt;

            if (lfoHz > 0.0)
            {
                lfoPhase += lfoHz * dt;

                if (lfoPhase >= 1.0)
                {
                    lfoPhase -= std::floor (lfoPhase);
                    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                }
            }

            double lfoGate = 1.0;

            if (lfoElapsed < lfoDelaySec)
                lfoGate = 0.0;
            else if (lfoElapsed < lfoDelaySec + 0.05)
                lfoGate = (lfoElapsed - lfoDelaySec) / 0.05;

            const double sampleHold = (rng / static_cast<double> (0xFFFFFFFFu)) * 2.0 - 1.0;
            const double lfoVal = lfoWaveValue (patch.lfoWave, lfoPhase, sampleHold) * lfoGate;

            const float pitchEnvLevel = advanceEnv (pitchEnvState, pitchTimes.data(),
                                                    pitchLevels.data(), dt);
            const double pitchEnvOffset = (static_cast<double> (pitchEnvLevel) * 99.0 - 50.0) / 49.0 * 12.0;

            const double pitchSemis = masterTuneSemis + lfoVal * lfoPitch + pitchEnvOffset;
            const double base = baseNoteHz * std::exp2 (pitchSemis / 12.0);

            double sum = 0.0;

            for (int op = kNumOperators - 1; op >= 0; --op)
            {
                const auto& o = patch.op[(size_t) op];
                auto& e = env[(size_t) op];

                const float envLevel = advanceEnv (e, opTimes[(size_t) op].data(),
                                                   opLevels[(size_t) op].data(), dt);

                if (e.stage != Idle)
                    anyActive = true;

                // A muted operator (output level 0, or scaled to 0 by key
                // scaling) contributes nothing to carriers or modulators, so
                // skip its oscillator. Its envelope still advances above so a
                // level raised mid-note picks up in the right stage.
                if (opSilent[(size_t) op])
                {
                    lastOut[(size_t) op] = 0.0;
                    feedbackMem[(size_t) op] = 0.0f;
                    feedbackMemPrev[(size_t) op] = 0.0f;
                    continue;
                }

                const double f = operatorFrequency (op, base, mod);
                double inc = f / sampleRate;

                // Keep the accumulator below Nyquist; ultrasonic ratios alias.
                if (inc > 0.49) inc = 0.49;
                else if (inc < -0.49) inc = -0.49;

                phase[(size_t) op] += inc;
                phase[(size_t) op] -= std::floor (phase[(size_t) op]);

                double input = inputFrom[(size_t) op] >= 0
                                   ? lastOut[(size_t) inputFrom[(size_t) op]]
                                   : 0.0;

                if (hasFeedback[(size_t) op] && feedbackAmount > 0.0)
                    // Average the previous two samples (the classic DX7 feedback
                    // trick): a raw single-sample loop at 2x depth goes harsh and
                    // metallic at high feedback; the average stays musical.
                    input += (feedbackMem[(size_t) op] + feedbackMemPrev[(size_t) op]) * 0.5
                             * feedbackAmount * 2.0;

                const float w = oscillator (o.wave, phase[(size_t) op] + input, inc);

                const float modLevel = mod != nullptr
                                           ? std::clamp (mod->opLevel[(size_t) op], 0.0f, 2.0f)
                                           : 1.0f;

                // Per-operator LFO amplitude sensitivity (0 = no AM).
                const float amMod = static_cast<float> (
                    1.0 - lfoAmpDepth * ampSens[(size_t) op] * 0.5 * (1.0 - lfoVal));

                const float v = w
                                * envLevel
                                * static_cast<float> (levelGain[(size_t) op] * keyScale[(size_t) op])
                                * modLevel
                                * amMod;

                lastOut[(size_t) op] = v;
                // Feedback reads the raw oscillator (pre-level) so the Feedback
                // knob is independent of the operator's output level.
                feedbackMemPrev[(size_t) op] = feedbackMem[(size_t) op];
                feedbackMem[(size_t) op] = w;

                if (isCarrier[(size_t) op])
                    sum += v;
            }

            out[n] = static_cast<float> (sum * carrierNorm);
        }

        if (! gate && ! anyActive)
            active = false;
    }
}
