#pragma once

#include "Chord.h"

#include <optional>
#include <string>

namespace cs
{
    // Maps a written chord quality ("M7", "-7b5", "(add11)", "7+", "maj7+5",
    // ChordSeqAI tokens, ...) to the canonical spec used by chordSpecLibrary.
    // Returns false when the quality is not one the engine can voice -- the
    // caller must surface that rather than guess. (The old normalizer fell
    // back to a major triad for 37% of the ChordSeqAI vocabulary, including
    // minor chords, and rewrote add11 as add9 and 7sus2 as 7sus4.)
    bool normalizeChordQuality (const std::string& raw, std::string& canonical);

    // "Cmaj7", "F#m7b5", "Am7/G", "Bb13sus4". nullopt for an unknown root or quality.
    std::optional<Chord> parseChordSymbolStrict (const std::string& text);

    // Pitch class of a note name ("C", "F#", "Bb"), or -1.
    int pitchClassFromName (const std::string& name);
}
