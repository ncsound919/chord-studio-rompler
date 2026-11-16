#pragma once

#include <JuceHeader.h>

#include "music/Progression.h"

// MIDI -> chord progression detection ("Convert To Progression").
//
// Reads a Standard MIDI File, pairs note-ons with note-offs into beat-positioned
// notes, and runs the pure ChordDetector over them. The result is a Progression
// whose `chords` are the detected chord symbols/voicings and whose root/scale are
// the detected key. The caller supplies the progression name.
namespace cs
{
    bool importProgressionFromMidi (const juce::File& file, Progression& out, juce::String& error);
}
