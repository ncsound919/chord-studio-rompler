#pragma once

#include <string>
#include <vector>

#include "music/Progression.h"

namespace cs
{
    // One sounding note, positioned in quarter-note beats. Produced by the MIDI
    // importer and consumed by the detector; kept free of JUCE so the detector is
    // unit-testable in the pure theory library.
    struct DetectedNote
    {
        double startBeat = 0.0;      // onset, in quarter-note beats from the start
        double durationBeats = 1.0;  // sounding length
        int midi = 60;
        int velocity = 100;
    };

    struct ChordDetectorOptions
    {
        double hopBeats = 0.5;       // analysis grid (an eighth note)
        double minChordBeats = 0.5;  // drop runs shorter than this (passing motion)
        int maxChords = 64;          // cap the produced progression
    };

    // Segment note events on a beat grid, identify a chord per slot, coalesce
    // repeated chords, and detect the key. Fills `out`'s root/scale/chords (the
    // caller sets the name). Returns false when no harmony could be read.
    bool detectProgression (const std::vector<DetectedNote>& notes,
                            Progression& out,
                            const ChordDetectorOptions& options = {});

    // Name the chord formed by a set of MIDI pitches, e.g. {60,64,67,71} ->
    // "Cmaj7", {57,60,64} -> "Am", {59,62,67,71} -> "Bm7". Returns "" for an
    // empty set. Exposed for testing.
    std::string detectChordSymbol (const std::vector<int>& midiNotes);
}
