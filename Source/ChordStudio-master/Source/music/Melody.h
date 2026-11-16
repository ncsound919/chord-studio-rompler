#pragma once

#include "Sequence.h"
#include "TrackRole.h"
#include "chords/ChordEngine.h"
#include <string>
#include <vector>

namespace cs
{
    struct SectionPlan
    {
        std::string sectionId;
        int energy = 50;          // 0-100
        int complexity = 2;       // 1-3
        std::string role;
    };

    struct MacroPlan
    {
        std::vector<SectionPlan> sections;
        std::string arcType;
        std::string description;
    };

    // Ported from the arc planner: role-based energy, position adjustments,
    // interior smoothing, and an inferred dynamic arc.
    MacroPlan planSongArc (const std::vector<GeneratedSection>& sections);

    // Motif-based melody over the generated harmony.
    std::vector<NoteEvent> generateMelodyForSection (const GeneratedSection& section,
                                                     int keyPc,
                                                     const std::string& scaleId,
                                                     unsigned seed,
                                                     int energy,
                                                     int complexity);

    // Build a full 8-role arrangement sequence (bass, piano, guitar, synth,
    // pads, strings, lead, rhythm) with swing and humanization applied.
    Sequence buildSequence (const GeneratedComposition& composition,
                            int keyPc,
                            unsigned seed,
                            const ArrangementSettings& arrangement,
                            double swingAmount = 0.0,
                            bool humanize = true);
}
