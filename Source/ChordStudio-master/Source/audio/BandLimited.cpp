#include "BandLimited.h"
#include "Sample.h"

#include <array>
#include <cmath>

namespace cs::bandlimited
{
    namespace
    {
        constexpr int kPhases = 256;                       // table points per source sample
        constexpr int kTableSize = kHalfWidth * kPhases + 2;
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kKaiserBeta = 8.6;               // ~ -85 dB stopband

        double besselI0 (double x)
        {
            double sum = 1.0, term = 1.0;

            for (int k = 1; k < 50; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;

                if (term < 1.0e-12 * sum)
                    break;
            }

            return sum;
        }

        const std::array<float, kTableSize>& kernelTable()
        {
            static const std::array<float, kTableSize> table = []
            {
                std::array<float, kTableSize> t {};
                const double norm = besselI0 (kKaiserBeta);

                for (int i = 0; i < kTableSize; ++i)
                {
                    const double x = (double) i / (double) kPhases;   // distance in samples

                    if (x >= (double) kHalfWidth)
                    {
                        t[(size_t) i] = 0.0f;
                        continue;
                    }

                    const double arg = kCutoff * x;
                    const double sinc = std::abs (arg) < 1.0e-12 ? 1.0 : std::sin (kPi * arg) / (kPi * arg);
                    const double r = x / (double) kHalfWidth;
                    const double w = besselI0 (kKaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
                    t[(size_t) i] = (float) (kCutoff * sinc * w);
                }

                return t;
            }();

            return table;
        }

        inline float kernel (double distance) noexcept
        {
            const auto& t = kernelTable();
            const double p = distance * (double) kPhases;
            const int i = (int) p;

            if (i >= kTableSize - 1)
                return 0.0f;

            const float f = (float) (p - (double) i);
            return t[(size_t) i] + f * (t[(size_t) (i + 1)] - t[(size_t) i]);
        }
    }

    float readAt (const float* data, int length, double position, double scale) noexcept
    {
        if (data == nullptr || length <= 0)
            return 0.0f;

        if (scale > 1.0)
            scale = 1.0;

        const double halfWidth = (double) kHalfWidth / scale;
        int first = (int) std::ceil (position - halfWidth);
        int last = (int) std::floor (position + halfWidth);

        if (first < 0) first = 0;
        if (last > length - 1) last = length - 1;

        double acc = 0.0;

        for (int i = first; i <= last; ++i)
        {
            const double d = std::abs (position - (double) i) * scale;
            acc += (double) data[i] * (double) kernel (d);
        }

        return (float) (acc * scale);
    }

    float read (const Sample& sample, int channel, double position, double rate) noexcept
    {
        rate = std::abs (rate);

        if (channel < 0 || channel >= sample.numChannels())
            return 0.0f;

        int level = 0;

        if (rate >= 2.0)
        {
            level = (int) std::floor (std::log2 (rate));
            level = std::min (level, (int) sample.mips.size());
        }

        // Unity rate on an integer position (the common case: sample rate ==
        // output rate, no transposition) is an exact copy, not a filtered read.
        if (level == 0 && std::abs (rate - 1.0) < 1.0e-9)
        {
            const double nearest = std::round (position);

            if (std::abs (position - nearest) < 1.0e-9)
            {
                const int i = (int) nearest;
                return (i >= 0 && i < sample.numSamples()) ? sample.buffer.getSample (channel, i) : 0.0f;
            }
        }

        const double divisor = std::ldexp (1.0, level);
        const double levelRate = rate / divisor;
        // Unmipped samples asked for a very high rate still read band-limited,
        // but the kernel is capped at 4x width (192 taps).
        const double scale = levelRate <= 1.0 ? 1.0 : std::max (0.25, 1.0 / levelRate);

        if (level == 0)
            return readAt (sample.buffer.getReadPointer (channel), sample.numSamples(),
                           position, scale);

        const auto& mip = sample.mips[(size_t) (level - 1)];
        return readAt (mip.getReadPointer (channel), mip.getNumSamples(), position / divisor, scale);
    }

    void readFrame (const Sample& sample, double position, double rate, float& left, float& right) noexcept
    {
        const int channels = sample.numChannels();

        if (channels < 2)
        {
            left = right = channels == 1 ? read (sample, 0, position, rate) : 0.0f;
            return;
        }

        rate = std::abs (rate);
        int level = 0;

        if (rate >= 2.0)
        {
            level = (int) std::floor (std::log2 (rate));
            level = std::min (level, (int) sample.mips.size());
        }

        if (level == 0 && std::abs (rate - 1.0) < 1.0e-9)
        {
            const double nearest = std::round (position);

            if (std::abs (position - nearest) < 1.0e-9)
            {
                const int i = (int) nearest;
                const bool in = i >= 0 && i < sample.numSamples();
                left = in ? sample.buffer.getSample (0, i) : 0.0f;
                right = in ? sample.buffer.getSample (1, i) : 0.0f;
                return;
            }
        }

        const double divisor = std::ldexp (1.0, level);
        const double levelRate = rate / divisor;
        double scale = levelRate <= 1.0 ? 1.0 : std::max (0.25, 1.0 / levelRate);
        const auto& buf = level == 0 ? sample.buffer : sample.mips[(size_t) (level - 1)];
        const float* d0 = buf.getReadPointer (0);
        const float* d1 = buf.getReadPointer (1);
        const int length = buf.getNumSamples();
        const double pos = level == 0 ? position : position / divisor;

        if (scale > 1.0)
            scale = 1.0;

        const double halfWidth = (double) kHalfWidth / scale;
        int first = (int) std::ceil (pos - halfWidth);
        int last = (int) std::floor (pos + halfWidth);

        if (first < 0) first = 0;
        if (last > length - 1) last = length - 1;

        double accL = 0.0, accR = 0.0;

        for (int i = first; i <= last; ++i)
        {
            const double w = (double) kernel (std::abs (pos - (double) i) * scale);
            accL += (double) d0[i] * w;
            accR += (double) d1[i] * w;
        }

        left = (float) (accL * scale);
        right = (float) (accR * scale);
    }

    void buildMipLevels (Sample& sample)
    {
        sample.mips.clear();
        sample.mips.reserve ((size_t) kMaxMipLevels);

        const juce::AudioBuffer<float>* previous = &sample.buffer;

        for (int level = 1; level <= kMaxMipLevels; ++level)
        {
            const int previousLength = previous->getNumSamples();

            if (previousLength < 2 * kHalfWidth)
                break;

            const int length = (previousLength + 1) / 2;
            juce::AudioBuffer<float> next (previous->getNumChannels(), length);

            for (int ch = 0; ch < previous->getNumChannels(); ++ch)
            {
                const float* src = previous->getReadPointer (ch);
                float* dst = next.getWritePointer (ch);

                for (int i = 0; i < length; ++i)
                    dst[i] = readAt (src, previousLength, 2.0 * (double) i, 0.5);
            }

            sample.mips.push_back (std::move (next));
            previous = &sample.mips.back();
        }
    }
}
