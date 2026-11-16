#pragma once

#include "DrumTypes.h"
#include <array>
#include <cstdint>

namespace cs
{
    // 128 steps covers four bars of 1/32 or 1/16T and eight bars of 1/16.
    constexpr int kDrumMaxSteps = 128;
    constexpr int kDrumStepsPerBar = 16;   // default grid: 1/16
    // Sequencer tick resolution, as on MPC (960 PPQ). Swing, nudge and the
    // step grid are all expressed in these ticks so every timing decision is
    // exact integer arithmetic until the final tick -> sample conversion.
    constexpr int kDrumPpq = 960;

    struct DrumStep
    {
        float velocity = 0.85f;
        // MPC "Shift Timing": per-step offset in ticks (960 PPQ), early < 0 < late.
        std::int16_t nudgeTicks = 0;
        bool on = false;
        // Per-step 16 Levels locks, recorded from a 16 Levels performance and
        // replayed by the sequencer. Packed to keep a pattern set (and every
        // undo state / audio snapshot that copies it) small.
        std::int8_t tuneSemis = 0;      // -24..24
        std::int8_t cutoffCents = 0;    // filter cutoff offset x 100 (-100..100)
        std::int8_t layer = -1;         // forced velocity layer 0..3, -1 = by velocity
        std::int8_t attackLog = 0;      // attack scale = 2^(attackLog / 32)
        std::int8_t decayLog = 0;       // decay scale  = 2^(decayLog / 32)
        // Gate length in ticks for Gate-mode pads (when the note-off fires);
        // 0 = one step. One-shot pads ignore it.
        std::uint16_t lengthTicks = 0;
        // Chance (percent) this step sounds on a given pass of the pattern.
        std::uint8_t probability = 100;
        // Ratchet: the step is repeated this many times, evenly across its
        // own length (1 = a single hit).
        std::uint8_t ratchet = 1;
    };

    // A step's 16 Levels locks in engineering units.
    struct StepMods
    {
        float tuneSemis = 0.0f;
        float cutoffOffset = 0.0f;
        int forcedLayer = -1;
        float attackScale = 1.0f;
        float decayScale = 1.0f;

        bool isNeutral() const noexcept;
    };

    // MPC-style step pattern: one row per pad.
    //
    // The grid is the MPC Time Correct value: steps per quarter note, one of
    // 2 (1/8), 3 (1/8T), 4 (1/16), 6 (1/16T), 8 (1/32) or 12 (1/32T).
    // Swing is MPC swing: 50% (straight) .. 75%, applied to an 1/8 or 1/16
    // swing grid independent of the step grid, as a time warp -- the off-beat
    // of every swing pair is delayed and everything between moves with it, so
    // triplet and 1/32 grids swing correctly too.
    //
    // Pure C++ so the timing/editing logic is unit-testable.
    class StepSequencer
    {
    public:
        static constexpr int kMaxSteps = kDrumMaxSteps;

        StepSequencer();

        // Length in steps, rounded up to whole bars at this grid and clamped
        // to [one bar, the most whole bars that fit in kMaxSteps]. Partial
        // bars (16 steps at 1/8T = 5.33 beats) drifted against the bar and
        // against note repeat every loop.
        void setLength (int steps);
        int length() const noexcept { return stepCount; }

        // Steps per quarter note. Invalid values are ignored. Hits keep their
        // time: each is moved to the nearest step of the new grid with the
        // remainder kept as nudge, and the pattern keeps its number of bars.
        // (Re-reading step indices on the new grid used to turn a one-bar
        // 1/16 pattern into 5.33 beats of 1/8T.) Two hits landing on one step
        // keep the louder.
        void setStepsPerBeat (int stepsPerBeat);
        int bars() const noexcept { return stepCount / (perBeat * beatsPerBarCount); }
        int stepsPerBeat() const noexcept { return perBeat; }
        static bool isValidStepsPerBeat (int stepsPerBeat) noexcept;

        // Time signature numerator. The bar is `perBeat * beatsPerBar` steps
        // (denominator is always the quarter-note beat: 4/4, 3/4, 5/4, 7/4...).
        // Changing it keeps the pattern the same number of bars, re-rounded to
        // whole bars at the new meter.
        void setBeatsPerBar (int beats);
        int beatsPerBar() const noexcept { return beatsPerBarCount; }

        // Per-row (per-pad) mute: a muted row still holds its steps but the
        // sequencer never fires them.
        void setRowMute (int pad, bool muted);
        bool rowMute (int pad) const noexcept;

        // Per-row length in steps (0 = the pattern length). A row shorter than
        // the pattern loops inside it (polyrhythm): step s fires every
        // rowLength*stepTicks ticks, independent of the pattern wrap.
        void setRowLength (int pad, int steps);
        int rowLength (int pad) const noexcept;
        int rowLengthTicks (int pad) const noexcept;

        bool stepOn (int pad, int step) const;
        float stepVelocity (int pad, int step) const;
        int stepNudge (int pad, int step) const;

        void setStep (int pad, int step, bool on, float velocity = 0.85f);
        void toggleStep (int pad, int step);
        // Clamped to +-half a step so a nudged hit can never cross its neighbour.
        void setStepNudge (int pad, int step, int ticks);
        // 16 Levels locks for one step (neutral mods clear them).
        void setStepMods (int pad, int step, const StepMods& mods);
        StepMods stepMods (int pad, int step) const;
        // Gate length in ticks (Gate pads): 0 = one step; clamped to 16 beats.
        void setStepLength (int pad, int step, int ticks);
        // Effective gate length in ticks (the default resolved to one step).
        int stepLength (int pad, int step) const;
        // Per-step probability, percent 0..100 (100 = always).
        void setStepProbability (int pad, int step, int percent);
        int stepProbability (int pad, int step) const;
        // Ratchet count 1..8 (1 = off).
        void setStepRatchet (int pad, int step, int count);
        int stepRatchet (int pad, int step) const;
        void clearPad (int pad);
        void clearAll();

        // Swing amount 0..0.5, i.e. MPC 50%..75% (MPC% = 50 + 50 * amount).
        void setSwing (double amount);
        double swing() const noexcept { return swingAmount; }
        double swingPercent() const noexcept { return 50.0 + 50.0 * swingAmount; }
        void setSwingPercent (double percent) { setSwing ((percent - 50.0) / 50.0); }

        // Swing grid: 8 (1/8) or 16 (1/16, the default).
        void setSwingDivision (int division);
        int swingDivision() const noexcept { return swingDiv; }

        // --- timing (ticks at kDrumPpq) ---
        int stepTicks() const noexcept { return kDrumPpq / perBeat; }
        int lengthTicks() const noexcept { return stepCount * stepTicks(); }
        // Where a tick on the straight grid lands after swing.
        double swingWarp (double tick) const noexcept;
        // Tick at which (pad, step) fires: swung grid position plus nudge,
        // kept inside [0, lengthTicks).
        double eventTick (int pad, int step) const noexcept;
        // Nearest step to a (swung) tick position -- used by live recording.
        int stepNearestTick (double tick) const noexcept;

        // Legacy duration scale of `step` on the 16th grid (1 -/+ swing).
        double stepDurationScale (int step) const;

    private:
        static bool inRange (int pad, int step, int length);

        std::array<std::array<DrumStep, kMaxSteps>, kDrumPadCount> steps;
        std::array<bool, kDrumPadCount> rowMuted {};
        std::array<int, kDrumPadCount> rowLengths {};
        int stepCount = kDrumStepsPerBar;
        int perBeat = 4;
        int beatsPerBarCount = 4;
        int swingDiv = 16;
        double swingAmount = 0.0;
    };
}
