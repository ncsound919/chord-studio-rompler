#include "TrackRole.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        const char* kBassModes[]   = { "Root", "Root+Fifth", "Octaves", "Walking" };
        const char* kVoicingModes[]= { "Close", "Drop2", "Drop3", "Rootless", "Spread" };
        const char* kGuitarModes[] = { "Close", "Drop2", "Spread" };
        const char* kSynthModes[]  = { "Chord", "Arp Up", "Arp Down", "Pulse" };
        const char* kSimpleModes[] = { "Sustain", "Swell" };
        const char* kStringModes[] = { "Sustain", "Legato" };
        const char* kLeadModes[]   = { "Chord Tones", "Motif", "Arp" };
        const char* kRhythmModes[] = { "Stabs", "Offbeat", "Syncopated" };
    }

    const char* roleId (TrackRole role)
    {
        switch (role)
        {
            case TrackRole::Bass:    return "bass";
            case TrackRole::Piano:   return "piano";
            case TrackRole::Guitar:  return "guitar";
            case TrackRole::Synth:   return "synth";
            case TrackRole::Pads:    return "pads";
            case TrackRole::Strings: return "strings";
            case TrackRole::Lead:    return "lead";
            case TrackRole::Rhythm:  return "rhythm";
        }
        return "track";
    }

    const char* roleName (TrackRole role)
    {
        switch (role)
        {
            case TrackRole::Bass:    return "Bass";
            case TrackRole::Piano:   return "Piano";
            case TrackRole::Guitar:  return "Guitar";
            case TrackRole::Synth:   return "Synth";
            case TrackRole::Pads:    return "Pads";
            case TrackRole::Strings: return "Strings";
            case TrackRole::Lead:    return "Lead";
            case TrackRole::Rhythm:  return "Rhythm";
        }
        return "Track";
    }

    const char* roleBlurb (TrackRole role)
    {
        switch (role)
        {
            case TrackRole::Bass:    return "Low end: root motion with fifth/octave/walking";
            case TrackRole::Piano:   return "Comping voicings, voice-led";
            case TrackRole::Guitar:  return "Strums and spread voicings";
            case TrackRole::Synth:   return "Arps, pulses and chord stabs";
            case TrackRole::Pads:    return "Sustained upper chord tones";
            case TrackRole::Strings: return "Sustained high string bed";
            case TrackRole::Lead:    return "Melody: motif, chord tones, arp";
            case TrackRole::Rhythm:  return "Rhythmic chord stabs";
        }
        return "";
    }

    int modeCount (TrackRole role)
    {
        switch (role)
        {
            case TrackRole::Bass:    return 4;
            case TrackRole::Piano:   return 5;
            case TrackRole::Guitar:  return 3;
            case TrackRole::Synth:   return 4;
            case TrackRole::Pads:    return 2;
            case TrackRole::Strings: return 2;
            case TrackRole::Lead:    return 3;
            case TrackRole::Rhythm:  return 3;
        }
        return 1;
    }

    const char* modeLabel (TrackRole role, int mode)
    {
        const int n = modeCount (role);
        const int i = n > 0 ? ((mode % n) + n) % n : 0;

        switch (role)
        {
            case TrackRole::Bass:    return kBassModes[i];
            case TrackRole::Piano:   return kVoicingModes[i];
            case TrackRole::Guitar:  return kGuitarModes[i];
            case TrackRole::Synth:   return kSynthModes[i];
            case TrackRole::Pads:    return kSimpleModes[i];
            case TrackRole::Strings: return kStringModes[i];
            case TrackRole::Lead:    return kLeadModes[i];
            case TrackRole::Rhythm:  return kRhythmModes[i];
        }
        return "-";
    }

    ArrangementSettings::ArrangementSettings()
    {
        // Bass
        roles[0].mode = 1;                 // Root+Fifth
        roles[0].octave = -2;

        // Piano
        roles[1].mode = 1;                 // Drop2
        roles[1].gatePct = 92.0f;

        // Guitar
        roles[2].mode = 1;                 // Drop2
        roles[2].strumMs = 18.0f;
        roles[2].gatePct = 70.0f;

        // Synth
        roles[3].mode = 1;                 // Arp Up
        roles[3].rate = 2;
        roles[3].gatePct = 45.0f;

        // Pads
        roles[4].mode = 0;                 // Sustain
        roles[4].octave = 1;
        roles[4].gatePct = 130.0f;

        // Strings
        roles[5].mode = 0;
        roles[5].octave = 1;
        roles[5].gatePct = 130.0f;

        // Lead
        roles[6].mode = 1;                 // Motif
        roles[6].octave = 1;
        roles[6].rate = 2;
        roles[6].gatePct = 90.0f;

        // Rhythm
        roles[7].mode = 0;                 // Stabs
        roles[7].gatePct = 35.0f;
        roles[7].strumMs = 8.0f;
    }

    ArrangementSettings applyGroove (const ArrangementSettings& base,
                                     const GrooveSettings& groove)
    {
        ArrangementSettings out = base;

        const double density = std::clamp ((double) groove.density, 0.0, 1.0);
        const double sustain = std::clamp ((double) groove.sustain, 0.0, 1.0);
        const double strumExtra = std::clamp ((double) groove.strum, 0.0, 1.0) * 60.0;

        // 0.5 is neutral, so a half slider reproduces the per-role setting.
        const double densityFactor = 0.5 + density;   // 0.5 .. 1.5
        const double sustainFactor = 0.5 + sustain;   // 0.5 .. 1.5

        for (auto& role : out.roles)
        {
            role.rate = std::clamp ((int) std::lround ((double) role.rate * densityFactor), 1, 4);
            role.gatePct = (float) std::clamp ((double) role.gatePct * sustainFactor, 15.0, 160.0);
            role.strumMs = (float) std::clamp ((double) role.strumMs + strumExtra, 0.0, 90.0);
        }

        return out;
    }

    ArrangementSettings arrangementForGenre (const std::string& styleId)
    {
        ArrangementSettings out;

        auto set = [&out] (TrackRole role, int mode, int octave, float gatePct, int rate, float strumMs)
        {
            auto& r = out.roles[(size_t) role];
            r.mode = mode;
            r.octave = octave;
            r.gatePct = gatePct;
            r.rate = rate;
            r.strumMs = strumMs;
        };

        auto has = [&styleId] (const char* needle)
        {
            return styleId.find (needle) != std::string::npos;
        };

        // Families are matched by id substring so CSV-added styles in the same
        // lineage get the same treatment. Values stay inside each role's mode
        // count (see modeCount).
        if (has ("jazz") || has ("souljazz"))
        {
            set (TrackRole::Bass,    3, -2,  95.0f, 2,  0.0f);   // walking
            set (TrackRole::Piano,   3,  0,  90.0f, 2,  0.0f);   // rootless
            set (TrackRole::Guitar,  1,  0,  70.0f, 2, 16.0f);   // drop2
            set (TrackRole::Synth,   1,  0,  45.0f, 2,  0.0f);   // arp up
            set (TrackRole::Rhythm,  2,  0,  40.0f, 2,  8.0f);   // syncopated
        }
        else if (has ("ballad") || has ("nocturne") || has ("silk"))
        {
            set (TrackRole::Bass,    0, -2, 130.0f, 1,  0.0f);   // root, sustained
            set (TrackRole::Piano,   1,  0, 120.0f, 2,  0.0f);   // drop2
            set (TrackRole::Pads,    1,  1, 160.0f, 1,  0.0f);   // swell
            set (TrackRole::Strings, 1,  1, 160.0f, 1,  0.0f);   // legato
            set (TrackRole::Synth,   3,  0,  70.0f, 1,  0.0f);   // pulse
        }
        else if (has ("funk") || has ("murk") || has ("groove") || has ("street") || has ("mack"))
        {
            set (TrackRole::Bass,    2, -2,  45.0f, 2,  0.0f);   // octaves, staccato
            set (TrackRole::Piano,   0,  0,  40.0f, 2,  0.0f);   // close stabs
            set (TrackRole::Guitar,  0,  0,  35.0f, 2, 24.0f);   // close, heavy strum
            set (TrackRole::Rhythm,  0,  0,  30.0f, 2, 12.0f);   // stabs
            set (TrackRole::Synth,   0,  1,  50.0f, 2,  0.0f);   // chord
        }
        else if (has ("gospel") || has ("choir") || has ("praise") || has ("shout")
                 || has ("sanctified") || has ("quartet") || has ("vocal-jazz"))
        {
            set (TrackRole::Bass,    1, -2,  95.0f, 2,  0.0f);   // root+fifth
            set (TrackRole::Piano,   1,  0, 100.0f, 2,  0.0f);   // drop2
            set (TrackRole::Pads,    0,  1, 140.0f, 1,  0.0f);   // sustain
            set (TrackRole::Rhythm,  1,  0,  60.0f, 2,  8.0f);   // offbeat
            set (TrackRole::Lead,    1,  1,  90.0f, 2,  0.0f);   // motif
        }
        else if (has ("dance") || has ("disco") || has ("glitter"))
        {
            set (TrackRole::Bass,    2, -2,  60.0f, 2,  0.0f);   // octaves
            set (TrackRole::Synth,   1,  0,  55.0f, 4,  0.0f);   // arp up, busy
            set (TrackRole::Pads,    1,  1, 150.0f, 1,  0.0f);   // swell
            set (TrackRole::Rhythm,  1,  0,  50.0f, 2,  6.0f);   // offbeat
        }
        else if (has ("pop") || has ("sunshine") || has ("falsetto") || has ("circle")
                 || has ("tonal") || has ("message"))
        {
            set (TrackRole::Bass,    0, -2,  85.0f, 2,  0.0f);   // root
            set (TrackRole::Piano,   0,  0,  85.0f, 2,  0.0f);   // close
            set (TrackRole::Guitar,  1,  0,  75.0f, 2, 10.0f);   // drop2
            set (TrackRole::Rhythm,  1,  0,  55.0f, 2,  6.0f);   // offbeat
        }
        // else: the default ArrangementSettings is already a sensible bed.

        return out;
    }
}
