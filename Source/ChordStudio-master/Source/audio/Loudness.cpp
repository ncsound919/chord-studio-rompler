#include "Loudness.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace cs
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        };

        // Transposed direct-form II.
        inline double process (const Biquad& f, double& z1, double& z2, double x)
        {
            const double y = f.b0 * x + z1;
            z1 = f.b1 * x - f.a1 * y + z2;
            z2 = f.b2 * x - f.a2 * y;
            return y;
        }

        // Stage 1: high-shelf "pre-filter" (BS.1770-4 coefficients, rate-aware).
        Biquad makePreFilter (double fs)
        {
            const double f0 = 1681.974450955533;
            const double G  = 3.999843853973347;
            const double Q  = 0.7071752369554196;
            const double K  = std::tan (kPi * f0 / fs);
            const double Vh = std::pow (10.0, G / 20.0);
            const double Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;

            Biquad f;
            f.b0 = (Vh + Vb * K / Q + K * K) / a0;
            f.b1 = 2.0 * (K * K - Vh) / a0;
            f.b2 = (Vh - Vb * K / Q + K * K) / a0;
            f.a1 = 2.0 * (K * K - 1.0) / a0;
            f.a2 = (1.0 - K / Q + K * K) / a0;
            return f;
        }

        // Stage 2: RLB high-pass.
        Biquad makeRlbFilter (double fs)
        {
            const double f0 = 38.13547087602444;
            const double Q  = 0.5003270373238773;
            const double K  = std::tan (kPi * f0 / fs);
            const double a0 = 1.0 + K / Q + K * K;

            Biquad f;
            f.b0 = 1.0 / a0;
            f.b1 = -2.0 / a0;
            f.b2 = 1.0 / a0;
            f.a1 = 2.0 * (K * K - 1.0) / a0;
            f.a2 = (1.0 - K / Q + K * K) / a0;
            return f;
        }
    }

    double measureIntegratedLufs (const float* const* channels, int numChannels,
                                  int numSamples, double sampleRate)
    {
        if (channels == nullptr || numChannels <= 0 || numSamples <= 0 || sampleRate <= 0.0)
            return -std::numeric_limits<double>::infinity();

        const Biquad pre = makePreFilter (sampleRate);
        const Biquad rlb = makeRlbFilter (sampleRate);

        std::vector<double> pz1 ((size_t) numChannels, 0.0), pz2 ((size_t) numChannels, 0.0);
        std::vector<double> rz1 ((size_t) numChannels, 0.0), rz2 ((size_t) numChannels, 0.0);

        const int stepLength = std::max (1, (int) std::lround (0.1 * sampleRate));

        std::vector<double> stepMeanSquares;
        stepMeanSquares.reserve ((size_t) (numSamples / stepLength + 2));

        double stepSum = 0.0;   // sum of squares across all channels for this 100 ms step
        int stepCount = 0;

        auto flushStep = [&] (int length)
        {
            if (length <= 0)
                return;

            stepMeanSquares.push_back (stepSum / (double) length);
            stepSum = 0.0;
            stepCount = 0;
        };

        for (int i = 0; i < numSamples; ++i)
        {
            double sumSquares = 0.0;

            for (int c = 0; c < numChannels; ++c)
            {
                const float* channel = channels[c];

                if (channel == nullptr)
                    continue;

                double x = (double) channel[i];
                x = process (pre, pz1[(size_t) c], pz2[(size_t) c], x);
                x = process (rlb, rz1[(size_t) c], rz2[(size_t) c], x);
                sumSquares += x * x;
            }

            stepSum += sumSquares;
            ++stepCount;

            if (stepCount == stepLength)
                flushStep (stepLength);
        }

        flushStep (stepCount);   // final partial step, if any

        if (stepMeanSquares.empty())
            return -std::numeric_limits<double>::infinity();

        // A 400 ms block is four 100 ms steps; overlapping by 75 % means a new
        // block every step.
        constexpr int blockSteps = 4;
        std::vector<double> blocks;

        if ((int) stepMeanSquares.size() >= blockSteps)
        {
            for (size_t i = 0; i + blockSteps <= stepMeanSquares.size(); ++i)
            {
                double sum = 0.0;

                for (int k = 0; k < blockSteps; ++k)
                    sum += stepMeanSquares[i + (size_t) k];

                blocks.push_back (sum / (double) blockSteps);
            }
        }
        else
        {
            double sum = 0.0;

            for (double v : stepMeanSquares)
                sum += v;

            blocks.push_back (sum / (double) stepMeanSquares.size());
        }

        auto toLufs = [] (double meanSquare)
        {
            return -0.691 + 10.0 * std::log10 (meanSquare);
        };

        // Absolute gate.
        double gatedSum = 0.0;
        int gatedCount = 0;

        for (double z : blocks)
            if (toLufs (z) > -70.0)
            {
                gatedSum += z;
                ++gatedCount;
            }

        if (gatedCount == 0)
            return -std::numeric_limits<double>::infinity();

        const double relativeThreshold = toLufs (gatedSum / (double) gatedCount) - 10.0;

        double finalSum = 0.0;
        int finalCount = 0;

        for (double z : blocks)
        {
            const double l = toLufs (z);

            if (l > -70.0 && l > relativeThreshold)
            {
                finalSum += z;
                ++finalCount;
            }
        }

        if (finalCount == 0)
            return -std::numeric_limits<double>::infinity();

        return toLufs (finalSum / (double) finalCount);
    }
}
