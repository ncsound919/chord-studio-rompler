#include "SamplePool.h"
#include "BandLimited.h"

#include <limits>

namespace cs
{
    namespace
    {
        // A sample is loaded and decoded whole, so both its declared length and
        // the decoded size must be bounded. `lengthInSamples` comes straight
        // from the file header and is only limited by INT_MAX there, which lets
        // a ~64-byte WAV claim gigabytes and throw bad_alloc out of the bridge.
        constexpr double kMaxSampleSeconds = 600.0;
        constexpr double kMaxSampleRate = 384000.0;

        juce::int64 boundedLengthInSamples (juce::AudioFormatReader& reader)
        {
            const auto sampleRate = reader.sampleRate > 0.0 ? reader.sampleRate : 44100.0;
            auto maxSamples = (juce::int64) (kMaxSampleSeconds * juce::jmin (sampleRate, kMaxSampleRate));
            maxSamples = juce::jmin (maxSamples, (juce::int64) std::numeric_limits<int>::max() - 1);

            // The declaration cannot exceed what the stream can physically hold.
            // 128 frames per byte is deliberately loose: even very low-bitrate
            // compressed audio (a few kbps) stays above 1/64 byte per decoded
            // frame, so this never truncates a real file, while a 44-byte
            // header claiming gigabytes is still bounded to a few thousand
            // frames. It is not a bytes-per-frame guess for any specific codec.
            if (reader.input != nullptr)
            {
                const auto totalBytes = reader.input->getTotalLength();

                if (totalBytes > 0)
                    maxSamples = juce::jmin (maxSamples,
                                             totalBytes > maxSamples / 128 ? maxSamples : totalBytes * 128);
            }

            return juce::jmin (maxSamples, reader.lengthInSamples);
        }

        SamplePtr buildSample (juce::AudioFormatReader& reader, const juce::String& name,
                               const juce::String& sourcePath, juce::String& error)
        {
            const int numSamples = (int) boundedLengthInSamples (reader);

            if (numSamples <= 0 || reader.numChannels <= 0)
            {
                error = "Empty audio data: " + name;
                return nullptr;
            }

            auto sample = std::make_shared<Sample>();
            sample->sampleRate = reader.sampleRate > 0.0 ? reader.sampleRate : 44100.0;
            sample->name = name;
            sample->sourcePath = sourcePath;
            sample->truncated = (juce::int64) numSamples < reader.lengthInSamples;

            const int channels = juce::jlimit (1, 2, (int) reader.numChannels);

            try
            {
                sample->buffer.setSize (channels, numSamples);
                sample->buffer.clear();

                reader.read (&sample->buffer, 0, numSamples, 0, true, channels > 1);
                bandlimited::buildMipLevels (*sample);   // pitched-up playback reads these
            }
            catch (const std::exception& e)
            {
                error = "Could not decode " + name + ": " + juce::String (e.what());
                return nullptr;
            }
            catch (...)
            {
                error = "Could not decode " + name;
                return nullptr;
            }

            return sample;
        }
    }

    SamplePool::SamplePool()
    {
        formats.registerBasicFormats();
    }

    SamplePtr SamplePool::load (const juce::File& file, juce::String& error)
    {
        error.clear();

        if (! file.existsAsFile())
        {
            error = "File not found: " + file.getFullPathName();
            return nullptr;
        }

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr)
        {
            error = "Unsupported audio format: " + file.getFileName();
            return nullptr;
        }

        return buildSample (*reader, file.getFileNameWithoutExtension(),
                            file.getFullPathName(), error);
    }

    SamplePtr SamplePool::loadFromMemory (const void* data, size_t size,
                                          const juce::String& name, juce::String& error)
    {
        error.clear();

        if (data == nullptr || size == 0)
        {
            error = "Empty sample data";
            return nullptr;
        }

        auto stream = std::make_unique<juce::MemoryInputStream> (data, size, false);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (std::move (stream)));

        if (reader == nullptr)
        {
            error = "Unsupported or corrupt audio data: " + name;
            return nullptr;
        }

        return buildSample (*reader, name, {}, error);
    }
}
