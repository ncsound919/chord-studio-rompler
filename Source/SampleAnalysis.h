#pragma once

#include <JuceHeader.h>

namespace romp
{
    /** Estimates the sounding MIDI note of a one-shot.

        Uses a harmonic-product spectrum over a steady window. Returns -1 when
        the material has no clear periodicity (percussion, noise), so callers
        can fall back to a filename root or C4. The result is the *recorded*
        pitch, which a sampler needs in order to repitch from the right root.
    */
    int detectRootNote (const juce::AudioBuffer<float>& buffer, double sampleRate);

    /** Reads a short window from a file and detects its root. Message thread. */
    int detectRootNoteFromFile (const juce::File& file, juce::AudioFormatManager& formats,
                                int maxSamples = 262144);
}
