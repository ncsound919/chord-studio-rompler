#pragma once

#include "ChordEngine.h"

namespace cs
{
    // Fields the caller wants to keep fixed while everything else is re-rolled.
    struct RandomizeLocks
    {
        bool key = false;
        bool scale = false;
        bool style = false;
        bool writer = false;
        bool complexity = false;
        bool reharm = false;
        bool tempo = false;
        bool form = false;   // sections + barsPerSection
        bool facets = false; // archetype + keys/bass/guitar personas
    };

    // Rolls a fresh, musically plausible EngineSettings. With seed == 0 the
    // selection is non-deterministic and the progression seed is left at 0 (the
    // engine picks a new one per generate); with a non-zero seed the roll is
    // reproducible and the progression seed is fixed to it.
    EngineSettings randomizeSettings (const EngineSettings& base,
                                      const RandomizeLocks& locks,
                                      unsigned seed = 0);
}
