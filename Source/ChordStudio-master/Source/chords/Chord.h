#pragma once

#include <string>
#include <vector>

namespace cs
{
    inline constexpr int kPitchClassCount = 12;

    const char* pitchClassName (int pitchClass);
    int midiForPitchClass (int pitchClass, int octave);
    int pitchClassFromMidi (int midiNote);

    struct ChordSpec
    {
        std::string symbol;
        std::vector<int> intervals;   // semitones from root (compound for 9/11/13)
        std::vector<int> essential;   // indices into `intervals` that a voicing must contain
    };

    const std::vector<ChordSpec>& chordSpecLibrary();
    const ChordSpec* findChordSpec (const std::string& symbol);
    // Intervals for a quality: the table, else the compositional grammar
    // ("7#5b9", "mmaj11", "13b9", "add#11"...). False when neither knows it.
    bool chordQualityIntervals (const std::string& quality, std::vector<int>& intervals);

    // 0 major, 1 minor, 2 dominant, 3 diminished, 4 augmented, 5 suspended, -1 unknown
    int chordFamily (const std::string& symbol);
    bool isDominantQuality (const std::string& symbol);

    struct Chord
    {
        int rootPc = 0;
        std::string spec = "";
        int slashBassPc = -1;

        std::string symbol() const;
        std::vector<int> intervals() const;
        std::vector<int> essentialIntervals() const;
        std::vector<int> pitchClasses() const;
    };

    Chord transposeChord (const Chord& chord, int semitones);
}
