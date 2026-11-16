#pragma once

#include "ArpPattern.h"
#include "Sequence.h"

#include <random>
#include <vector>

namespace cs
{
    struct ArpEvent
    {
        double beat = 0.0;         // relative to the block start, in beats
        int midi = 60;
        int velocity = 100;
        double durationBeats = 0.1;
    };

    // Stateful arpeggiator over ArpPattern. It owns the held/latched note set
    // and the step clock; it does not own the transport. Two entry points share
    // the same step layout:
    //
    //   render()  offline: lay steps over an absolute beat range into a
    //             Sequence (used by buildSequence / export).
    //   advance() real-time: advance the clock by a block of beats and return
    //             the onsets that fall inside it.
    //
    // The note/velocity probability rules (accent vs normal vs rest) and gate
    // and swing are applied identically in both.
    class ArpEngine
    {
    public:
        ArpEngine();

        void reset (unsigned seed = 0);

        void setSettings (const ArpSettings& s);
        const ArpSettings& settings() const noexcept { return arp; }

        // Offline / sequencing: replace the active note set outright.
        void setNotes (const std::vector<int>& midiNotes);

        // Live key handling, with sustain-latch.
        void noteOn (int midi, int velocity = 100);
        void noteOff (int midi);
        void allNotesOff();

        bool hasNotes() const noexcept { return ! activeNotes.empty(); }
        const std::vector<int>& notes() const noexcept { return activeNotes; }
        const ArpPattern& pattern() const noexcept { return currentPattern; }

        // Absolute-beat render. `startBeat`/`endBeat` are in the caller's beat
        // scale (1.0 == a downbeat); `beat` on each emitted NoteEvent is
        // `startBeat + step offset`, and `bar`/`track` are passed through.
        void render (double startBeat, double endBeat, int track, int bar,
                     std::vector<NoteEvent>& out);

        // Real-time clock. `beat` on each ArpEvent is relative to block start.
        void advance (double deltaBeats, std::vector<ArpEvent>& out);

    private:
        void rebuild() const;
        void ensurePattern() const;

        // -1 means the step is a rest given the accent/normal probabilities.
        int velocityForStep();

        ArpSettings arp;
        std::vector<int> heldKeys;      // physically down, in press order
        std::vector<int> latched;       // latched set, in press order
        std::vector<int> activeNotes;   // what the arp actually plays

        mutable ArpPattern currentPattern;
        mutable bool patternDirty = true;

        double clock = 0.0;             // real-time cursor, in beats
        long long nextStep = 0;         // step index at/after the cursor

        unsigned patternSeed = 0;
        std::mt19937 rng;
    };
}
