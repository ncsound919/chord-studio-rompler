// Real, automatable tests for the Overlay Delay pitch and ghost DSP.
//
// DelayDsp.h is header-only and depends only on juce_dsp, so this console app
// compiles it directly without pulling in the web editor or UI binary data.
// Run via CTest (see tests/CMakeLists.txt).
//
// Measurement notes: the two-head granular PitchShifter deliberately carries a
// grain-rate amplitude modulation, so the peak bin of the magnitude spectrum is
// a sideband, not the carrier. Pitch is therefore measured from the dominant
// periodicity via a limited-range autocorrelation, which is far more robust.
#include "DelayDsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using overlay::delay::dsp::PitchShifter;
    using overlay::delay::dsp::FrequencyShifter;

    constexpr double kPi = 3.14159265358979323846;
    constexpr double kSr = 48000.0;

    int checks = 0;
    int failures = 0;

    void check (bool condition, const std::string& label)
    {
        ++checks;
        std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", label.c_str());

        if (! condition)
            ++failures;
    }

    std::vector<float> runSine (PitchShifter& ps, double freq, int numSamples)
    {
        std::vector<float> out ((size_t) numSamples, 0.0f);

        for (int i = 0; i < numSamples; ++i)
        {
            const float x = 0.5f * (float) std::sin (2.0 * kPi * freq * (double) i / kSr);
            out[(size_t) i] = ps.process (x);
        }

        return out;
    }

    // Dominant periodicity of x within a plausible period window, using a
    // direct autocorrelation plus parabolic peak interpolation.
    double periodicityFrequency (const std::vector<float>& x, int start, int numSamples, double expected)
    {
        const int lo = juce::jmax (2, (int) (kSr / (expected * 1.3)));
        const int hi = juce::jmin (numSamples / 2, (int) (kSr / (expected * 0.7)));

        auto corr = [&] (int lag)
        {
            double c = 0.0;

            for (int i = 0; i < numSamples - lag; ++i)
                c += (double) x[(size_t) (start + i)] * (double) x[(size_t) (start + i + lag)];

            return c;
        };

        int best = lo;
        double bestC = -1.0;

        for (int lag = lo; lag <= hi; ++lag)
        {
            const double c = corr (lag);

            if (c > bestC)
            {
                bestC = c;
                best = lag;
            }
        }

        const double y0 = corr (best - 1), y1 = corr (best), y2 = corr (best + 1);
        const double denom = y0 - 2.0 * y1 + y2;
        const double delta = std::abs (denom) > 1.0e-12 ? 0.5 * (y0 - y2) / denom : 0.0;

        return kSr / ((double) best + delta);
    }

    // Goertzel magnitude of a single frequency bin.
    double goertzel (const std::vector<float>& x, int start, int end, double freq)
    {
        const double w = 2.0 * kPi * freq / kSr;
        const double coeff = 2.0 * std::cos (w);
        double s1 = 0.0, s2 = 0.0;

        for (int i = start; i < end; ++i)
        {
            const double s0 = (double) x[(size_t) i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        return std::sqrt (s1 * s1 + s2 * s2 - coeff * s1 * s2);
    }

    double db (double ratio) { return 20.0 * std::log10 (std::max (1.0e-12, ratio)); }
}

int main()
{
    std::printf ("Overlay Delay DSP tests\n=======================\n");

    //==========================================================================
    // 1. Pitch shifter tracks the requested ratio.
    //==========================================================================
    std::printf ("\n[1] pitch shifter ratio\n");
    {
        auto measure = [] (float ratio, double inputFreq)
        {
            PitchShifter ps;
            ps.prepare (kSr);
            ps.setRatio (ratio);

            const int n = (int) (kSr * 2.0);          // 2 s
            auto out = runSine (ps, inputFreq, n);
            return periodicityFrequency (out, (int) (kSr * 0.5), (int) (kSr * 1.0),
                                         inputFreq * ratio);
        };

        const double fifthRatio = std::pow (2.0, 7.0 / 12.0);
        const double up = measure ((float) fifthRatio, 440.0);
        const double down = measure (0.5f, 440.0);

        std::printf ("      ratio 2^(7/12) x 440 Hz -> %.2f Hz (expected %.2f)\n",
                     up, 440.0 * fifthRatio);
        std::printf ("      ratio 0.5      x 440 Hz -> %.2f Hz (expected 220.00)\n", down);

        check (std::abs (up - 440.0 * fifthRatio) < 0.10 * 440.0 * fifthRatio,
               "pitch shifter produces the requested upward ratio (within 10%)");
        check (std::abs (down - 220.0) < 0.10 * 220.0,
               "pitch shifter produces the requested downward ratio (within 10%)");
    }

    //==========================================================================
    // 2. Pitch shifter preserves DC and has no runaway gain in the loop.
    //==========================================================================
    std::printf ("\n[2] pitch shifter DC / gain\n");
    {
        PitchShifter ps;
        ps.prepare (kSr);
        ps.setRatio ((float) std::pow (2.0, 7.0 / 12.0));

        std::vector<float> out ((size_t) 8000, 0.0f);

        for (int i = 0; i < 8000; ++i)
            out[(size_t) i] = ps.process (0.5f);

        float minTail = out[6000], maxTail = out[6000];

        for (int i = 6000; i < 8000; ++i)
        {
            minTail = std::min (minTail, out[(size_t) i]);
            maxTail = std::max (maxTail, out[(size_t) i]);
        }

        std::printf ("      DC tail range [%.6f, %.6f]\n", minTail, maxTail);

        check (std::abs (minTail - 0.5f) < 1.0e-4f && std::abs (maxTail - 0.5f) < 1.0e-4f,
               "pitch shifter passes DC at unity with no drift");
    }

    //==========================================================================
    // 3. Ghost shifter shifts by the requested Hz and rejects the image
    //    sideband (the 127-tap Hilbert windowed FIR).
    //==========================================================================
    std::printf ("\n[3] frequency shifter shift + image rejection\n");
    {
        auto runShift = [] (double shiftHz)
        {
            FrequencyShifter fs;
            fs.prepare (kSr);
            fs.setShiftHz ((float) shiftHz);

            const double f0 = 1500.0;
            const int n = (int) (kSr * 1.0);
            std::vector<float> out ((size_t) n, 0.0f);

            for (int i = 0; i < n; ++i)
            {
                const float x = 0.5f * (float) std::cos (2.0 * kPi * f0 * (double) i / kSr);
                out[(size_t) i] = fs.process (x);
            }

            const int start = (int) (kSr * 0.25);
            return std::make_pair (goertzel (out, start, n, f0 + shiftHz),
                                   goertzel (out, start, n, f0 - shiftHz));
        };

        const auto pos = runShift (200.0);
        const auto neg = runShift (-200.0);
        const double posRatio = pos.second / pos.first;   // wanted = f0 + shift
        const double negRatio = neg.second / neg.first;

        std::printf ("      shift +200 Hz: wanted=%.6g image=%.6g rejection=%.1f dB\n",
                     pos.first, pos.second, db (posRatio));
        std::printf ("      shift -200 Hz: wanted=%.6g image=%.6g rejection=%.1f dB\n",
                     neg.first, neg.second, db (negRatio));

        check (pos.first > 1.0e-3 && pos.first > pos.second,
               "ghost shifter places the wanted sideband above the image for +shift");
        check (neg.first > 1.0e-3 && neg.first > neg.second,
               "ghost shifter places the wanted sideband for -shift");
        check (posRatio < 0.02, "ghost shifter image is at least ~34 dB down (positive shift)");
        check (negRatio < 0.02, "ghost shifter image is at least ~34 dB down (negative shift)");
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
