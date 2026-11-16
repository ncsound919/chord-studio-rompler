#pragma once

#include <JuceHeader.h>

#include "music/PadPerform.h"

// MPC-style Pad Perform persistence.
//
// ChordStudio's layout mirrors MPC's "Pad Perform Settings.xml": a root
// <PadPerformSettings> element whose children are named with MPC's own keys
// (PadPerform.Type, PadPerform.ScaleType, PadPerform.BaseNote, ...). Loading is
// defensive - a truncated or hostile file degrades to an error, every numeric
// field is clamped, and an unknown enum name falls back to its default.
namespace cs
{
    bool savePadPerformSettings (const PadPerformSettings& settings,
                                 const juce::File& file,
                                 juce::String& error);

    bool loadPadPerformSettings (const juce::File& file,
                                 PadPerformSettings& out,
                                 juce::String& error);
}
