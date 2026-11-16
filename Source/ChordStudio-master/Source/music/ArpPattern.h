#pragma once

#include <string>
#include <vector>

namespace cs
{
    // -------------------------------------------------------------------------
    // Arpeggiator model, MPC/Akai style.
    //
    // ArpPattern is the pure step ordering: given a set of held notes and the
    // pattern parameters it produces the sequence of steps (each step is one or
    // more simultaneous MIDI notes, or a rest). It knows nothing about tempo,
    // swing or probability -- that is ArpEngine's clock.
    //
    // Phase 1 is the mode-based arp below (Up/Down/Incl/Excl/Rand/Order/Chord).
    // Phase 2 is the recorded MIDI-clip pattern bank ("Action: Pattern"); the
    // ArpAction enum reserves the slot so settings/serialization do not have to
    // change shape when it lands.
    // -------------------------------------------------------------------------

    enum class ArpAction
    {
        Arp,        // mode-based ordering (this file)
        Rhythm,     // generated rhythm lane (phase 2)
        Pattern     // recorded MIDI clip from the pattern bank (phase 2)
    };

    // The classic Akai arpeggiator type set.
    enum class ArpType
    {
        Up,     // low -> high
        Down,   // high -> low
        Incl,   // up then down, retriggering both endpoints
        Excl,   // up then down, endpoints not retriggered
        Rand,   // shuffled
        Order,  // as-played
        Chord   // all notes together
    };

    enum class LatchMode
    {
        Reset,  // a new chord replaces the latched set
        Add     // new notes are added to the latched set
    };

    // Step rate as a note division. Triplets are exact thirds.
    enum class ArpDivision
    {
        Quarter,            // 1/4  -> 1.0 beat
        Eighth,             // 1/8  -> 0.5 beats
        Sixteenth,          // 1/16 -> 0.25 beats
        EighthTriplet,      // 1/8T -> 1/3 beat
        SixteenthTriplet    // 1/16T-> 1/6 beat
    };

    struct ArpSettings
    {
        ArpAction action = ArpAction::Arp;
        ArpType type = ArpType::Up;
        int octaves = 1;             // 1..4 octave span
        int variation = 0;           // pattern-start rotation in steps (0 = off)
        int patternLength = 0;       // 0 = one natural cycle, else tile/trim to N
        ArpDivision division = ArpDivision::Sixteenth;

        double gatePct = 50.0;       // note length as % of one step, 1..400
        double swingPct = 50.0;      // 50 = straight, up to 75 = hard triplet swing
        int velocity = 100;          // base velocity 1..127
        double accentPct = 0.0;      // chance a step is accented
        double normalPct = 100.0;    // chance a step is normal (rest is the remainder)
        int accentBoost = 25;        // velocity added to an accented step

        bool latch = false;          // sustain-latch: notes survive key release
        LatchMode latchMode = LatchMode::Reset;
    };

    const char* arpActionId (ArpAction action);
    const char* arpTypeId (ArpType type);
    const char* arpTypeName (ArpType type);
    ArpType arpTypeFromId (const std::string& id);
    const char* arpDivisionId (ArpDivision division);
    const char* arpDivisionName (ArpDivision division);
    ArpDivision arpDivisionFromId (const std::string& id);

    // Length of one step, in quarter-note beats.
    double arpDivisionBeats (ArpDivision division);

    struct ArpStep
    {
        std::vector<int> notes;   // MIDI notes played together; empty == rest
    };

    struct ArpPattern
    {
        std::vector<ArpStep> steps;

        int length() const noexcept { return (int) steps.size(); }
        bool empty() const noexcept { return steps.empty(); }

        // Index-safe access: the pattern is a loop, so any integer wraps.
        // Returns an empty step for an empty pattern.
        const ArpStep& at (int index) const;
    };

    // Build the step ordering for a held-note set. `heldNotes` are MIDI values
    // in as-played order (that order is what ArpType::Order preserves and
    // ArpType::Chord stacks). `seed` makes ArpType::Rand deterministic.
    ArpPattern buildArpPattern (const std::vector<int>& heldNotes,
                                ArpType type,
                                int octaves = 1,
                                int variation = 0,
                                int patternLength = 0,
                                unsigned seed = 0);

    // Convenience overload driven by a settings block.
    ArpPattern buildArpPattern (const std::vector<int>& heldNotes,
                                const ArpSettings& settings,
                                unsigned seed = 0);
}
