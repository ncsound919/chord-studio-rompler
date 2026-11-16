#include "StepSequencer.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace cs
{
    StepSequencer::StepSequencer() = default;

    bool StepSequencer::isValidStepsPerBeat (int n) noexcept
    {
        return n == 2 || n == 3 || n == 4 || n == 6 || n == 8 || n == 12;
    }

    bool StepMods::isNeutral() const noexcept
    {
        return std::abs (tuneSemis) < 0.5f && std::abs (cutoffOffset) < 0.005f && forcedLayer < 0
            && std::abs (attackScale - 1.0f) < 0.01f && std::abs (decayScale - 1.0f) < 0.01f;
    }

    void StepSequencer::setLength (int count)
    {
        const int bar = std::max (1, perBeat * beatsPerBarCount);
        const int maxSteps = std::max (bar, (kMaxSteps / bar) * bar);
        const int wholeBars = (std::max (1, count) + bar - 1) / bar;
        stepCount = std::clamp (wholeBars * bar, bar, maxSteps);
    }

    void StepSequencer::setBeatsPerBar (int beats)
    {
        const int b = std::clamp (beats, 1, 16);

        if (b == beatsPerBarCount)
            return;

        // Keep the number of bars, re-rounded to whole bars in the new meter.
        const int barCount = std::max (1, stepCount / std::max (1, perBeat * beatsPerBarCount));
        beatsPerBarCount = b;
        setLength (barCount * perBeat * beatsPerBarCount);
    }

    void StepSequencer::setRowMute (int pad, bool muted)
    {
        if (pad >= 0 && pad < kDrumPadCount)
            rowMuted[(size_t) pad] = muted;
    }

    bool StepSequencer::rowMute (int pad) const noexcept
    {
        return pad >= 0 && pad < kDrumPadCount && rowMuted[(size_t) pad];
    }

    void StepSequencer::setRowLength (int pad, int count)
    {
        if (pad >= 0 && pad < kDrumPadCount)
            rowLengths[(size_t) pad] = (count <= 0 || count >= kMaxSteps) ? 0 : count;
    }

    int StepSequencer::rowLength (int pad) const noexcept
    {
        return pad >= 0 && pad < kDrumPadCount ? rowLengths[(size_t) pad] : 0;
    }

    int StepSequencer::rowLengthTicks (int pad) const noexcept
    {
        const int n = rowLength (pad);
        return n > 0 ? n * stepTicks() : lengthTicks();
    }

    void StepSequencer::setStepsPerBeat (int n)
    {
        if (! isValidStepsPerBeat (n) || n == perBeat)
            return;

        const int oldTicks = stepTicks();
        const int barCount = std::max (1, stepCount / std::max (1, perBeat * beatsPerBarCount));
        auto old = std::make_unique<std::array<std::array<DrumStep, kMaxSteps>, kDrumPadCount>> (steps);

        perBeat = n;
        const int newTicks = stepTicks();
        setLength (barCount * perBeat * beatsPerBarCount);
        clearAll();

        const int half = newTicks / 2;

        for (int pad = 0; pad < kDrumPadCount; ++pad)
            for (int step = 0; step < kMaxSteps; ++step)
            {
                const auto& from = (*old)[(size_t) pad][(size_t) step];

                if (! from.on)
                    continue;

                const int tick = step * oldTicks + from.nudgeTicks;
                const int target = (int) std::lround ((double) tick / (double) newTicks);

                if (target < 0 || target >= stepCount)
                    continue;

                auto& to = steps[(size_t) pad][(size_t) target];

                if (to.on && to.velocity >= from.velocity)
                    continue;

                to = from;
                to.nudgeTicks = (std::int16_t) std::clamp (tick - target * newTicks, -half, half);
            }
    }

    bool StepSequencer::inRange (int pad, int step, int length)
    {
        return pad >= 0 && pad < kDrumPadCount && step >= 0 && step < length;
    }

    bool StepSequencer::stepOn (int pad, int step) const
    {
        if (! inRange (pad, step, stepCount))
            return false;

        return steps[(size_t) pad][(size_t) step].on;
    }

    float StepSequencer::stepVelocity (int pad, int step) const
    {
        if (! inRange (pad, step, stepCount))
            return 0.0f;

        const auto& s = steps[(size_t) pad][(size_t) step];

        // An off step reports zero velocity, not its stored hit velocity: the
        // UI derives step on/off from `velocity > 0`, so reporting the stored
        // value for an off step made every step look active. Rendering already
        // gates on stepOn() and only reads the velocity of active steps.
        return s.on ? s.velocity : 0.0f;
    }

    int StepSequencer::stepNudge (int pad, int step) const
    {
        if (! inRange (pad, step, stepCount))
            return 0;

        return steps[(size_t) pad][(size_t) step].nudgeTicks;
    }

    void StepSequencer::setStep (int pad, int step, bool on, float velocity)
    {
        if (! inRange (pad, step, stepCount))
            return;

        auto& s = steps[(size_t) pad][(size_t) step];
        s.on = on;
        s.velocity = std::clamp (velocity, 0.0f, 1.0f);
    }

    void StepSequencer::toggleStep (int pad, int step)
    {
        if (! inRange (pad, step, stepCount))
            return;

        auto& s = steps[(size_t) pad][(size_t) step];
        s.on = ! s.on;

        // A removed hit takes its 16 Levels locks and gate length with it, so
        // re-entering the step does not resurrect them.
        if (! s.on)
        {
            s.tuneSemis = 0;
            s.cutoffCents = 0;
            s.layer = -1;
            s.attackLog = 0;
            s.decayLog = 0;
            s.lengthTicks = 0;
            s.probability = 100;
            s.ratchet = 1;
        }
    }

    void StepSequencer::setStepNudge (int pad, int step, int ticks)
    {
        if (! inRange (pad, step, stepCount))
            return;

        const int half = stepTicks() / 2;
        steps[(size_t) pad][(size_t) step].nudgeTicks = (std::int16_t) std::clamp (ticks, -half, half);
    }

    void StepSequencer::setStepMods (int pad, int step, const StepMods& m)
    {
        if (! inRange (pad, step, stepCount))
            return;

        auto& s = steps[(size_t) pad][(size_t) step];
        auto toLog = [] (float scale)
        {
            return (std::int8_t) std::clamp ((int) std::lround (std::log2 (std::max (1.0e-3f, scale)) * 32.0f), -96, 96);
        };

        s.tuneSemis = (std::int8_t) std::clamp ((int) std::lround (m.tuneSemis), -24, 24);
        s.cutoffCents = (std::int8_t) std::clamp ((int) std::lround (m.cutoffOffset * 100.0f), -100, 100);
        s.layer = (std::int8_t) std::clamp (m.forcedLayer, -1, kDrumLayerCount - 1);
        s.attackLog = toLog (m.attackScale);
        s.decayLog = toLog (m.decayScale);
    }

    StepMods StepSequencer::stepMods (int pad, int step) const
    {
        StepMods m;

        if (! inRange (pad, step, stepCount))
            return m;

        const auto& s = steps[(size_t) pad][(size_t) step];
        m.tuneSemis = (float) s.tuneSemis;
        m.cutoffOffset = (float) s.cutoffCents / 100.0f;
        m.forcedLayer = s.layer;
        m.attackScale = std::exp2 ((float) s.attackLog / 32.0f);
        m.decayScale = std::exp2 ((float) s.decayLog / 32.0f);
        return m;
    }

    void StepSequencer::setStepLength (int pad, int step, int ticks)
    {
        if (! inRange (pad, step, stepCount))
            return;

        steps[(size_t) pad][(size_t) step].lengthTicks = (std::uint16_t) std::clamp (ticks, 0, 16 * kDrumPpq);
    }

    int StepSequencer::stepLength (int pad, int step) const
    {
        if (! inRange (pad, step, stepCount))
            return stepTicks();

        const int t = steps[(size_t) pad][(size_t) step].lengthTicks;
        return t > 0 ? t : stepTicks();
    }

    void StepSequencer::setStepProbability (int pad, int step, int percent)
    {
        if (inRange (pad, step, stepCount))
            steps[(size_t) pad][(size_t) step].probability = (std::uint8_t) std::clamp (percent, 0, 100);
    }

    int StepSequencer::stepProbability (int pad, int step) const
    {
        return inRange (pad, step, stepCount) ? steps[(size_t) pad][(size_t) step].probability : 100;
    }

    void StepSequencer::setStepRatchet (int pad, int step, int count)
    {
        if (inRange (pad, step, stepCount))
            steps[(size_t) pad][(size_t) step].ratchet = (std::uint8_t) std::clamp (count, 1, 8);
    }

    int StepSequencer::stepRatchet (int pad, int step) const
    {
        return inRange (pad, step, stepCount) ? steps[(size_t) pad][(size_t) step].ratchet : 1;
    }

    void StepSequencer::clearPad (int pad)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        for (auto& s : steps[(size_t) pad])
            s = DrumStep {};
    }

    void StepSequencer::clearAll()
    {
        for (auto& row : steps)
            for (auto& s : row)
                s = DrumStep {};
    }

    void StepSequencer::setSwing (double amount)
    {
        swingAmount = std::clamp (amount, 0.0, 0.5);
    }

    void StepSequencer::setSwingDivision (int division)
    {
        if (division == 8 || division == 16)
            swingDiv = division;
    }

    double StepSequencer::swingWarp (double tick) const noexcept
    {
        if (swingAmount <= 0.0)
            return tick;

        // G = one swing-grid unit; swing acts on pairs of units.
        const double g = (double) kDrumPpq * 4.0 / (double) swingDiv;
        const double pair = 2.0 * g;
        const double base = std::floor (tick / pair) * pair;
        const double pos = tick - base;
        const double offbeat = g * (1.0 + swingAmount);

        if (pos <= g)
            return base + pos * (offbeat / g);

        return base + offbeat + (pos - g) * ((pair - offbeat) / g);
    }

    double StepSequencer::eventTick (int pad, int step) const noexcept
    {
        const double grid = (double) step * (double) stepTicks();
        const double t = swingWarp (grid) + (double) stepNudge (pad, step);
        const double len = (double) lengthTicks();

        // A nudge may not push a hit across the pattern edge (MPC plays an
        // early bar-1 hit in the previous bar; with chained patterns that bar
        // belongs to another pattern, so clamp rather than wrap).
        return std::clamp (t, 0.0, std::nextafter (len, 0.0));
    }

    int StepSequencer::stepNearestTick (double tick) const noexcept
    {
        int best = 0;
        double bestDistance = 1.0e300;
        const double len = (double) lengthTicks();

        for (int s = 0; s < stepCount; ++s)
        {
            const double t = swingWarp ((double) s * (double) stepTicks());
            double d = std::fabs (t - tick);
            d = std::min (d, len - d);   // wrap: a hit just before bar 1 is step 0

            if (d < bestDistance)
            {
                bestDistance = d;
                best = s;
            }
        }

        return best;
    }

    double StepSequencer::stepDurationScale (int step) const
    {
        if (step < 0 || step >= stepCount)
            return 1.0;

        return (step % 2) == 1 ? 1.0 + swingAmount : 1.0 - swingAmount;
    }
}
