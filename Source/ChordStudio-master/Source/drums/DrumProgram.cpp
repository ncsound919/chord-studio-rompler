#include "DrumProgram.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        // The MPC 2.10 default <PadNoteMap> for all 128 pads (banks A-H), read
        // from a real Program .xpm.
        const int kDefaultPadNotes[kDrumPadCount] = {
            37, 36, 42, 82, 40, 38, 46, 44, 48, 47, 45, 43, 49, 55, 51, 53,
            54, 69, 81, 80, 65, 66, 76, 77, 56, 62, 63, 64, 73, 74, 71, 39,
            52, 57, 58, 59, 60, 61, 67, 68, 70, 72, 75, 78, 79, 35, 41, 50,
            83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98,
            19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34,
            99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114,
            115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 0, 1, 2,
            3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18
        };
    }

    int drumBankOf (int padIndex)
    {
        return padIndex / kDrumPadsPerBank;
    }

    int drumPadInBank (int padIndex)
    {
        return padIndex % kDrumPadsPerBank;
    }

    int drumPadIndex (int bank, int slot)
    {
        return bank * kDrumPadsPerBank + slot;
    }

    int drumVelocityFromFloat (float velocity)
    {
        return (int) std::lround ((double) std::clamp (velocity, 0.0f, 1.0f) * 127.0);
    }

    int drumLayerIndexForVelocity (const DrumPad& pad, int velocity)
    {
        const int v = std::clamp (velocity, 0, 127);

        if (pad.layer.active && v >= pad.layer.velStart && v <= pad.layer.velEnd)
            return 0;

        for (int i = 0; i < (int) pad.altLayers.size(); ++i)
        {
            const auto& l = pad.altLayers[(size_t) i];

            if (l.active && v >= l.velStart && v <= l.velEnd)
                return i + 1;
        }

        // No layer claims this velocity: fall back to the primary so a
        // single-layer pad (the common case) always plays.
        return 0;
    }

    const DrumLayer& drumLayerAt (const DrumPad& pad, int layerIndex)
    {
        const int i = std::clamp (layerIndex, 0, kDrumLayerCount - 1);
        return i == 0 ? pad.layer : pad.altLayers[(size_t) (i - 1)];
    }

    const DrumLayer& drumLayerForVelocity (const DrumPad& pad, int velocity)
    {
        return drumLayerAt (pad, drumLayerIndexForVelocity (pad, velocity));
    }

    int defaultPadNote (int padIndex)
    {
        if (padIndex < 0 || padIndex >= kDrumPadCount)
            return 36;

        return kDefaultPadNotes[padIndex];
    }

    DrumProgramSettings makeDefaultDrumProgram()
    {
        DrumProgramSettings program;

        for (int i = 0; i < kDrumPadCount; ++i)
        {
            program.pads[i].padNote = kDefaultPadNotes[i];
            program.pads[i].outputChannel = i % kDrumChannelCount;
        }

        return program;
    }

    bool drumMuteGroupChokes (const DrumProgramSettings& program, int padIndex, int otherPad)
    {
        if (padIndex == otherPad)
            return false;

        if (padIndex < 0 || padIndex >= kDrumPadCount || otherPad < 0 || otherPad >= kDrumPadCount)
            return false;

        const int group = program.pads[padIndex].muteGroup;

        return group != 0 && program.pads[otherPad].muteGroup == group;
    }
}
