#pragma once

#include "Sample.h"

namespace cs
{
    // Decodes audio files into immutable Samples. Message/background thread only.
    class SamplePool
    {
    public:
        SamplePool();

        SamplePtr load (const juce::File& file, juce::String& error);

        // Decodes from memory (e.g. a file dropped onto the web UI).
        SamplePtr loadFromMemory (const void* data, size_t size,
                                  const juce::String& name, juce::String& error);

    private:
        juce::AudioFormatManager formats;
    };
}
