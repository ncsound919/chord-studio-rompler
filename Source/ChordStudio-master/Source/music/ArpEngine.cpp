#include "ArpEngine.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        // Swing delays every odd step by (ratio - 0.5) steps, so 50% is
        // straight and 66.7% is a 2:1 triplet feel.
        double swingOffset (long long stepIndex, double stepBeats, double swingPct)
        {
            if ((stepIndex % 2) == 0)
                return 0.0;

            const double ratio = std::max (0.5, std::min (0.75, swingPct / 100.0));
            return (ratio - 0.5) * stepBeats;
        }

        bool contains (const std::vector<int>& v, int value)
        {
            return std::find (v.begin(), v.end(), value) != v.end();
        }

        void removeValue (std::vector<int>& v, int value)
        {
            v.erase (std::remove (v.begin(), v.end(), value), v.end());
        }
    }

    ArpEngine::ArpEngine()
    {
        reset();
    }

    void ArpEngine::reset (unsigned seed)
    {
        patternSeed = seed;
        rng.seed (seed != 0 ? seed : 2166136261u);
        clock = 0.0;
        nextStep = 0;
        patternDirty = true;
    }

    void ArpEngine::setSettings (const ArpSettings& s)
    {
        arp = s;
        patternDirty = true;
    }

    void ArpEngine::setNotes (const std::vector<int>& midiNotes)
    {
        heldKeys = midiNotes;
        activeNotes = midiNotes;
        patternDirty = true;
    }

    void ArpEngine::noteOn (int midi, int /*velocity*/)
    {
        const int heldBefore = (int) heldKeys.size();

        if (! contains (heldKeys, midi))
            heldKeys.push_back (midi);

        if (arp.latch)
        {
            // Reset starts a new latched chord when no key was down; Add keeps
            // stacking regardless.
            if (arp.latchMode == LatchMode::Reset && heldBefore == 0)
                latched.clear();

            if (! contains (latched, midi))
                latched.push_back (midi);

            activeNotes = latched;
        }
        else
        {
            activeNotes = heldKeys;
        }

        patternDirty = true;
    }

    void ArpEngine::noteOff (int midi)
    {
        removeValue (heldKeys, midi);

        if (arp.latch)
            activeNotes = latched;
        else
            activeNotes = heldKeys;

        patternDirty = true;
    }

    void ArpEngine::allNotesOff()
    {
        heldKeys.clear();
        latched.clear();
        activeNotes.clear();
        patternDirty = true;
    }

    void ArpEngine::rebuild() const
    {
        currentPattern = buildArpPattern (activeNotes, arp, patternSeed);
        patternDirty = false;
    }

    void ArpEngine::ensurePattern() const
    {
        if (patternDirty)
            rebuild();
    }

    int ArpEngine::velocityForStep()
    {
        const double accent = std::max (0.0, std::min (100.0, arp.accentPct));
        const double normal = std::max (0.0, std::min (100.0, arp.normalPct));

        const int base = std::max (1, std::min (127, arp.velocity));

        // Fast path: a plain all-normal pattern never consumes randomness, so
        // deterministic seeds stay exact.
        if (accent <= 0.0 && normal >= 100.0)
            return base;

        std::uniform_real_distribution<double> dist (0.0, 100.0);
        const double roll = dist (rng);

        if (roll < accent)
            return std::max (1, std::min (127, base + arp.accentBoost));

        if (roll < accent + normal)
            return base;

        return -1;   // rest
    }

    void ArpEngine::render (double startBeat, double endBeat, int track, int bar,
                            std::vector<NoteEvent>& out)
    {
        if (arp.action != ArpAction::Arp)
            return;   // Rhythm/Pattern arrive with the MIDI-clip bank.

        if (endBeat <= startBeat || activeNotes.empty())
            return;

        ensurePattern();

        const int len = currentPattern.length();

        if (len <= 0)
            return;

        const double stepBeats = arpDivisionBeats (arp.division);

        if (stepBeats <= 0.0)
            return;

        const double gate = std::max (0.01, (double) arp.gatePct / 100.0);

        for (long long i = 0; ; ++i)
        {
            const double onset = (double) i * stepBeats
                                 + swingOffset (i, stepBeats, arp.swingPct);
            const double at = startBeat + onset;

            if (at >= endBeat)
                break;

            const ArpStep& step = currentPattern.at ((int) (i % len));

            if (step.notes.empty())
                continue;

            const int vel = velocityForStep();

            if (vel < 0)
                continue;

            const double dur = std::max (0.01, stepBeats * gate);

            for (int midi : step.notes)
            {
                NoteEvent ev;
                ev.track = track;
                ev.bar = bar;
                ev.beat = at;
                ev.midi = std::max (0, std::min (127, midi));
                ev.velocity = vel;
                ev.durationBeats = dur;
                out.push_back (ev);
            }
        }
    }

    void ArpEngine::advance (double deltaBeats, std::vector<ArpEvent>& out)
    {
        const double end = clock + std::max (0.0, deltaBeats);

        if (arp.action == ArpAction::Arp && ! activeNotes.empty())
        {
            ensurePattern();

            const int len = currentPattern.length();
            const double stepBeats = arpDivisionBeats (arp.division);

            if (len > 0 && stepBeats > 0.0)
            {
                const double gate = std::max (0.01, (double) arp.gatePct / 100.0);

                for (;; ++nextStep)
                {
                    const double onset = (double) nextStep * stepBeats
                                         + swingOffset (nextStep, stepBeats, arp.swingPct);

                    if (onset >= end)
                        break;

                    const ArpStep& step = currentPattern.at ((int) (nextStep % len));

                    if (step.notes.empty())
                        continue;

                    const int vel = velocityForStep();

                    if (vel < 0)
                        continue;

                    const double dur = std::max (0.01, stepBeats * gate);
                    const double rel = std::max (0.0, onset - clock);

                    for (int midi : step.notes)
                    {
                        ArpEvent ev;
                        ev.beat = rel;
                        ev.midi = std::max (0, std::min (127, midi));
                        ev.velocity = vel;
                        ev.durationBeats = dur;
                        out.push_back (ev);
                    }
                }
            }
        }

        clock = end;
    }
}
