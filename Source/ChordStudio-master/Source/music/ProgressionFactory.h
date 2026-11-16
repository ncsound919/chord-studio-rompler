#pragma once

#include "chords/ChordEngine.h"
#include "music/Progression.h"

#include <string>
#include <vector>

namespace cs
{
    // Convert a generated composition into an MPC-style .progression. Chords
    // come from the generated flat list (one per harmonic change, consecutive
    // repeats collapsed), each carrying the voiced MIDI notes so Pad Perform's
    // Progression mode and the library can play them.
    Progression progressionFromComposition (const GeneratedComposition& comp,
                                            const std::string& name);

    // Generate a small starter bank of progressions through the real generation
    // engine (built-in styles/writers, so it works even before the data CSV
    // files load). Deterministic: every entry is seeded explicitly, so two runs
    // produce the same bank. Used to seed the progression library so Pad
    // Perform's Progression mode is never empty on a fresh machine.
    std::vector<Progression> generateStarterProgressions();

    // Customisable random generation. A field that is set is kept fixed (its
    // lock is enabled); a field left at its "roll" default is re-rolled by
    // randomizeSettings. With seed == 0 the roll is non-deterministic; with a
    // non-zero seed it is reproducible and the progression seed is pinned.
    struct RandomProgressionParams
    {
        int keyPc = -1;           // -1 = roll a key
        std::string scale;        // empty = roll a scale
        std::string styleId;      // empty = roll a style
        std::string writerId;     // empty = roll a writer
        int complexity = 0;       // 0 = roll complexity (1..3)
        unsigned seed = 0;        // 0 = non-deterministic
    };

    Progression generateRandomProgression (const RandomProgressionParams& params);
}