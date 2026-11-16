#pragma once

#include <cctype>
#include <string>
#include <vector>

namespace cs
{
    // MPC's chord "role" (MPC manual: Convert To Progression). It describes
    // where the chord sits relative to its root - not its harmonic function.
    enum class ProgressionRole
    {
        Unknown,
        Root,
        Normal,
        AboveRoot,
        BelowRoot
    };

    // Case- and whitespace-insensitive; anything unrecognised is Unknown. The
    // raw string is preserved in ProgressionChord::role for round-tripping.
    inline ProgressionRole progressionRoleFromName (const std::string& name)
    {
        std::string key;
        key.reserve (name.size());

        for (char c : name)
            if (! std::isspace ((unsigned char) c))
                key += (char) std::tolower ((unsigned char) c);

        if (key == "root")      return ProgressionRole::Root;
        if (key == "normal")    return ProgressionRole::Normal;
        if (key == "aboveroot") return ProgressionRole::AboveRoot;
        if (key == "belowroot") return ProgressionRole::BelowRoot;

        return ProgressionRole::Unknown;
    }

    // MPC .progression file contents: a named set of chords with MIDI notes.
    struct ProgressionChord
    {
        std::string name;
        std::string role;      // Root / Normal / AboveRoot / BelowRoot (raw)
        ProgressionRole roleKind = ProgressionRole::Unknown;
        std::vector<int> notes;
        // Generated bass note (MIDI). -1 = none (e.g. an imported MPC file).
        // Extension field; MPC ignores it, Recourse uses it to score register
        // collisions the way the Critic does.
        int bassMidi = -1;
    };

    struct Progression
    {
        std::string name;
        std::string rootNote;  // as written by MPC, e.g. "C", "A#"
        std::string scale;     // MPC display name, e.g. "Natural Minor"
        std::string scaleId;   // resolved ChordStudio scale id ("" if unknown)
        int rootPc = -1;       // root pitch class 0..11 (-1 if unknown)
        int recordingOctave = 4;
        // Arrangement quality from the Critic (0..100, higher is better). -1
        // means "not scored" (e.g. an imported MIDI progression that was never
        // critiqued). Carried in the .progression export so external tooling
        // (Recourse) can use it as a training target.
        int score = -1;
        // Generation context (extension fields; "" when unknown/imported).
        std::string styleId;   // harmonic personality
        std::string writerId;  // form / arrangement personality
        std::vector<ProgressionChord> chords;
    };
}
