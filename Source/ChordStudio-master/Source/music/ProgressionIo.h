#pragma once

#include <JuceHeader.h>

#include "music/Progression.h"

// .progression document parsing.
//
// Extracted from ProgressionLibraryController so the untrusted-input path is a
// single testable function rather than logic buried inside a file-dialog
// callback. Takes the whole parsed document (the JSON that contains a
// top-level "progression" object) and fills `out` on success. On failure it
// sets `error` and returns false; malformed input must never throw.
namespace cs
{
    bool parseProgression (const juce::var& document, Progression& out, juce::String& error);
}
