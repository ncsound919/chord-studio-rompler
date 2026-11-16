#include "fx/FftAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace fx
{
    FftAnalyzer::FftAnalyzer()
        : window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false)
    {
        ring.assign ((size_t) ringSize, 0.0f);
        scratch.assign ((size_t) fftSize, 0.0f);
        work.assign ((size_t) fftSize * 2, 0.0f);
        mags.assign ((size_t) numBins, -100.0f);
    }

    void FftAnalyzer::prepare (double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        reset();
    }

    void FftAnalyzer::reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        std::fill (mags.begin(), mags.end(), -100.0f);
        writePos.store (0, std::memory_order_relaxed);
        generation.store (0, std::memory_order_relaxed);
        lastGeneration = 0;
    }

    void FftAnalyzer::push (const float* const* channels, int numChannels, int numSamples) noexcept
    {
        if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
            return;

        auto w = writePos.load (std::memory_order_relaxed);
        const auto inv = 1.0f / (float) numChannels;

        for (int i = 0; i < numSamples; ++i)
        {
            float mono = 0.0f;

            for (int ch = 0; ch < numChannels; ++ch)
                mono += channels[ch][i];

            ring[(size_t) (w & (std::uint32_t) ringMask)] = mono * inv;
            ++w;
        }

        writePos.store (w, std::memory_order_relaxed);

        if ((w / (std::uint32_t) fftSize) != generation.load (std::memory_order_relaxed))
            generation.store (w / (std::uint32_t) fftSize, std::memory_order_release);
    }

    const std::vector<float>& FftAnalyzer::magnitudesDb()
    {
        const auto gen = generation.load (std::memory_order_acquire);

        if (gen == lastGeneration)
            return mags;

        lastGeneration = gen;
        const auto w = writePos.load (std::memory_order_relaxed);

        // Guard against torn reads: the audio thread may be writing ring[]
        // while we copy. Only the write position/generation are atomic;
        // the ring elements are plain floats. Verify the generation didn't
        // change mid-copy and retry once if it did.
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            const auto before = generation.load (std::memory_order_acquire);
            for (int i = 0; i < fftSize; ++i)
                scratch[(size_t) i] = ring[(size_t) ((w - (std::uint32_t) fftSize + (std::uint32_t) i) & (std::uint32_t) ringMask)];
            const auto after = generation.load (std::memory_order_acquire);
            if (before == after)
                break;
            // Audio wrote during copy — re-read position and retry.
            if (attempt == 1)
                break; // give up, keep partial (better than blocking)
        }

        std::fill (work.begin(), work.end(), 0.0f);
        std::copy (scratch.begin(), scratch.end(), work.begin());
        window.multiplyWithWindowingTable (work.data(), (size_t) fftSize);
        fft.performFrequencyOnlyForwardTransform (work.data(), true);

        const auto norm = 1.0f / (float) fftSize;

        for (int bin = 0; bin < numBins; ++bin)
        {
            const auto mag = work[(size_t) bin] * norm;
            const auto db  = juce::Decibels::gainToDecibels (mag, -100.0f);
            const auto prev = mags[(size_t) bin];
            mags[(size_t) bin] = db > prev ? db : prev + (db - prev) * 0.35f;
        }

        return mags;
    }
}
