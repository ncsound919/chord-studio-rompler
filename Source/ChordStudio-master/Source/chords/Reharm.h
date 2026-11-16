#pragma once

#include "Harmony.h"
#include <cstddef>
#include <vector>

namespace cs
{
    enum class ReharmStrategy
    {
        Identity,
        TritoneSub,
        SecondaryDominant,
        Extension,
        ModalInterchange,
        ChromaticApproach,
        DiatonicPassing,
        DiminishedPassing,
        Backdoor,
        NegativeHarmony,
        IiVExpansion,
        TritoneSd
    };

    // One chord produced by a reharmonization, tagged with where it belongs on
    // the caller's existing time grid.
    struct ReharmedChord
    {
        ChordNode chord;

        // Index into the input progression whose slot this chord occupies.
        // Expansion strategies emit several chords sharing one origin; the
        // caller subdivides that slot's beats between them.
        std::size_t originIndex = 0;

        // False for the chord that stands in for the origin slot (every origin
        // has exactly one), true for passing/approach chords the strategy added.
        // Inserted chords are the ones to drop first when the beat grid is too
        // coarse to place the whole group at distinct positions.
        bool inserted = false;
    };

    // Reharmonize, keeping the mapping back onto the input progression's slots.
    // Use this when the caller owns a bar/beat grid that has to stay in sync.
    // `scaleId` selects the scale whose chord vocabulary the lookups consult, so
    // a minor/dorian song is not reharmonized with major-key chords.
    std::vector<ReharmedChord> reharmonizeMapped (const std::vector<ChordNode>& progression,
                                                  ReharmStrategy strategy,
                                                  const std::string& scaleId = "major");

    // Chords only. Convenient when there is no time grid to maintain.
    std::vector<ChordNode> reharmonize (const std::vector<ChordNode>& progression,
                                        ReharmStrategy strategy,
                                        const std::string& scaleId = "major");
}
