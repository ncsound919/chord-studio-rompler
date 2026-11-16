#pragma once

#include <string>

namespace cs
{
    // Fixed 8-track arrangement. Enum order matches track index.
    enum class TrackRole
    {
        Bass = 0,
        Piano,
        Guitar,
        Synth,
        Pads,
        Strings,
        Lead,
        Rhythm
    };

    constexpr int kRoleCount = 8;

    const char* roleId (TrackRole role);
    const char* roleName (TrackRole role);
    const char* roleBlurb (TrackRole role);

    int modeCount (TrackRole role);
    const char* modeLabel (TrackRole role, int mode);

    struct RoleSettings
    {
        bool enabled = true;
        float gain = 1.0f;
        float pan = 0.5f;
        int octave = 0;        // -2..+2
        int mode = 0;          // role-specific (see modeLabel)
        int rate = 2;          // arp/pulse subdivisions per beat (1, 2, 4)
        float strumMs = 0.0f;  // guitar/rhythm roll
        float gatePct = 90.0f; // note length as % of the slot
    };

    struct ArrangementSettings
    {
        RoleSettings roles[kRoleCount];
        ArrangementSettings();
    };

    // Global performance macro applied over an arrangement: rhythm density,
    // sustain, strum and humanisation. Neutral values (density/sustain = 0.5,
    // strum = 0) leave the arrangement untouched.
    struct GrooveSettings
    {
        float density = 0.5f;    // 0..1 scales each role's subdivision rate
        float sustain = 0.5f;    // 0..1 scales each role's gate length
        float strum = 0.0f;      // 0..1 adds roll time to guitar/rhythm parts
        float swing = -1.0f;     // <0 = use the (blended) style's swing
        float humanize = 0.5f;   // >= 0.5 enables timing humanisation
    };

    ArrangementSettings applyGroove (const ArrangementSettings& base,
                                     const GrooveSettings& groove);

    // A genre-flavoured arrangement: role modes, subdivision rates, gates and
    // strum derived from the harmonic style's character. Changes how the tracks
    // play the notes without touching the notes themselves, so it backs the
    // "same progression, different genre" operation. Unknown ids return the
    // default arrangement.
    ArrangementSettings arrangementForGenre (const std::string& styleId);
}
