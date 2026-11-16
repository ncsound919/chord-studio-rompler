#include "audio/Ducker.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
    }

    void Ducker::prepare (double sr, int maxDelaySamples)
    {
        sampleRate = sr > 0.0 ? sr : 48000.0;
        ring.assign ((size_t) std::max (1, maxDelaySamples + 1), 1.0f);
        writePos = 0;
        designedLow = designedHigh = -1.0f;
        reset();
    }

    void Ducker::reset() noexcept
    {
        hp.z1 = hp.z2 = lp.z1 = lp.z2 = 0.0;
        env = 0.0;
        lastReductionDb = 0.0f;
        std::fill (ring.begin(), ring.end(), 1.0f);
    }

    void Ducker::design (const DuckSettings& s) noexcept
    {
        if (s.keyLowHz == designedLow && s.keyHighHz == designedHigh)
            return;

        // RBJ cookbook, Q = 1/sqrt(2): the same Butterworth pair the reference
        // renderer uses for the key band.
        const auto make = [this] (double f, bool high, Biquad& q)
        {
            const double nyq = 0.49 * sampleRate;
            const double w0 = 2.0 * kPi * std::clamp (f, 10.0, nyq) / sampleRate;
            const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * 0.7071067811865476);
            const double a0 = 1.0 + alpha;
            const double b0 = high ? (1.0 + cw) / 2.0 : (1.0 - cw) / 2.0;
            const double b1 = high ? -(1.0 + cw) : (1.0 - cw);
            q.b0 = b0 / a0;
            q.b1 = b1 / a0;
            q.b2 = b0 / a0;
            q.a1 = -2.0 * cw / a0;
            q.a2 = (1.0 - alpha) / a0;
        };

        make (s.keyLowHz, true, hp);
        make (s.keyHighHz, false, lp);
        designedLow = s.keyLowHz;
        designedHigh = s.keyHighHz;
    }

    void Ducker::process (const float* key, int n, const DuckSettings& s, int delaySamples,
                          float* gainOut) noexcept
    {
        if (n <= 0 || gainOut == nullptr || ring.empty())
            return;

        design (s);

        const int size = (int) ring.size();
        const int delay = std::clamp (delaySamples, 0, size - 1);
        const double aA = std::exp (-1.0 / (std::max (0.05, (double) s.attackMs) * 0.001 * sampleRate));
        const double aR = std::exp (-1.0 / (std::max (1.0, (double) s.releaseMs) * 0.001 * sampleRate));
        const double depth = std::max (0.0, (double) s.depthDb);
        const double thr = (double) s.thresholdDb;
        // Below this envelope level the reduction is exactly zero, so the
        // per-sample log10 is skipped for the (common) quiet stretches.
        const double floorLin = std::pow (10.0, thr / 20.0);

        for (int i = 0; i < n; ++i)
        {
            const double x = key != nullptr && std::isfinite (key[i]) ? (double) key[i] : 0.0;
            const double band = std::abs (lp.tick (hp.tick (x)));
            const double a = band > env ? aA : aR;
            env = a * env + (1.0 - a) * band;

            double grDb = 0.0;

            if (depth > 0.0 && env > floorLin)
                grDb = std::min (depth, 20.0 * std::log10 (env) - thr);

            lastReductionDb = (float) grDb;
            ring[(size_t) writePos] = grDb > 0.0 ? (float) std::pow (10.0, -grDb / 20.0) : 1.0f;
            int readPos = writePos - delay;

            if (readPos < 0)
                readPos += size;

            gainOut[i] = ring[(size_t) readPos];
            writePos = (writePos + 1) % size;
        }

        // Filters must not carry denormals or a NaN into the next block.
        if (! std::isfinite (hp.z1) || ! std::isfinite (lp.z1) || ! std::isfinite (env))
        {
            hp.z1 = hp.z2 = lp.z1 = lp.z2 = 0.0;
            env = 0.0;
        }
    }
}
