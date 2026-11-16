#pragma once

#include <string>

namespace cs
{
    // Pure-C++ MPD226 mapping data (no JUCE), so the resolution logic is unit-testable.
    //
    // Defaults are the measured preset #15 layout from the existing soundlab rig:
    //   pads      bank A 36-51, B 52-67, C 68-83, D 84-99
    //   knobs     CC 3, 9, 14, 15
    //   faders    CC 20, 21, 22, 23   (tracks 5-8 use the placeholder bank 28-31)
    //   switches  CC 36, 37, 38, 39
    //   transport CC 118 play, 117 stop, 119 record
    // The unit is fully reassignable; every entry can be learned/overridden.
    struct MidiMapData
    {
        static constexpr int kPadCount = 64;      // 4 banks x 16
        static constexpr int kFaderCount = 8;
        static constexpr int kKnobCount = 4;
        static constexpr int kSwitchCount = 4;
        static constexpr int kTransportCount = 3; // play, stop, record
        static constexpr int kFunctionCount = 6;  // note repeat, full level, 16 levels,
                                                  // pad mute, erase, pad mode

        int padNotes[kPadCount];
        int faderCc[kFaderCount];
        int knobCc[kKnobCount];
        int switchCc[kSwitchCount];
        int transportCc[kTransportCount];
        // Dedicated performance buttons may arrive as CC or as notes depending on
        // the MPD preset, so both are learnable. -1 / 0 = unassigned.
        int functionCc[kFunctionCount];
        int functionNotes[kFunctionCount];
        int channelFilter = 0;                    // 0 = omni, else 1..16
        int velocityCurve = 1;                     // 0 = soft, 1 = linear, 2 = hard

        MidiMapData();

        // Restores the compiled-in measured layout (the preset the app ships
        // and the reference rig uses). Every entry can still be learned.
        void resetToDefaults();

        // Blanks every binding (pads/channels to -1, CCs to 0) so the layout can
        // be learned from scratch.
        void clearBindings();

        int padIndexForNote (int note, int channel) const;
        int faderIndexForCc (int cc, int channel) const;
        int knobIndexForCc (int cc, int channel) const;
        int switchIndexForCc (int cc, int channel) const;
        int transportIndexForCc (int cc, int channel) const;
        int functionIndexForCc (int cc, int channel) const;
        int functionIndexForNote (int note, int channel) const;

        bool channelMatches (int channel) const;

        // Clears any control currently bound to this note/CC, so learning a
        // control that is already in use replaces the old binding instead of
        // silently shadowing it. `exceptKind`/`exceptIndex` keep the control
        // being learned. Returns the number of bindings cleared.
        int clearNoteBinding (int note, const std::string& exceptKind, int exceptIndex);
        int clearCcBinding (int cc, const std::string& exceptKind, int exceptIndex);

        // Describes the first control bound to this note/CC, or an empty string.
        // Resolution order matches process(), so this names the control that
        // would actually win.
        std::string noteBindingName (int note) const;
        std::string ccBindingName (int cc) const;

        // Forces every field into a usable range. A map loaded from disk is
        // untrusted: a channel filter of, say, 99 matches nothing and would
        // silently swallow all MIDI input with no way to tell why.
        void sanitize();

        std::string toText() const;
        bool fromText (const std::string& text);
    };
}
