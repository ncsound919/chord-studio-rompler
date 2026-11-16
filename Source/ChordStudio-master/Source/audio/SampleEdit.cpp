#include "SampleEdit.h"
#include "BandLimited.h"

#if defined(_MSC_VER)
 #pragma warning(push, 0)
#endif
#include "third_party/signalsmith-stretch.h"
#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

#include <cmath>

namespace cs
{
    SamplePtr applySampleEdit (const Sample& source, const SampleEditOptions& options)
    {
        const int total = source.numSamples();
        const int channels = source.numChannels();

        if (total <= 0 || channels <= 0)
            return nullptr;

        const int start = options.startSample < 0 ? 0
                                                  : juce::jlimit (0, total - 1, options.startSample);
        const int end = options.endSample < 0 ? total
                                              : juce::jlimit (start + 1, total, options.endSample);
        int length = end - start;

        if (length <= 0)
            return nullptr;

        auto edited = std::make_shared<Sample>();
        edited->sampleRate = source.sampleRate;
        edited->name = source.name;
        // An edited sample is new audio: it must not claim the source file as
        // its origin, or a kit save would reference the unedited WAV (and the
        // edit would be lost on reload).
        edited->sourcePath = {};
        edited->rootNote = source.rootNote;
        edited->buffer.setSize (channels, length);

        for (int ch = 0; ch < channels; ++ch)
            edited->buffer.copyFrom (ch, 0, source.buffer, ch, start, length);

        const double stretchRatio = juce::jlimit (0.25, 4.0, options.stretchRatio);

        if (std::abs (stretchRatio - 1.0) > 1.0e-3)
        {
            signalsmith::stretch::SignalsmithStretch<float> stretcher;
            stretcher.presetDefault (channels, (float) edited->sampleRate);

            const int outSamples = juce::jmax (1, (int) std::lround ((double) length * stretchRatio));

            auto stretched = std::make_shared<Sample>();
            stretched->sampleRate = edited->sampleRate;
            stretched->name = edited->name;
            stretched->sourcePath = edited->sourcePath;
            stretched->rootNote = edited->rootNote;
            stretched->buffer.setSize (channels, outSamples);

            std::vector<const float*> inPointers ((size_t) channels);
            std::vector<float*> outPointers ((size_t) channels);

            for (int ch = 0; ch < channels; ++ch)
            {
                inPointers[(size_t) ch] = edited->buffer.getReadPointer (ch);
                outPointers[(size_t) ch] = stretched->buffer.getWritePointer (ch);
            }

            // exact() is the library's whole-buffer offline call: it primes the
            // input latency and flushes the tail. process() is the streaming
            // call and left 100-160 ms of latency in the output (a stretched
            // chop started ~1/8 note late and lost its end).
            if (! stretcher.exact (inPointers.data(), length, outPointers.data(), outSamples))
            {
                // Too short to stretch meaningfully: resample instead of
                // returning silence.
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < outSamples; ++i)
                    {
                        const double pos = (double) i * (double) length / (double) outSamples;
                        const int i0 = juce::jlimit (0, length - 1, (int) pos);
                        const int i1 = juce::jlimit (0, length - 1, i0 + 1);
                        const float f = (float) (pos - (double) i0);
                        outPointers[(size_t) ch][i] = inPointers[(size_t) ch][i0] * (1.0f - f)
                                                      + inPointers[(size_t) ch][i1] * f;
                    }
            }
            edited = stretched;
            length = outSamples;
        }

        if (options.reverse)
            for (int ch = 0; ch < channels; ++ch)
                edited->buffer.reverse (ch, 0, length);

        if (options.removeDc)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                double sum = 0.0;

                for (int i = 0; i < length; ++i)
                    sum += edited->buffer.getSample (ch, i);

                const float mean = (float) (sum / juce::jmax (1, length));

                for (int i = 0; i < length; ++i)
                    edited->buffer.setSample (ch, i, edited->buffer.getSample (ch, i) - mean);
            }
        }

        if (options.normalize)
        {
            float peak = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
                peak = juce::jmax (peak, edited->buffer.getMagnitude (ch, 0, length));

            if (peak > 1.0e-6f)
                edited->buffer.applyGain (0.99f / peak);
        }

        if (std::abs (options.gainDb) > 1.0e-6)
            edited->buffer.applyGain (juce::Decibels::decibelsToGain ((float) options.gainDb));

        const int fadeIn = (int) (juce::jmax (0.0, options.fadeInMs) * edited->sampleRate / 1000.0);
        const int fadeOut = (int) (juce::jmax (0.0, options.fadeOutMs) * edited->sampleRate / 1000.0);

        if (fadeIn > 1)
            for (int ch = 0; ch < channels; ++ch)
                edited->buffer.applyGainRamp (ch, 0, juce::jmin (fadeIn, length), 0.0f, 1.0f);

        if (fadeOut > 1)
            for (int ch = 0; ch < channels; ++ch)
            {
                const int n = juce::jmin (fadeOut, length);
                edited->buffer.applyGainRamp (ch, length - n, n, 1.0f, 0.0f);
            }

        bandlimited::buildMipLevels (*edited);
        return edited;
    }
}
