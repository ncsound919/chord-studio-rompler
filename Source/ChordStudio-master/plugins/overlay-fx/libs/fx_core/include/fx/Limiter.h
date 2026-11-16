#pragma once

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace fx
{
    // Feed-forward true-peak limiter. The detector and gain are evaluated in an
    // oversampled domain (default 4x) so inter-sample peaks are caught, not just
    // sample peaks. Attack is instantaneous (which guarantees the oversampled
    // output never exceeds the ceiling); release is a smoothed exponential.
    //
    // This is a crisp, zero-added-latency design: it does not pre-delay the
    // audio for lookahead (only the oversampling filter contributes latency,
    // which is reported through latencySamples()). It is an independent
    // implementation, not an emulation of any commercial limiter.
    class TruePeakLimiter
    {
    public:
        void prepare (double sampleRate, int numChannels, int maxBlockSize, int oversampleFactor = 4)
        {
            sr = sampleRate > 0.0 ? sampleRate : 48000.0;
            channels = std::max (1, numChannels);
            blockSize = std::max (1, maxBlockSize);

            int order = 0;
            int f = 1;

            while (f < std::clamp (oversampleFactor, 1, 32))
            {
                f <<= 1;
                ++order;
            }

            // JUCE takes the log2 order; order 0 would be invalid, so guard.
            osOrder = std::max (1, order);

            os = std::make_unique<juce::dsp::Oversampling<float>> (
                (size_t) channels, (size_t) osOrder,
                juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
            os->initProcessing ((size_t) blockSize);

            oversampledRate = sr * (double) (1 << osOrder);
            setReleaseMs (releaseMs);
            reset();
        }

        void reset() noexcept
        {
            if (os != nullptr)
                os->reset();

            gain = 1.0f;
            grDb = 0.0f;
            truePeak = 0.0f;
        }

        void setCeilingDb (float db) noexcept { ceilingLin = juce::Decibels::decibelsToGain (db); }
        void setThresholdDb (float db) noexcept { thresholdLin = juce::Decibels::decibelsToGain (db); }

        void setReleaseMs (float ms) noexcept
        {
            releaseMs = std::max (1.0f, ms);
            releaseCoeff = (float) std::exp (-1.0 / (0.001 * (double) releaseMs * oversampledRate));
        }

        // Peak gain reduction since the last call, in dB (>= 0).
        float gainReductionDb() const noexcept { return grDb; }

        // Highest oversampled absolute value seen in the last block (linear).
        float truePeakLinear() const noexcept { return truePeak; }

        int latencySamples() const noexcept
        {
            return os != nullptr ? (int) os->getLatencyInSamples() : 0;
        }

        void processBlock (juce::AudioBuffer<float>& buffer, int startSample, int numSamples)
        {
            if (os == nullptr || numSamples <= 0)
                return;

            const auto numCh = std::min (channels, buffer.getNumChannels());
            if (numCh <= 0)
                return;

            juce::dsp::AudioBlock<float> full (buffer);
            auto sub = full.getSubBlock ((size_t) startSample, (size_t) numSamples);

            auto up = os->processSamplesUp (sub);
            const auto upN = (int) up.getNumSamples();

            float minGain = 1.0f;
            float peak = 0.0f;

            for (int i = 0; i < upN; ++i)
            {
                float framePeak = 0.0f;

                for (int ch = 0; ch < numCh; ++ch)
                    framePeak = std::max (framePeak, std::abs (up.getChannelPointer ((size_t) ch)[i]));

                peak = std::max (peak, framePeak);

                float target = 1.0f;

                if (framePeak > thresholdLin && framePeak > 1.0e-9f)
                {
                    // Smooth knee that equals the input at the threshold and
                    // asymptotes to the ceiling above it, so the limiter engages
                    // continuously and the oversampled output never exceeds the
                    // ceiling. Falls back to a hard ceiling if threshold >= ceiling.
                    float out;

                    if (ceilingLin > thresholdLin)
                    {
                        const auto knee = ceilingLin - thresholdLin;
                        out = ceilingLin - knee * std::exp (-(framePeak - thresholdLin) / knee);
                    }
                    else
                    {
                        out = std::min (framePeak, ceilingLin);
                    }

                    target = std::min (1.0f, out / framePeak);
                }

                if (target < gain)
                    gain = target;                                  // instant attack
                else
                    gain = target + (gain - target) * releaseCoeff;  // smooth release

                minGain = std::min (minGain, gain);

                for (int ch = 0; ch < numCh; ++ch)
                    up.getChannelPointer ((size_t) ch)[i] *= gain;
            }

            os->processSamplesDown (sub);

            // Safety clamp: the oversampled maths already guarantees this, but a
            // final hard limit removes any filter-ripple overshoot.
            for (int ch = 0; ch < numCh; ++ch)
            {
                auto* p = buffer.getWritePointer (ch) + startSample;

                for (int i = 0; i < numSamples; ++i)
                    p[i] = juce::jlimit (-ceilingLin, ceilingLin, p[i]);
            }

            grDb = minGain < 1.0f ? -juce::Decibels::gainToDecibels (minGain) : 0.0f;
            truePeak = peak;
        }

    private:
        double sr { 48000.0 };
        double oversampledRate { 192000.0 };
        int channels { 2 };
        int blockSize { 512 };
        int osOrder { 2 };

        std::unique_ptr<juce::dsp::Oversampling<float>> os;

        float ceilingLin { 0.891f };   // -1 dB
        float thresholdLin { 0.5f };   // -6 dB
        float releaseMs { 120.0f };
        float releaseCoeff { 0.999f };
        float gain { 1.0f };
        float grDb { 0.0f };
        float truePeak { 0.0f };
    };
}
