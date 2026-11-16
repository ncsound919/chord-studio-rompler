#pragma once

#include "Sequence.h"
#include <string>

namespace cs
{
    // Writes a Standard MIDI File (format 1, PPQ 480) with one MTrk per track.
    bool writeMidiFile (const Sequence& sequence, const std::string& path);
}
