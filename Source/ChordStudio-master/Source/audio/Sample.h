#pragma once

#include <JuceHeader.h>
#include <memory>
#include <vector>

namespace cs
{
    // Immutable decoded sample. Decoded off the audio thread and published to it
    // by shared_ptr, so the audio thread never allocates or blocks.
    struct Sample
    {
        juce::AudioBuffer<float> buffer;
        double sampleRate = 44100.0;
        juce::String name;
        juce::String sourcePath;
        int rootNote = 60;
        // Decoding stopped at SamplePool's length cap (the file is longer).
        bool truncated = false;
        // 2x-decimated copies of `buffer` (mips[0] = half rate, ...), built by
        // bandlimited::buildMipLevels before the sample is published. Empty is
        // valid: the reader then band-limits from level 0 with a capped kernel.
        std::vector<juce::AudioBuffer<float>> mips;

        int numSamples() const noexcept { return buffer.getNumSamples(); }
        int numChannels() const noexcept { return buffer.getNumChannels(); }
    };

    using SamplePtr = std::shared_ptr<const Sample>;
}
