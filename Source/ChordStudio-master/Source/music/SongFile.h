#pragma once

#include <JuceHeader.h>
#include "chords/ChordEngine.h"
#include "music/TrackRole.h"

namespace cs
{
    // The song -- generator settings, the generated sections and chords
    // (voicings and bass included, so a reload is note-for-note identical
    // rather than re-rolled), the arrangement and the groove -- as the
    // <song> element of a .cstudio project (project format v2).
    //
    // Project v1 saved only the mixer and plugin graph: a user who saved,
    // quit and reopened got an empty song on a configured mixer.
    struct SongState
    {
        EngineSettings settings;
        GeneratedComposition composition;
        ArrangementSettings arrangement;
        GrooveSettings groove;
    };

    std::unique_ptr<juce::XmlElement> songToXml (const SongState& song);

    // Untrusted input: every field is range-checked and bounded; returns
    // false (leaving `song` untouched) when the element is not a usable song.
    bool songFromXml (const juce::XmlElement& xml, SongState& song, juce::String& error);
}
