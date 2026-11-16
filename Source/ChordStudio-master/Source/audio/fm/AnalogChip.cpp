#include "AnalogChip.h"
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

            if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
            if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
            return 0.0;
        }

        float rateSeconds (int rate)
        {
            const double r = clampInt (rate, 0, 99);
            // Higher value = longer time (0 -> 1 ms, 99 -> 2 s), matching the
            // Attack/Decay/Release labels rather than the FM engine's "Rate".
            return static_cast<float> (0.001 * std::pow (2000.0, r / 99.0));
        }
    }

    float AnalogChip::Adsr::tick (float dt, float a, float d, float s, float r)
    {
        switch (stage)
        {
            case 1:
                time += dt;
                level = a > 0.0005f ? time / a : 1.0f;
                if (level >= 1.0f) { level = 1.0f; stage = 2; time = 0.0f; }
                break;

            case 2:
                time += dt;
                level = d > 0.0005f ? 1.0f - (1.0f - s) * (time / d) : s;
                if (level <= s) { level = s; stage = 3; }
                break;

            case 3:
                level = s;
                break;

            case 4:
                time += dt;
                level = r > 0.0005f ? releaseStart * (1.0f - time / r) : 0.0f;
                if (level <= 0.0f) { level = 0.0f; stage = 0; }
                break;

            default:
                level = 0.0f;
                break;
        }

        return level;
    }

    void AnalogChip::prepare (double newSampleRate)
    {
        initSineTable();
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
        reset();
    }

    void AnalogChip::reset()
    {
        phase = {};
        subPhase = 0.0;
        currentNote = 0.0;
        filterEnv = Adsr {};
        ampEnv = Adsr {};
        ladderZ = {};
        ladderY4 = 0.0;
        lfoPhase = 0.0;
        gate = false;
        active = false;
        midiNote = -1;
    }

    float AnalogChip::nextNoise() const
    {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return (rng / static_cast<float> (0xFFFFFFFFu)) * 2.0f - 1.0f;
    }

    float AnalogChip::oscillator (int wave, double p, double inc, double width) const
    {
        p -= std::floor (p);

        switch (wave)
        {
            case 0:
                return sineLookup (p);

            case 1:
            {
                double v = 2.0 * p - 1.0;
                v -= polyBlep (p, inc);
                return static_cast<float> (std::clamp (v, -1.0, 1.0));
            }

            case 2:
            {
                const double w = std::clamp (width, 0.05, 0.95);
                double v = p < w ? 1.0 : -1.0;
                v += polyBlep (p, inc);
                double h = p - w;
                h -= std::floor (h);
                v -= polyBlep (h, inc);
                return static_cast<float> (std::clamp (v, -1.0, 1.0));
            }

            case 3:
                return static_cast<float> (1.0 - 4.0 * std::fabs (p - 0.5));

            case 4:
                return nextNoise();

            default:
                return static_cast<float> (1.0 - 4.0 * std::fabs (p - 0.5));
        }
    }

    void AnalogChip::noteOn (const FMPatch& newPatch, int newMidiNote, int newVelocity)
    {
        patch = newPatch;
        midiNote = newMidiNote;
        velocity01 = static_cast<float> (clampInt (newVelocity, 0, 127)) / 127.0f;
        gate = true;
        active = true;

        phase = {};
        subPhase = 0.0;
        currentNote = static_cast<double> (midiNote);
        ladderZ = {};
        ladderY4 = 0.0;
        lfoPhase = 0.0;

        filterEnv = Adsr {};
        ampEnv = Adsr {};
        filterEnv.noteOn();
        ampEnv.noteOn();
    }

    void AnalogChip::noteOff()
    {
        gate = false;
        filterEnv.noteOff();
        ampEnv.noteOff();
    }

    void AnalogChip::updatePatch (const FMPatch& newPatch)
    {
        patch = newPatch;
    }

    void AnalogChip::render (float* out, int numSamples, float masterTuneSemis,
                             float cutoffMod, float resMod, float pwmMod)
    {
        if (out == nullptr || numSamples <= 0)
            return;

        if (! active)
        {
            std::fill (out, out + numSamples, 0.0f);
            return;
        }

        const auto& a = patch.analog;
        const float dt = static_cast<float> (1.0 / sampleRate);

        const float fA = rateSeconds (a.fAttack);
        const float fD = rateSeconds (a.fDecay);
        const float fR = rateSeconds (a.fRelease);
        const float fS = a.fSustain / 99.0f;

        const float aA = rateSeconds (a.aAttack);
        const float aD = rateSeconds (a.aDecay);
        const float aR = rateSeconds (a.aRelease);
        const float aS = a.aSustain / 99.0f;

        const double lfoHz = 0.05 * std::pow (200.0, clampInt (a.lfoRate, 0, 99) / 99.0);
        const double lfoPitch = (a.lfoPitch / 99.0) * 2.0;
        const double lfoFilterDepth = (a.lfoFilter / 99.0) * 2.0;
        const double lfoAmpDepth = a.lfoAmp / 99.0;

        const double res = std::clamp (clampInt (a.resonance, 0, 127) / 127.0
                                           + static_cast<double> (resMod) * 0.5,
                                       0.0, 1.0);
        const double k = res * (a.model == 1 ? 4.0 : 3.6);
        const double envAmount = (clampInt (a.filterEnvAmount, 0, 199) - 100) / 99.0;
        const double keyTrack = a.filterKeyTrack / 99.0;
        const double baseCut = 20.0 * std::pow (2.0, clampInt (a.cutoff, 0, 127) / 127.0 * 9.5);

        const double det2 = std::pow (2.0, ((a.osc2Detune - 50) / 50.0 * 50.0) / 1200.0);
        const double det3 = std::pow (2.0, ((a.osc3Detune - 50) / 50.0 * 50.0) / 1200.0);

        const double l1 = a.osc1Level / 99.0;
        const double l2 = a.osc2Level / 99.0;
        const double l3 = a.osc3Level / 99.0;
        const double lSub = a.subLevel / 99.0;
        const double lNoise = a.noiseLevel / 99.0;

        const double driveGain = 1.0 + (a.drive / 99.0) * 8.0;
        const double vol = (a.volume / 99.0) * (0.2 + 0.8 * velocity01) * 0.5;

        const double glideTime = (a.glide / 99.0) * 0.35;
        const double glideCoef = glideTime > 0.0
                                     ? 1.0 - std::exp (-static_cast<double> (dt) / glideTime)
                                     : 1.0;

        const double pwm = (a.pulseWidth / 99.0) * 0.9 + 0.05;
        const double pwmDepth = (a.pwmDepth / 99.0) * 0.4;

        const double invSampleRate = 1.0 / sampleRate;
        const double piOverSr = 3.14159265358979323846 / sampleRate;
        const double keyTerm = (midiNote - 60.0) / 12.0 * keyTrack;

        double G = 0.5;
        double Gtarget = 0.5;
        bool gPrimed = false;
        int filterControl = 0;

        for (int n = 0; n < numSamples; ++n)
        {
            lfoPhase += lfoHz * dt;
            if (lfoPhase >= 1.0) lfoPhase -= std::floor (lfoPhase);

            double lfoVal = 0.0;

            switch (a.lfoWave)
            {
                case 1: lfoVal = 1.0 - 4.0 * std::fabs (lfoPhase - 0.5); break;
                case 2: lfoVal = 1.0 - 2.0 * lfoPhase; break;
                case 3: lfoVal = lfoPhase < 0.5 ? 1.0 : -1.0; break;
                default: lfoVal = sineLookup (lfoPhase); break;
            }

            const double targetNote = midiNote + masterTuneSemis + lfoVal * lfoPitch;
            currentNote += (targetNote - currentNote) * glideCoef;

            const double freq = 440.0 * std::exp2 ((currentNote - 69.0) / 12.0);
            const double inc1 = std::clamp (freq * invSampleRate, -0.49, 0.49);
            const double inc2 = std::clamp (freq * det2 * invSampleRate, -0.49, 0.49);
            const double inc3 = std::clamp (freq * det3 * invSampleRate, -0.49, 0.49);
            const double incSub = std::clamp (freq * 0.5 * invSampleRate, -0.49, 0.49);

            phase[0] += inc1; phase[0] -= std::floor (phase[0]);
            phase[1] += inc2; phase[1] -= std::floor (phase[1]);
            phase[2] += inc3; phase[2] -= std::floor (phase[2]);
            subPhase += incSub; subPhase -= std::floor (subPhase);

            const double width = std::clamp (pwm + lfoVal * pwmDepth + static_cast<double> (pwmMod) * 0.4,
                                             0.05, 0.95);

            double subVal = subPhase < 0.5 ? 1.0 : -1.0;
            subVal += polyBlep (subPhase, incSub);
            double subHalf = subPhase + 0.5;
            subHalf -= std::floor (subHalf);
            subVal -= polyBlep (subHalf, incSub);

            double mix = oscillator (a.osc1Wave, phase[0], inc1, width) * l1
                       + oscillator (a.osc2Wave, phase[1], inc2, width) * l2
                       + oscillator (a.osc3Wave, phase[2], inc3, width) * l3
                       + subVal * lSub;

            if (lNoise > 0.0)
                mix += nextNoise() * lNoise;

            const float fEnv = filterEnv.tick (dt, fA, fD, fS, fR);
            const float aEnv = ampEnv.tick (dt, aA, aD, aS, aR);

            // Filter coefficients move slowly relative to the sample rate; update
            // them at control rate to avoid a tan() per sample.
            if (filterControl <= 0)
            {
                const double cutoff = std::clamp (
                    baseCut * std::exp2 (fEnv * envAmount * 5.0 + keyTerm + lfoVal * lfoFilterDepth
                                         + static_cast<double> (cutoffMod)),
                    20.0, sampleRate * 0.45);

                double g = std::tan (piOverSr * cutoff);
                if (g > 3.0) g = 3.0;
                Gtarget = g / (1.0 + g);

                // Snap on the first update so there is no startup transient,
                // then smooth between control-rate updates.
                if (! gPrimed) { G = Gtarget; gPrimed = true; }

                filterControl = 16;
            }

            --filterControl;

            // Interpolate the coefficient every sample so a fast filter envelope
            // does not zipper at the control rate.
            G += (Gtarget - G) * 0.05;

            double u = std::tanh (mix * 0.5) * driveGain;

            if (a.model == 1)
                u -= k * std::tanh (ladderY4);
            else
                u -= k * std::clamp (ladderY4, -1.5, 1.5);

            for (int s = 0; s < 4; ++s)
            {
                const double v = (u - ladderZ[(size_t) s]) * G;
                const double y = v + ladderZ[(size_t) s];
                ladderZ[(size_t) s] = y + v;
                u = y;
            }

            ladderY4 = u;

            const double ampTrem = 1.0 - lfoAmpDepth * 0.5 * (1.0 - lfoVal);
            const double sample = u * aEnv * ampTrem * vol;

            out[n] = static_cast<float> (std::clamp (sample, -1.0, 1.0));
        }

        if (! gate && ! ampEnv.active())
            active = false;
    }
}
