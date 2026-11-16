#pragma once

#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <cstdint>
#include <vector>

namespace fx
{
    // Lock-free-ish spectrum source for UI visualisers. The audio thread only
    // writes samples into a ring buffer; the UI timer snapshots and FFTs.
    class FftAnalyzer
    {
    public:
        static constexpr int fftOrder = 11;
        static constexpr int fftSize  = 1 << fftOrder;
        static constexpr int numBins  = fftSize / 2;

        FftAnalyzer();

        void prepare (double sampleRate);
        void reset();

        void push (const float* const* channels, int numChannels, int numSamples) noexcept;

        // Recomputes (if new audio arrived) and returns magnitudes in dB.
        const std::vector<float>& magnitudesDb();

        double getSampleRate() const noexcept { return sr; }

    private:
        static constexpr int ringSize = 1 << 14;
        static constexpr int ringMask = ringSize - 1;

        juce::dsp::FFT fft { fftOrder };
        juce::dsp::WindowingFunction<float> window;

        std::vector<float> ring;
        std::vector<float> scratch;
        std::vector<float> work;
        std::vector<float> mags;

        std::atomic<std::uint32_t> writePos { 0 };
        std::atomic<std::uint32_t> generation { 0 };
        std::uint32_t lastGeneration = 0;

        double sr = 48000.0;
    };
}
