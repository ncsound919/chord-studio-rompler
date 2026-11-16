#include "Melody.h"
#include "ArpEngine.h"
#include "chords/Scale.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace cs
{
    namespace
    {
        int positiveMod (int v, int m) { return ((v % m) + m) % 12; }

        int baseEnergyForRole (SectionRole role)
        {
            switch (role)
            {
                case SectionRole::Intro:     return 25;
                case SectionRole::Verse:     return 40;
                case SectionRole::PreChorus: return 60;
                case SectionRole::Chorus:    return 85;
                case SectionRole::Bridge:    return 65;
                case SectionRole::Breakdown: return 35;
                case SectionRole::VampOut:   return 20;
                case SectionRole::Interlude: return 50;
            }
            return 50;
        }

        double pickWeighted (const std::vector<double>& weights, std::mt19937& rng)
        {
            double total = 0.0;

            for (double w : weights)
                total += std::max (0.0, w);

            if (total <= 0.0)
                return 0.0;

            std::uniform_real_distribution<double> dist (0.0, total);
            double r = dist (rng);

            for (size_t i = 0; i < weights.size(); ++i)
            {
                r -= std::max (0.0, weights[(size_t) i]);

                if (r <= 0.0)
                    return (double) i;
            }

            return (double) weights.size() - 1.0;
        }

        int closestNote (int target, const std::vector<int>& candidates)
        {
            if (candidates.empty())
                return target;

            int best = candidates.front();
            int bestDist = std::abs (candidates.front() - target);

            for (int c : candidates)
            {
                const int d = std::abs (c - target);

                if (d < bestDist)
                {
                    bestDist = d;
                    best = c;
                }
            }

            return best;
        }

        unsigned hashSeed (const std::string& text, unsigned base)
        {
            unsigned h = base != 0 ? base : 2166136261u;

            for (char c : text)
                h = (h ^ (unsigned char) c) * 16777619u;

            return h;
        }

        double swingShift (double beat, double swing)
        {
            if (swing <= 0.0)
                return beat;

            const double frac = beat - std::floor (beat);

            if (std::abs (frac - 0.5) < 0.01)
                return beat + (swing / 100.0 - 0.5) * 0.5;

            return beat;
        }

        // RoleSettings stores subdivisions per beat (1, 2, 4); 3 is the triplet.
        ArpDivision arpDivisionForRate (int rate)
        {
            switch (std::max (1, rate))
            {
                case 1:  return ArpDivision::Quarter;
                case 3:  return ArpDivision::EighthTriplet;
                case 4:  return ArpDivision::Sixteenth;
                default: return ArpDivision::Eighth;
            }
        }

        // Shared arp settings for the generated (mode-based) parts. The global
        // swing pass at the end of buildSequence handles feel, so the arp grid
        // stays straight here.
        ArpSettings arpForRole (ArpType type, const RoleSettings& role, int velocity)
        {
            ArpSettings arp;
            arp.action = ArpAction::Arp;
            arp.type = type;
            arp.division = arpDivisionForRate (role.rate);
            arp.gatePct = std::max (1.0, std::min (400.0, (double) role.gatePct));
            arp.velocity = velocity;
            arp.swingPct = 50.0;
            return arp;
        }
    }

    MacroPlan planSongArc (const std::vector<GeneratedSection>& sections)
    {
        MacroPlan plan;

        if (sections.empty())
            return plan;

        std::vector<int> energy;

        for (const auto& s : sections)
            energy.push_back (baseEnergyForRole (s.def.role));

        if (sections.front().def.role == SectionRole::Intro)
            energy.front() = 20;

        if (! energy.empty())
        {
            const auto lastRole = sections.back().def.role;

            if (lastRole == SectionRole::VampOut || lastRole == SectionRole::Intro)
                energy.back() = 15;

            if (energy.size() >= 2)
                energy[energy.size() - 2] = std::min (energy[energy.size() - 2], 50);
        }

        for (size_t i = 1; i + 1 < energy.size(); ++i)
        {
            const auto role = sections[i].def.role;
            const auto prev = sections[i - 1].def.role;
            const auto next = sections[i + 1].def.role;

            if ((role == SectionRole::Bridge || role == SectionRole::Breakdown)
                && prev == SectionRole::Chorus && next == SectionRole::Chorus)
                energy[i] = std::min (energy[i], 55);
        }

        std::vector<int> smoothed = energy;

        for (size_t i = 1; i + 1 < energy.size(); ++i)
            smoothed[i] = (energy[i - 1] + energy[i] * 2 + energy[i + 1]) / 4;

        int choruses = 0, solos = 0;

        for (const auto& s : sections)
        {
            if (s.def.role == SectionRole::Chorus) ++choruses;
            if (s.def.role == SectionRole::Interlude) ++solos;
        }

        if (choruses >= 3)                 plan.arcType = "plateau";
        else if (choruses + solos <= 1)    plan.arcType = "crescent";
        else                               plan.arcType = "wave";

        plan.description = "Dynamic arc: " + plan.arcType + ".";

        for (size_t i = 0; i < sections.size(); ++i)
        {
            const int e = i < smoothed.size() ? smoothed[i] : 50;
            const int complexity = sections[i].def.complexity > 0 ? sections[i].def.complexity
                                                                  : (e < 35 ? 1 : (e < 70 ? 2 : 3));

            SectionPlan sp;
            sp.sectionId = sections[i].def.id;
            sp.energy = e;
            sp.complexity = complexity;
            sp.role = roleName (sections[i].def.role);
            plan.sections.push_back (sp);
        }

        return plan;
    }

    std::vector<NoteEvent> generateMelodyForSection (const GeneratedSection& section,
                                                     int keyPc,
                                                     const std::string& scaleId,
                                                     unsigned seed,
                                                     int energy,
                                                     int complexity)
    {
        std::vector<NoteEvent> notes;
        energy = std::max (0, std::min (100, energy));

        std::mt19937 rng (hashSeed (section.def.id + scaleId + std::to_string (energy), seed));

        const auto scale = scaleIntervalsOrMajor (scaleId);
        const int minMidi = energy < 30 ? 62 : 60;
        const int maxMidi = energy > 80 ? 84 : 81;

        std::vector<int> scaleMidis;

        for (int m = minMidi; m <= maxMidi; ++m)
        {
            const int pc = positiveMod (m - keyPc, 12);

            if (std::find (scale.begin(), scale.end(), pc) != scale.end())
                scaleMidis.push_back (m);
        }

        if (scaleMidis.empty())
            for (int m = minMidi; m <= maxMidi; ++m)
                scaleMidis.push_back (m);

        int lastMidi = scaleMidis[scaleMidis.size() / 2];
        int breathRest = 0;
        bool hadLeap = false;
        int leapDirection = 0;

        const double motifWeights[5] = {
            0.4 - energy * 0.003,
            0.3,
            0.2 + energy * 0.004,
            energy > 70 ? 0.25 : 0.05,
            energy < 40 ? 0.35 : 0.1
        };

        const int motifBeats[5][6] = {
            { 0, 3, -1, -1, -1, -1 },
            { 0, 1, 2, 3, -1, -1 },
            { 0, 1, 2, -1, -1, -1 },
            { 0, 0, 1, 2, 2, 3 },
            { 0, -1, -1, -1, -1, -1 }
        };

        const double motifDurs[5][6] = {
            { 2.0, 2.0, 0, 0, 0, 0 },
            { 1.0, 1.0, 1.0, 1.0, 0, 0 },
            { 1.5, 1.0, 1.5, 0, 0, 0 },
            { 0.5, 0.5, 1.0, 0.5, 0.5, 1.0 },
            { 4.0, 0, 0, 0, 0, 0 }
        };

        const int motifCounts[5] = { 2, 4, 3, 6, 1 };

        for (const auto& gc : section.chords)
        {
            if (breathRest > 0)
            {
                --breathRest;
                continue;
            }

            const int phraseBar = ((gc.bar - 1) % 4) + 1;

            std::vector<int> chordTonePcs;

            for (int pc : gc.chord.pitchClasses())
                chordTonePcs.push_back (pc);

            for (int n : gc.voicing.notes)
                chordTonePcs.push_back (positiveMod (n, 12));

            std::vector<int> chordToneMidis;

            for (int m : scaleMidis)
                if (std::find (chordTonePcs.begin(), chordTonePcs.end(), positiveMod (m, 12)) != chordTonePcs.end())
                    chordToneMidis.push_back (m);

            const std::vector<int>& allMidis = scaleMidis;

            int motif = (int) pickWeighted ({ motifWeights[0], motifWeights[1], motifWeights[2],
                                              motifWeights[3], motifWeights[4] }, rng);

            int count = motifCounts[motif];
            bool longNote = false;

            if (phraseBar == 4)
            {
                if (energy > 70 && complexity >= 2)
                {
                    motif = 2;
                    count = 2;
                }
                else
                {
                    motif = 1;
                    count = 1;
                    breathRest = 2;
                }
            }

            if (motif == 4)
            {
                count = 1;
                longNote = true;
            }

            std::uniform_real_distribution<double> unit (0.0, 1.0);

            for (int k = 0; k < count; ++k)
            {
                const int offsetBeat = motifBeats[motif][k];

                if (offsetBeat < 0)
                    continue;

                const bool isStrong = (offsetBeat == 0 || offsetBeat == 2);
                int target = lastMidi;

                if (hadLeap && leapDirection != 0)
                {
                    const int step = leapDirection > 0 ? -1 : 1;
                    const int ideal = lastMidi + step * (unit (rng) < 0.6 ? 1 : 2);
                    target = closestNote (ideal, allMidis);
                    hadLeap = false;
                }
                else if (isStrong && ! chordToneMidis.empty() && unit (rng) < 0.75)
                {
                    std::vector<int> candidates;

                    for (int m : chordToneMidis)
                        if (m != lastMidi)
                            candidates.push_back (m);

                    target = candidates.empty() ? chordToneMidis.front()
                                                : closestNote (lastMidi, candidates);
                }
                else
                {
                    const double intervalWeights[] = { 0.28, 0.28, 0.28, 0.28, 0.06, 0.06, 0.02, 0.02, 0.01, 0.01, 0.005, 0.005 };
                    const int intervalSemis[]     = { -2, -1, 1, 2, -3, 3, -4, 4, -5, 5, -7, 7 };
                    const int iv = (int) pickWeighted (std::vector<double> (intervalWeights,
                                                                            intervalWeights + 12), rng);
                    target = closestNote (lastMidi + intervalSemis[iv], allMidis);
                }

                if (energy > 80 && unit (rng) < 0.15)
                {
                    const int shifted = target + (unit (rng) < 0.5 ? 12 : -12);

                    if (shifted >= minMidi && shifted <= maxMidi)
                        target = shifted;
                }

                const int diff = target - lastMidi;

                if (std::abs (diff) >= 5)
                {
                    hadLeap = true;
                    leapDirection = diff > 0 ? 1 : -1;
                }

                int velocity = (int) std::round (80.0 + energy * 0.5 + (isStrong ? 15.0 : 0.0));
                velocity = std::min (127, velocity);

                NoteEvent ev;
                ev.track = (int) TrackRole::Lead;
                ev.bar = gc.bar;
                ev.beat = gc.beat + offsetBeat;
                ev.midi = target;
                ev.velocity = velocity;
                ev.durationBeats = longNote ? 4.0 : motifDurs[motif][k];
                notes.push_back (ev);

                lastMidi = target;
            }
        }

        return notes;
    }

    Sequence buildSequence (const GeneratedComposition& composition,
                            int keyPc,
                            unsigned seed,
                            const ArrangementSettings& arrangement,
                            double swingAmount,
                            bool humanize)
    {
        Sequence seq;
        seq.tempo = composition.settings.tempo;
        seq.beatsPerBar = 4;
        seq.trackNames.clear();

        for (int r = 0; r < kRoleCount; ++r)
            seq.trackNames.push_back (roleName ((TrackRole) r));

        const MacroPlan plan = planSongArc (composition.sections);
        const double beatsPerMs = (double) seq.tempo / 60000.0;

        // One arp engine for the whole sequence, so accented-step randomness is
        // stable per seed rather than re-rolled per chord.
        ArpEngine arpEngine;
        arpEngine.reset (seed);

        std::array<Voicing, kRoleCount> prevVoicing;
        std::array<bool, kRoleCount> hasPrev {};
        hasPrev.fill (false);

        int sectionStartBar = 1;

        for (size_t si = 0; si < composition.sections.size(); ++si)
        {
            const auto& section = composition.sections[si];
            int energy = 50;
            int complexity = section.def.complexity > 0 ? section.def.complexity : 2;

            for (const auto& sp : plan.sections)
                if (sp.sectionId == section.def.id)
                {
                    energy = sp.energy;
                    complexity = sp.complexity;
                }

            const auto melody = generateMelodyForSection (section, keyPc, composition.settings.scale,
                                                          seed, energy, complexity);

            for (size_t i = 0; i < section.chords.size(); ++i)
            {
                const auto& gc = section.chords[i];
                const int globalBar = sectionStartBar + gc.bar - 1;

                double dur = 1.0;

                if (i + 1 < section.chords.size())
                    dur = std::max (0.25, (double) (section.chords[i + 1].beat - gc.beat)
                                              + (double) (section.chords[i + 1].bar - gc.bar)
                                                    * (double) seq.beatsPerBar);

                // The lowest note each role has spoken on this chord, so a role
                // can be moved to a free register instead of piling into one.
                // Reset per chord: a role may return to the same register on the
                // next chord.
                std::vector<int> usedLow;

                for (int r = 0; r < kRoleCount; ++r)
                {
                    const auto& role = arrangement.roles[r];

                    if (! role.enabled)
                        continue;

                    const double gate = std::max (0.05, (double) role.gatePct / 100.0);
                    auto note = [&] (int midi, double beat, double len, int vel)
                    {
                        NoteEvent e;
                        e.track = r;
                        e.bar = globalBar;
                        e.beat = beat;
                        e.midi = std::max (0, std::min (127, midi));
                        e.velocity = std::max (1, std::min (127, vel));
                        e.durationBeats = std::max (0.05, len);
                        seq.events.push_back (e);
                    };

                    auto lowOf = [] (const std::vector<int>& n)
                    {
                        int m = 127;
                        for (int x : n) m = std::min (m, x);
                        return m;
                    };

                    auto highOf = [] (const std::vector<int>& n)
                    {
                        int m = 0;
                        for (int x : n) m = std::max (m, x);
                        return m;
                    };

                    auto roleVoicing = [&] (VoicingStyle style, int variant = 0)
                    {
                        const auto cands = generateVoicingCandidates (gc.chord, 4);
                        std::vector<Voicing> pref;

                        for (const auto& v : cands)
                            if (v.style == style)
                                pref.push_back (v);

                        if (pref.empty())
                            pref = cands;

                        // Every role starts from a different candidate of the
                        // same style. Without this, two roles that asked for the
                        // same voicing -- Piano and Guitar both Drop2 -- lock
                        // onto the identical notes in the same register on the
                        // first chord and stay locked for the whole song, because
                        // each voice-leads only against its own previous voicing.
                        // That is the arrangement-level "every channel sounds the
                        // same" defect. After the first chord each role still
                        // voice-leads from its own previous voicing, as before.
                        Voicing v = hasPrev[(size_t) r] ? pickBestVoicing (pref, &prevVoicing[(size_t) r])
                                                        : pref[(size_t) (variant % (int) pref.size())];

                        // No two roles may sit in the same register on one
                        // chord. Move this role to the nearest free register --
                        // up first, so it never digs under the bass -- and
                        // voice-lead from where it actually landed.
                        // 31 (G1) is the lowest a comping part may sit and 96 (C7) the
                        // highest -- for BOTH the bottom and the top of the
                        // voicing. The ceiling leaves two octaves of headroom
                        // because some roles transpose the voicing up again
                        // (Strings and Lead add 12), so a note never lands
                        // above a sane MIDI value.
                        const int base = lowOf (v.notes);
                        int landed = base;

                        for (int oct : { 0, 12, -12, 24, -24, 36, -36, 48 })
                        {
                            const int candLow = lowOf (v.notes) + oct;
                            const int candHigh = highOf (v.notes) + oct;

                            if (candLow < 31 || candHigh > 96)
                                continue;

                            if (std::find (usedLow.begin(), usedLow.end(), candLow) != usedLow.end())
                                continue;

                            landed = candLow;

                            if (oct != 0)
                                for (auto& n : v.notes) n += oct;

                            break;
                        }

                        usedLow.push_back (landed);

                        prevVoicing[(size_t) r] = v;
                        hasPrev[(size_t) r] = true;
                        return v.notes;
                    };

                    auto shifted = [&role] (const std::vector<int>& notes)
                    {
                        std::vector<int> o;

                        for (int n : notes)
                            o.push_back (n + role.octave * 12);

                        return o;
                    };

                    switch ((TrackRole) r)
                    {
                        case TrackRole::Bass:
                        {
                            // The bass owns the bottom of the arrangement, so its
                            // note marks that register taken for the chord: the
                            // comping roles must never dig down into it.
                            const int root0 = gc.bass.midi + role.octave * 12;
                            usedLow.push_back (root0);

                            // gc.bass.midi is the chord's own bass (root or
                            // slash bass). The arpeggio takes the chord's real
                            // third and fifth: `root + 4` used to put a major
                            // third under every minor chord.
                            const int root = gc.bass.midi + role.octave * 12;
                            int third = 4, fifth = 7;

                            for (int iv : gc.chord.intervals())
                            {
                                const int pc = ((iv % 12) + 12) % 12;
                                if (pc == 3 || pc == 4) { third = pc; break; }
                            }

                            for (int iv : gc.chord.intervals())
                            {
                                const int pc = ((iv % 12) + 12) % 12;
                                if (pc == 6 || pc == 7 || pc == 8) { fifth = pc; break; }
                            }

                            // Slash chords arpeggiate from the chord root.
                            const int arpRoot = gc.chord.slashBassPc >= 0
                                                    ? root + ((((gc.chord.rootPc - gc.chord.slashBassPc) % 12) + 12) % 12)
                                                    : root;

                            if (role.mode == 0)
                            {
                                // Sustained root; the motion note (if any) is a
                                // pickup in the last eighth before the change.
                                const bool pickup = gc.bass.pickup >= 0 && dur >= 1.0;
                                const double pickupLen = pickup ? std::min (0.5, dur * 0.25) : 0.0;
                                note (root, gc.beat, (dur - pickupLen) * gate, 100);

                                if (pickup)
                                    note (gc.bass.pickup + role.octave * 12, gc.beat + dur - pickupLen,
                                          pickupLen * gate, 88);
                            }
                            else if (role.mode == 1) { note (root, gc.beat, dur * 0.5 * gate, 100);
                                                       note (arpRoot + fifth, gc.beat + dur * 0.5, dur * 0.5 * gate, 92); }
                            else if (role.mode == 2) { note (root, gc.beat, dur * 0.5 * gate, 100);
                                                       note (root + 12, gc.beat + dur * 0.5, dur * 0.5 * gate, 96); }
                            else                     { note (root, gc.beat, dur * 0.25 * gate, 100);
                                                       note (arpRoot + third, gc.beat + dur * 0.25, dur * 0.25 * gate, 86);
                                                       note (arpRoot + fifth, gc.beat + dur * 0.5, dur * 0.25 * gate, 92);
                                                       note (arpRoot + 12, gc.beat + dur * 0.75, dur * 0.25 * gate, 96); }
                            break;
                        }

                        case TrackRole::Piano:
                        {
                            const auto notes = shifted (roleVoicing ((VoicingStyle) std::min (4, std::max (0, role.mode)), 0));

                            for (int n : notes)
                                note (n, gc.beat, dur * 0.92, 84);

                            break;
                        }

                        case TrackRole::Guitar:
                        {
                            const VoicingStyle st = role.mode == 0 ? VoicingStyle::Close
                                                   : role.mode == 1 ? VoicingStyle::Drop2
                                                                    : VoicingStyle::Spread;
                            const auto notes = shifted (roleVoicing (st, 1));
                            const double strum = (double) role.strumMs * beatsPerMs;

                            for (size_t k = 0; k < notes.size(); ++k)
                                note (notes[k], gc.beat + strum * (double) k, dur * gate, 78 - (int) k);

                            break;
                        }

                        case TrackRole::Synth:
                        {
                            const auto notes = shifted (roleVoicing (VoicingStyle::Close, 2));

                            if (role.mode == 0)
                            {
                                for (int n : notes)
                                    note (n, gc.beat, dur * 0.5, 80);
                            }
                            else if (role.mode == 1 || role.mode == 2)
                            {
                                arpEngine.setSettings (arpForRole (role.mode == 1 ? ArpType::Up
                                                                                 : ArpType::Down,
                                                                  role, 76));
                                arpEngine.setNotes (notes);
                                arpEngine.render (gc.beat, gc.beat + dur, r, globalBar, seq.events);
                            }
                            else
                            {
                                const int steps = std::max (1, (int) std::round (dur * (double) std::max (1, role.rate)));
                                const double sd = dur / (double) steps;

                                for (int s = 0; s < steps && ! notes.empty(); ++s)
                                    note (notes[(size_t) (s % (int) notes.size())],
                                          gc.beat + (double) s * sd, sd * 0.8, 76);
                            }
                            break;
                        }

                        case TrackRole::Pads:
                        {
                            const auto notes = shifted (roleVoicing (VoicingStyle::Spread, 3));
                            const int take = std::min (3, (int) notes.size());

                            for (int k = (int) notes.size() - take; k < (int) notes.size(); ++k)
                                note (notes[(size_t) k], gc.beat, dur * gate, 66);

                            break;
                        }

                        case TrackRole::Strings:
                        {
                            const auto notes = shifted (roleVoicing (VoicingStyle::Close, 4));
                            const int take = std::min (2, (int) notes.size());

                            for (int k = (int) notes.size() - take; k < (int) notes.size(); ++k)
                                note (notes[(size_t) k] + 12, gc.beat, dur * gate, 62);

                            break;
                        }

                        case TrackRole::Lead:
                        {
                            if (role.mode == 2)   // Arp replaces the motif
                            {
                                auto notes = shifted (roleVoicing (VoicingStyle::Close, 6));

                                for (auto& n : notes)
                                    n += 12;

                                arpEngine.setSettings (arpForRole (ArpType::Up, role, 88));
                                arpEngine.setNotes (notes);
                                arpEngine.render (gc.beat, gc.beat + dur, r, globalBar, seq.events);
                            }
                            break;
                        }

                        case TrackRole::Rhythm:
                        {
                            const auto notes = shifted (roleVoicing (VoicingStyle::Close, 5));
                            const double strum = (double) role.strumMs * beatsPerMs;
                            std::vector<double> hits;

                            if (role.mode == 0)       hits = { (double) gc.beat };
                            else if (role.mode == 1)  hits = { (double) gc.beat, (double) gc.beat + dur * 0.5 };
                            else                      hits = { (double) gc.beat + dur * 0.5, (double) gc.beat + dur * 0.75 };

                            for (double hb : hits)
                                for (size_t k = 0; k < notes.size(); ++k)
                                    note (notes[k], hb + strum * (double) k, dur * gate, 74 - (int) k);

                            break;
                        }
                    }
                }
            }

            // Lead: motif / chord-tone melody (arp handled above).
            if (arrangement.roles[(int) TrackRole::Lead].enabled
                && arrangement.roles[(int) TrackRole::Lead].mode != 2)
            {
                const int oct = arrangement.roles[(int) TrackRole::Lead].octave * 12;

                for (auto ev : melody)
                {
                    ev.track = (int) TrackRole::Lead;
                    ev.bar += sectionStartBar - 1;
                    ev.midi = std::max (0, std::min (127, ev.midi + oct));
                    seq.events.push_back (ev);
                }
            }

            sectionStartBar += section.def.lengthBars;
        }

        seq.totalBars = sectionStartBar - 1;

        std::mt19937 rng (hashSeed ("humanize", seed));

        for (auto& ev : seq.events)
        {
            if (swingAmount > 0.0)
                ev.beat = swingShift (ev.beat, swingAmount);

            if (humanize)
            {
                std::uniform_real_distribution<double> d (-1.0, 1.0);
                ev.beat += d (rng) * 0.01;
                ev.velocity = std::max (20, std::min (127, ev.velocity + (int) std::round (d (rng) * 8.0)));
            }
        }

        return seq;
    }
}
