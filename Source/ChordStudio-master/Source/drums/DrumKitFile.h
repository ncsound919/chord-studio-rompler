#pragma once

#include <JuceHeader.h>
#include "DrumTypes.h"
#include "StepSequencer.h"
#include <array>
#include <string>
#include <vector>

namespace cs
{
    // A full drum kit: program, all patterns, the song chain, and the sample
    // references. Samples with a path are referenced; samples without one (e.g.
    // drag-and-dropped) are embedded as base64 WAV so the kit is self-contained.
    // `samplePaths` is indexed [pad][layer] so all four velocity layers
    // round-trip; `sampleData` embeds the primary layer only.
    //
    // .csk format version 2: each <Pad> persists its per-pad sound design
    // (filterType, filterCutoff, filterResonance, filterEnvAmount, csFilterShape),
    // amp envelope (ampAttackMs, ampDecayMs, ampSustain, ampReleaseMs), audioRoute,
    // and the primary layer's slice region (sliceStart/sliceEnd/offset); the alt
    // velocity layers persist their slice fields on the <Layer> children. Version 1
    // files still load — every new field defaults when its attribute is absent.
    // Large (8 patterns x 128 pads x 128 steps): allocate on the heap.
    struct DrumKitData
    {
        DrumProgramSettings program;
        std::array<StepSequencer, kDrumPatternCount> patterns;
        int patternIndex = 0;
        std::vector<int> chain;
        // Repeat count per chain entry (song mode); parallel to `chain`.
        std::vector<int> chainRepeats;
        bool chainMode = false;
        // Live-record quantize in steps; 0 = off (Time Correct off).
        int recordQuantize = 1;
        std::array<std::array<std::string, kDrumLayerCount>, kDrumPadCount> samplePaths;
        std::array<std::string, kDrumPadCount> sampleData;
    };

    bool saveDrumKit (const DrumKitData& kit, const juce::File& file, juce::String& error);
    bool loadDrumKit (const juce::File& file, DrumKitData& kit, juce::String& error);
}
