#pragma once

#include <string>
#include <vector>

namespace cs
{
    // MPC Pad Perform "Type" (MPC software manual). What each pad maps to.
    enum class PadPerformType
    {
        Chromatic = 0,        // one semitone per pad; in-scale pads are lit
        Notes = 1,            // one scale degree per pad
        Chords = 2,           // a diatonic chord rooted on each scale degree
        ChromaticChords = 3,  // a fixed chord quality on each scale degree
        Progressions = 4,     // one chord of a .progression per pad
        Custom = 5            // user note map (resolved by the caller)
    };

    // Chord qualities available in Chromatic-Chords mode: any chord type,
    // regardless of the key determined by the scale.
    enum class PadChordQuality
    {
        Major = 0, Minor, Dominant7, Major7, Minor7, Sus2, Sus4,
        Diminished, Augmented, Major6, Minor6, Major9, Minor9, Dominant9
    };

    // Mirrors MPC's Pad Perform Settings.xml keys:
    //   PadPerform.{Type, ScaleType, BaseNote, ScaleBasedChord, ChromaticChord,
    //               BankBehaviour, StartOctave, ProgressionName, Velocity}
    // plus ChordStudio's "Constrain notes to scale".
    struct PadPerformSettings
    {
        PadPerformType type = PadPerformType::Progressions;
        std::string scaleId;          // ScaleType; empty = composition scale
        int baseNotePc = -1;          // BaseNote pitch class; -1 = composition key
        int startOctave = 0;          // register shift, clamped to -2..+2
        int scaleBasedChord = 0;      // triads / sevenths / ninths (0..2)
        PadChordQuality chromaticChord = PadChordQuality::Major;
        bool constrainToScale = true; // "Constrain notes to scale"
        int bankBehaviour = 0;        // 0 = continue across banks, 1 = reset per bank
        int velocity = 85;            // 1..127
        std::string progressionName;
    };

    // Composition state the pad mapping is resolved against.
    struct PadPerformContext
    {
        int keyPc = 0;
        std::string scaleId = "major";
    };

    // Semitone intervals above the root for a chromatic chord quality.
    std::vector<int> padChordQualityIntervals (PadChordQuality);

    // Enum <-> string round-trip for the settings file. Unknown names fall back
    // to the supplied default rather than throwing.
    const char* padPerformTypeName (PadPerformType);
    PadPerformType padPerformTypeFromName (const std::string&,
                                           PadPerformType fallback = PadPerformType::Progressions);
    const char* padChordQualityName (PadChordQuality);
    PadChordQuality padChordQualityFromName (const std::string&,
                                             PadChordQuality fallback = PadChordQuality::Major);

    // MIDI notes a single pad plays. `padIndex` runs 0..padCount-1 across the
    // four 16-pad banks. Progressions and Custom are resolved by the caller
    // (they own the progression bank / custom map), so this returns {} for them.
    std::vector<int> padPerformNotes (const PadPerformSettings&,
                                      const PadPerformContext&,
                                      int padIndex,
                                      int padCount = 64);
}
