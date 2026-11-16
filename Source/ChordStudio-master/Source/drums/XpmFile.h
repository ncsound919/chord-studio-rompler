#pragma once

#include <JuceHeader.h>
#include "DrumTypes.h"

namespace cs
{
    // Reads/writes MPC 2.x drum Program files (.xpm). The parser covers the
    // full MPC program surface: 128 pads x 4 velocity layers, including the
    // per-pad filter/amp/pitch envelopes, slice extents, warp and LFO
    // passthrough, routing, and per-layer randomization.
    bool importXpm (const juce::File& file, DrumProgramSettings& out, juce::String& error);
    bool exportXpm (const DrumProgramSettings& program, const juce::File& file,
                    const juce::String& programName, juce::String& error);
}
