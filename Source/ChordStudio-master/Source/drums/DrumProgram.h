#pragma once

#include "DrumTypes.h"

namespace cs
{
    // MPC 2.10's default pad-note map for pads 1..128 (banks A-H), read from a
    // real Program .xpm <PadNoteMap>.
    int defaultPadNote (int padIndex);

    DrumProgramSettings makeDefaultDrumProgram();

    // True when triggering `padIndex` should silence a voice currently playing
    // `otherPad`: same non-zero mute group, and not the same pad.
    bool drumMuteGroupChokes (const DrumProgramSettings& program, int padIndex, int otherPad);
}
