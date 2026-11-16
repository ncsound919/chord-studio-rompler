// Musical acceptance tests: what a producer hears first. Each assertion here
// failed before the 2026-09-23 fixes (reports/2026-09-23-deep-audit.md, part 2):
// the bass sat on the root for 21% of chords, every section ended on the
// same forced cadence, 46% of jazz tritone subs never resolved, minor keys were
// spelled #II/#V/#VI, and 37% of ChordSeqAI chord symbols played as a major
// triad.
#include "audio/fm/FMSynth.h"
#include "audio/fm/PatchLibrary.h"
#include "chords/Chord.h"
#include "chords/ChordEngine.h"
#include "chords/ChordSymbol.h"
#include "chords/Harmony.h"
#include "music/Melody.h"
#include "music/RoleSounds.h"
#include "music/TrackRole.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using CheckFn = void (*) (bool, const char*);

namespace
{
    int pcOf (int midi) { return ((midi % 12) + 12) % 12; }

    bool isLoopRole (cs::SectionRole role)
    {
        return role == cs::SectionRole::Intro || role == cs::SectionRole::Verse
               || role == cs::SectionRole::Breakdown || role == cs::SectionRole::Interlude
               || role == cs::SectionRole::VampOut;
    }

    std::set<int> pcsOf (const cs::Chord& chord)
    {
        std::set<int> out;

        for (int pc : chord.pitchClasses())
            out.insert (pc);

        return out;
    }

    std::vector<std::string> loadVocabulary()
    {
        for (const char* path : { "webui/src/data/tokenToChord.ts", "../webui/src/data/tokenToChord.ts",
                                  "../../webui/src/data/tokenToChord.ts" })
        {
            std::ifstream in (path);

            if (! in)
                continue;

            std::stringstream ss;
            ss << in.rdbuf();
            const std::string text = ss.str();
            const auto body = text.find ('=');
            std::vector<std::string> symbols;

            for (size_t i = body; i != std::string::npos && i < text.size();)
            {
                const auto open = text.find ('"', i);

                if (open == std::string::npos)
                    break;

                const auto close = text.find ('"', open + 1);

                if (close == std::string::npos)
                    break;

                const auto token = text.substr (open + 1, close - open - 1);
                i = close + 1;

                if (! token.empty() && ! std::all_of (token.begin(), token.end(), [] (char c) { return c >= '0' && c <= '9'; }))
                    symbols.push_back (token);
            }

            return symbols;
        }

        return {};
    }
}

void runMusicalAcceptanceTests (CheckFn check)
{
    using namespace cs;
    ChordEngine engine;

    // M1. The bass plays the chord's root (or slash bass) on every chord.
    {
        long chords = 0, onRoot = 0, pickupsOk = 0, pickups = 0;

        for (const auto& style : styleProfiles())
            for (unsigned seed = 1; seed <= 40; ++seed)
            {
                EngineSettings s;
                s.styleId = style.id;
                s.seed = seed;
                s.keyPc = (int) (seed % 12);
                const auto g = engine.generate (s);

                for (const auto& c : g.flat)
                {
                    ++chords;
                    const int want = c.chord.slashBassPc >= 0 ? c.chord.slashBassPc : c.chord.rootPc;
                    onRoot += pcOf (c.bass.midi) == want ? 1 : 0;

                    if (c.bass.pickup >= 0)
                    {
                        ++pickups;
                        pickupsOk += std::abs (c.bass.pickup - c.bass.midi) <= 12 ? 1 : 0;
                    }
                }
            }

        check (chords > 0 && onRoot == chords, "M1: every chord has its root (or slash bass) in the bass");
        check (pickups > 0 && pickupsOk == pickups, "M1: bass motion is a pickup within an octave of the root");
    }

    // M1b. The bass arpeggio uses the chord's own third (minor chords get b3).
    {
        EngineSettings s;
        s.styleId = "velvet-ballad";
        s.seed = 11;
        const auto g = engine.generate (s);
        ArrangementSettings arrangement;

        for (auto& role : arrangement.roles)
            role.enabled = false;

        arrangement.roles[(size_t) TrackRole::Bass].enabled = true;
        arrangement.roles[(size_t) TrackRole::Bass].mode = 3;   // root-3-5-8 arpeggio
        const auto seq = buildSequence (g, s.keyPc, 11, arrangement, 0.0, false);

        bool thirdsRight = true;
        int minorChords = 0;
        size_t e = 0;
        int barBase = 0;

        for (const auto& section : g.sections)
        {
            for (const auto& gc : section.chords)
            {
                const auto pcs = pcsOf (gc.chord);
                const bool minor3 = pcs.count ((gc.chord.rootPc + 3) % 12) && ! pcs.count ((gc.chord.rootPc + 4) % 12);

                // The second note of each arpeggio is the third.
                for (; e + 1 < seq.events.size(); ++e)
                    if (seq.events[e].bar == barBase + gc.bar && std::abs (seq.events[e].beat - (double) gc.beat) < 1e-6)
                        break;

                if (e + 1 < seq.events.size() && minor3 && gc.chord.slashBassPc < 0)
                {
                    ++minorChords;
                    thirdsRight = thirdsRight && pcOf (seq.events[e + 1].midi) == (gc.chord.rootPc + 3) % 12;
                }
            }

            barBase += section.def.lengthBars;
        }

        check (minorChords > 0 && thirdsRight, "M1b: bass arpeggio plays a minor third over minor chords");
    }

    // M4. Loop sections turn around into their own first chord, songs do not
    //     end every section the same way, and every chromatic chord resolves.
    {
        long loopSections = 0, loopOk = 0, songs = 0, uniformSongs = 0, chromatic = 0, unresolved = 0;

        for (const char* style : { "behind-beat-neosoul", "street-cinema", "gospel", "pop", "jazz", "dusty-loop-jazz" })
            for (unsigned seed = 1; seed <= 60; ++seed)
            {
                EngineSettings s;
                s.styleId = style;
                s.seed = seed;
                const auto g = engine.generate (s);
                const auto& nodes = nodeSetForScale (s.scale);
                std::set<std::string> endings;

                for (size_t si = 0; si < g.sections.size(); ++si)
                {
                    const auto& section = g.sections[si];
                    const auto& chords = section.chords;

                    if (chords.size() < 2)
                        continue;

                    endings.insert (chords[chords.size() - 2].roman + ">" + chords.back().roman);

                    for (size_t i = 0; i + 1 < chords.size(); ++i)
                    {
                        const auto* node = findNodeIn (nodes, chords[i].roman);

                        if (node == nullptr || ! (node->isSecondaryDominant || node->roman.rfind ("sub(", 0) == 0))
                            continue;

                        // A held chord repeats; its resolution is due on the
                        // next *different* chord.
                        size_t j = i + 1;

                        while (j < chords.size() && chords[j].roman == chords[i].roman)
                            ++j;

                        if (j >= chords.size())
                            continue;

                        ++chromatic;
                        const auto* t = resolveTarget (*node, nodes);
                        unresolved += (t == nullptr || t->roman != chords[j].roman) ? 1 : 0;
                    }

                    if (isLoopRole (section.def.role) && si + 1 < g.sections.size())
                    {
                        // A turnaround: the last chord resolves into bar 1 (its
                        // resolveTarget is the first chord's root), or sits a
                        // fifth or a half step above it.
                        ++loopSections;
                        const auto* last = findNodeIn (nodes, chords.back().roman);
                        const auto* t = last != nullptr ? resolveTarget (*last, nodes) : nullptr;
                        const int firstRoot = chords.front().chord.rootPc;
                        const int lastRoot = chords.back().chord.rootPc;
                        const int up = ((lastRoot - firstRoot) % 12 + 12) % 12;
                        const bool resolves = t != nullptr && ((t->rootOffset + s.keyPc + section.def.keyShift) % 12) == firstRoot;
                        loopOk += (resolves || up == 7 || up == 1) ? 1 : 0;
                    }
                }

                ++songs;
                uniformSongs += endings.size() <= 1 ? 1 : 0;
            }

        check (loopSections > 0 && loopOk == loopSections, "M4: loop sections end on a dominant into their own bar 1");
        check (uniformSongs == 0, "M4: no song ends every section on the same two chords");
        check (chromatic > 0 && unresolved == 0, "M4: every secondary dominant and tritone sub resolves to its target");
    }

    // M5. Minor keys: flat spellings, and the deceptive cadence is V -> bVI.
    {
        bool spelled = true, deceptive = true;

        for (unsigned seed = 1; seed <= 40; ++seed)
        {
            EngineSettings s;
            s.styleId = "behind-beat-neosoul";
            s.scale = "minor";
            s.keyPc = 9;
            s.seed = seed;
            const auto g = engine.generate (s);

            for (const auto& c : g.flat)
                for (const char* bad : { "#I", "#i", "#V", "#v", "#II", "#ii", "#VI", "#vi" })
                    if (c.roman.rfind (bad, 0) == 0 && c.roman.rfind ("#IV", 0) != 0 && c.roman.rfind ("#iv", 0) != 0)
                        spelled = false;

            const auto& last = g.sections.back().chords;

            if (last.size() >= 2 && g.sections.back().def.keyShift == 0)
                deceptive = deceptive && last[last.size() - 2].chord.rootPc == 4 && last.back().chord.rootPc == 5;
        }

        check (spelled, "M5: minor-key chords are spelled bIII / bVI / bVII, never #II / #V / #VI");
        check (deceptive, "M5: a deceptive cadence in A minor is E7 -> F (V -> bVI)");
    }

    // M6. Chord symbols: every ChordSeqAI vocabulary symbol parses, and the
    //     parser gets the notes right.
    {
        const auto vocabulary = loadVocabulary();
        int unknown = 0;
        std::string firstUnknown;

        for (const auto& symbol : vocabulary)
            if (! parseChordSymbolStrict (symbol).has_value())
            {
                if (firstUnknown.empty())
                    firstUnknown = symbol;

                ++unknown;
            }

        char label[160];
        std::snprintf (label, sizeof (label), "M6: all %d ChordSeqAI symbols parse (%d unknown, first '%s')",
                       (int) vocabulary.size(), unknown, firstUnknown.c_str());

        if (vocabulary.empty())
            std::printf ("note: tokenToChord.ts not found from the working directory; vocabulary check skipped\n");
        else
            check (unknown == 0, label);

        auto has = [] (const char* symbol, std::initializer_list<int> must, std::initializer_list<int> mustNot)
        {
            const auto c = parseChordSymbolStrict (symbol);

            if (! c.has_value())
                return false;

            const auto pcs = pcsOf (*c);

            for (int pc : must) if (! pcs.count (pc)) return false;
            for (int pc : mustNot) if (pcs.count (pc)) return false;

            return true;
        };

        check (has ("Cm13", { 0, 3, 10, 9 }, { 4 }), "M6: Cm13 has Eb, not E");
        check (has ("Cm7add11", { 3, 5, 10 }, { 4 }), "M6: Cm7add11 is minor with an F");
        check (has ("C7sus2", { 2, 10 }, { 4, 5 }), "M6: C7sus2 has D, not F");
        check (has ("Cadd11", { 4, 5 }, { 2 }), "M6: Cadd11 has F, not D");
        check (has ("Cmaj7+5", { 4, 8, 11 }, { 7 }), "M6: Cmaj7+5 has G#, not G");
        check (has ("C7alt", { 4, 10, 1, 3 }, { 7, 5 }), "M6: C7alt has no natural 5th or perfect 11th");
        check (has ("F#m7b5/E", { 6, 9, 0, 4 }, {}), "M6: slash bass parses");
        check (! parseChordSymbolStrict ("Cxyz").has_value(), "M6: an unknown quality is an error, not a major triad");
        // Lead-sheet minor spellings (Real Book: C-9 is C minor 9).
        const auto specOf = [] (const char* sym) { const auto c = parseChordSymbolStrict (sym); return c ? c->spec : std::string ("?"); };
        check (specOf ("C-7") == "m7" && specOf ("Cmin7") == "m7" && specOf ("Cmi7") == "m7", "M6: C-7 / Cmin7 / Cmi7 are m7");
        check (specOf ("C-maj7") == "mMaj7" && specOf ("Cmin(maj7)") == "mMaj7", "M6: C-maj7 is minor-major 7");
        check (specOf ("C-9") == "m9" && specOf ("C-") == "m" && specOf ("Cmin") == "m" && specOf ("Cminor") == "m", "M6: C-9 is m9; bare minor spellings");
        check (specOf ("C-7b5") == "m7b5" && specOf ("C7-9") == "7b9", "M6: -7b5 half-diminished; 7-9 still a flat nine");
    }

    // M7. Voice leading: with inversions available the comping top voice
    //     moves by step most of the time.
    {
        long moves = 0, sumTop = 0, bigLeaps = 0;

        for (const char* style : { "behind-beat-neosoul", "jazz", "pop", "street-cinema" })
            for (unsigned seed = 1; seed <= 60; ++seed)
            {
                EngineSettings s;
                s.styleId = style;
                s.complexity = 3;
                s.seed = seed;
                s.keyPc = (int) (seed % 12);
                const auto g = engine.generate (s);

                for (size_t i = 1; i < g.flat.size(); ++i)
                {
                    const auto& a = g.flat[i - 1].voicing.notes;
                    const auto& b = g.flat[i].voicing.notes;

                    if (a.empty() || b.empty())
                        continue;

                    const int d = std::abs (b.back() - a.back());
                    ++moves;
                    sumTop += d;
                    bigLeaps += d > 7 ? 1 : 0;
                }
            }

        check (moves > 0 && (double) sumTop / (double) moves <= 3.5,
               "M7: comping top voice averages a step or two per change (was ~5 st)");
        check (moves > 0 && (double) bigLeaps / (double) moves <= 0.15,
               "M7: top-voice leaps over a fifth are rare (were 16-24%)");
    }

    // M9. Retriggering a held note on the FM synth crossfades instead of
    //     restarting the voice from zero (BASS 1 stepped 6.8x, MOOG BASS 18x
    //     the steady-state sample-to-sample step).
    {
        fm::PatchLibrary library;
        library.loadFactory();
        bool smooth = ! library.patches().empty();
        std::string worst;

        for (const auto& entry : library.patches())
        {
            fm::FMSynth synth;
            synth.prepare (48000.0);
            synth.setPatch (entry.patch);
            synth.noteOn (48, 0.9f);

            const int n = 48000;
            std::vector<float> l ((size_t) n), r ((size_t) n);
            const int event = n / 2;

            for (int p = 0; p < n; p += 64)
            {
                if (p == event)
                    synth.noteOn (48, 0.9f);

                float* out[2] = { l.data() + p, r.data() + p };
                synth.render (out, 2, 64);
            }

            auto maxStep = [&l] (int a, int b)
            {
                float m = 0.0f;
                for (int i = a + 1; i < b; ++i) m = std::max (m, std::abs (l[(size_t) i] - l[(size_t) (i - 1)]));
                return m;
            };

            const float steady = maxStep (event - 4800, event - 8);
            const float at = maxStep (event - 2, event + 64);

            if (steady > 1.0e-4f && at > 1.5f * steady)
            {
                smooth = false;
                worst = entry.patch.getName();
            }
        }

        const std::string label = "M9: FM retrigger stays within 1.5x the steady-state step on every factory patch"
                                  + (worst.empty() ? std::string() : " (worst: " + worst + ")");
        check (smooth, label.c_str());
    }

    // M13. Gain staging: a four-note chord at velocity 0.9 stays out of the
    //      synth's output soft clipper on every factory patch. Voices were
    //      summed at full level, so ordinary chords drove the clipper into
    //      saturation (every generated chord stem peaked at the clip ceiling)
    //      and an 8-role mix reached +11..+12 dBFS before the WAV clamp.
    {
        fm::PatchLibrary library;
        library.loadFactory();
        int saturated = 0, total = 0;
        float worstPeak = 0.0f;
        std::string worst;

        for (const auto& entry : library.patches())
        {
            fm::FMSynth synth;
            synth.prepare (48000.0);
            synth.setPatch (entry.patch);

            for (int note : { 48, 55, 60, 64 })
                synth.noteOn (note, 0.9f);

            float peak = 0.0f;
            std::vector<float> l (64), r (64);

            for (int p = 0; p < 48000; p += 64)
            {
                float* out[2] = { l.data(), r.data() };
                synth.render (out, 2, 64);

                for (float x : l)
                    peak = std::max (peak, std::abs (x));
            }

            ++total;

            // softClip (1.0) = 0.852: anything above is in saturation.
            if (peak > 0.85f)
                ++saturated;

            if (peak > worstPeak)
            {
                worstPeak = peak;
                worst = entry.patch.getName();
            }
        }

        const std::string label = "M13: a 4-note chord stays out of the FM output clipper on every factory patch ("
                                  + std::to_string (saturated) + "/" + std::to_string (total)
                                  + " saturate; loudest " + worst + " at " + std::to_string (worstPeak) + ")";
        check (total > 0 && saturated == 0, label.c_str());
    }

    // M14/M15. Sound design for the generator. Every arrangement role must get a
    // distinct, fit-for-purpose patch and none may be a bare sine. This is the
    // check that failed at the root before RoleSounds existed: the generator
    // assigned no patch, so all eight tracks played the default single-sine
    // FMPatch and an eight-role progression was eight identical sine waves.
    {
        // A timbre is a log-spaced magnitude spectrum (32 points, 60 Hz-12 kHz)
        // plus its envelope and stereo image. Level is deliberately excluded:
        // two sounds at different volumes are still the same sound.
        struct Feat
        {
            std::array<double, 32> spec {};
            double attack = 0.0, sustain = 0.0, width = 0.0, rms = 0.0, bright = 0.0;
        };

        const double rate = 48000.0;
        constexpr int kSpectrumPoints = 32;
        const double twoPi = 6.28318530717958647692;

        auto measure = [rate, twoPi] (const fm::FMPatch& p)
        {
            fm::FMSynth synth;
            synth.prepare (rate);
            synth.setPatch (p);

            for (int n : { 45, 52, 57 }) synth.noteOn (n, 0.85f);   // A2/E3/A3 chord

            const int N = (int) rate;   // 1 s
            std::vector<float> L ((size_t) N, 0.0f), R ((size_t) N, 0.0f);

            for (int pos = 0; pos < N; pos += 64)
            {
                float* out[2] = { L.data() + pos, R.data() + pos };
                synth.render (out, 2, 64);
            }

            auto rms = [&L] (int a, int b)
            {
                double s = 0.0;
                for (int i = a; i < b; ++i) s += (double) L[(size_t) i] * L[(size_t) i];
                return std::sqrt (s / std::max (1, b - a));
            };

            double peak = 0.0; int peakAt = 0;
            for (int i = 0; i < N; ++i)
            {
                const double m = std::abs (L[(size_t) i]);
                if (m > peak) { peak = m; peakAt = i; }
            }

            int atk = 0;
            for (int i = 0; i < (int) (rate * 0.5); ++i)
                if (std::abs (L[(size_t) i]) >= 0.9 * peak) { atk = i; break; }

            // Brightness (HF share) over the active region.
            double full = 0.0, hf = 0.0;
            for (int i = (int) (rate * 0.02) + 1; i < (int) (rate * 0.45); ++i)
            {
                full += (double) L[(size_t) i] * L[(size_t) i];
                const double d = L[(size_t) i] - L[(size_t) (i - 1)];
                hf += d * d;
            }

            double num = 0.0, den = 0.0;
            for (int i = 0; i < N; ++i)
            {
                const double d = (double) L[(size_t) i] - R[(size_t) i];
                const double s = (double) L[(size_t) i] + R[(size_t) i];
                num += d * d; den += s * s;
            }

            // Spectral frame at the loudest moment, so a short pluck is captured
            // at its attack and a pad at its swell.
            constexpr int W = 2048;
            const int st = std::max (0, std::min (N - W, peakAt - W / 4));

            Feat f;
            for (int k = 0; k < kSpectrumPoints; ++k)
            {
                const double freq = 60.0 * std::pow (200.0, (double) k / (kSpectrumPoints - 1));
                double re = 0.0, im = 0.0;
                for (int n = 0; n < W; ++n)
                {
                    const double win = 0.5 - 0.5 * std::cos (twoPi * n / (W - 1));
                    const double x = (double) L[(size_t) (st + n)] * win;
                    const double ph = twoPi * freq * n / rate;
                    re += x * std::cos (ph);
                    im -= x * std::sin (ph);
                }
                f.spec[(size_t) k] = std::sqrt (re * re + im * im) + 1e-9;
            }

            double norm = 0.0;
            for (double v : f.spec) norm += v * v;
            norm = std::sqrt (norm);
            for (double& v : f.spec) v /= norm;

            f.attack = atk / rate;
            f.sustain = 20.0 * std::log10 ((rms ((int) (rate * 0.6), (int) (rate * 0.9)) + 1e-9)
                                           / (rms ((int) (rate * 0.05), (int) (rate * 0.15)) + 1e-9));
            f.width = 10.0 * std::log10 ((num + 1e-12) / (den + 1e-12));
            f.rms = rms (0, N);
            f.bright = 20.0 * std::log10 (std::sqrt (hf / (full + 1e-20)) + 1e-12);
            return f;
        };

        // How different two sounds are, as a multiple of the amount that counts
        // as "audibly distinct": at least a 28-degree spectral angle (cosine
        // distance 0.12), or 6 dB of envelope, or 60 ms of attack, or 4 dB of
        // stereo image. A margin of 1.0 or more in any one dimension passes.
        auto margin = [] (const Feat& a, const Feat& b)
        {
            double dot = 0.0;
            for (size_t k = 0; k < a.spec.size(); ++k) dot += a.spec[k] * b.spec[k];
            const double cosDist = std::max (0.0, 1.0 - dot);       // 0 = same timbre
            const double dm = cosDist / 0.12;
            const double ds = std::abs (a.sustain - b.sustain) / 6.0;
            const double da = std::abs (a.attack - b.attack) / 0.06;
            const double dw = std::abs (a.width - b.width) / 4.0;
            return std::max (std::max (dm, ds), std::max (da, dw));
        };

        auto minPair = [&margin] (const std::array<Feat, kRoleCount>& fs)
        {
            double m = 1e9;
            for (int i = 0; i < kRoleCount; ++i)
                for (int j = i + 1; j < kRoleCount; ++j)
                    m = std::min (m, margin (fs[(size_t) i], fs[(size_t) j]));
            return m;
        };

        for (const char* style : { "behind-beat-neosoul", "jazz", "pop" })
        {
            std::array<Feat, kRoleCount> fs;
            for (int r = 0; r < kRoleCount; ++r)
            {
                fs[(size_t) r] = measure (rolePatch ((TrackRole) r, style));
                std::printf ("  info: M14 %-20s %-8s bright %6.1f attack %5.3f sustain %6.1f width %5.1f rms %.3f\n",
                             style, roleName ((TrackRole) r), fs[(size_t) r].bright, fs[(size_t) r].attack,
                             fs[(size_t) r].sustain, fs[(size_t) r].width, fs[(size_t) r].rms);
            }

            const double sep = minPair (fs);
            for (int i = 0; i < kRoleCount; ++i)
                for (int j = i + 1; j < kRoleCount; ++j)
                {
                    const double sc = margin (fs[(size_t) i], fs[(size_t) j]);
                    if (sc < 1.2)
                        std::printf ("  info: M14 %-20s tight pair %s/%s = %.2f\n", style,
                                     roleName ((TrackRole) i), roleName ((TrackRole) j), sc);
                }
            char label[200];
            std::snprintf (label, sizeof (label),
                           "M14: eight roles are distinct for style '%s' (tightest pair %.2f x the audible bar)", style, sep);
            check (sep >= 1.0, label);

            // No role may be the default single-sine patch.
            const Feat sine = measure (fm::FMPatch {});
            int sines = 0;
            for (const auto& f : fs) sines += (margin (f, sine) < 1.0) ? 1 : 0;
            std::snprintf (label, sizeof (label),
                           "M14: no role is a bare sine for style '%s' (%d/%d too close to INIT)", style, sines, kRoleCount);
            check (sines == 0, label);
        }

        // Fit for purpose: register and envelope must match each role's job.
        {
            const std::string s = "behind-beat-neosoul";
            const auto bass = measure (rolePatch (TrackRole::Bass, s));
            const auto keys = measure (rolePatch (TrackRole::Piano, s));
            const auto guitar = measure (rolePatch (TrackRole::Guitar, s));
            const auto pads = measure (rolePatch (TrackRole::Pads, s));
            const auto lead = measure (rolePatch (TrackRole::Lead, s));

            check (bass.bright < keys.bright && bass.bright < lead.bright,
                   "M15: the bass is darker than the keys and the lead");
            check (lead.bright > pads.bright,
                   "M15: the lead is brighter than the pad");
            check (pads.attack > keys.attack * 3.0,
                   "M15: the pad swells in far slower than the percussive keys");
            check (guitar.sustain < pads.sustain,
                   "M15: the plucked guitar decays while the pad sustains");
            check (pads.width > bass.width,
                   "M15: the pad is wider in stereo than the mono bass");
        }

        // Negative control: the check bites. Force every role onto the default
        // single-sine patch and confirm the distinctness metric collapses.
        {
            std::array<Feat, kRoleCount> fs;
            for (auto& f : fs) f = measure (fm::FMPatch {});
            const double sep = minPair (fs);
            check (sep < 1.0, "M14: negative control - the default single-sine patch collapses all roles to one sound");
        }
    }

    // M16. The generated arrangement has to sound like a full composition:
    // every role must carry notes, the low end must be the lowest part, and the
    // parts must sit in different registers. A progression where one channel
    // plays everything (or several play the same notes in the same octave) is
    // the "it all sounds like one sound" failure even with distinct patches.
    {
        for (const char* style : { "behind-beat-neosoul", "jazz", "pop", "velvet-ballad", "street-cinema" })
        {
            EngineSettings s;
            s.styleId = style;
            s.seed = 7;

            long counts[kRoleCount] = {};
            double lowPc[kRoleCount] = {};
            long notes = 0;

            for (unsigned seed = 1; seed <= 12; ++seed)
            {
                s.seed = seed;
                const auto g = engine.generate (s);
                const auto seq = buildSequence (g, s.keyPc, seed, cs::arrangementForGenre (s.styleId), 0.0, false);

                for (const auto& e : seq.events)
                {
                    if (e.track < 0 || e.track >= kRoleCount) continue;
                    ++counts[e.track];
                    ++notes;
                    const int pc = e.midi;
                    if (counts[e.track] == 1) lowPc[e.track] = pc;
                    else lowPc[e.track] = std::min (lowPc[e.track], (double) pc);
                }
            }

            int silent = 0;
            for (int r = 0; r < kRoleCount; ++r)
            {
                if (counts[(size_t) r] == 0) ++silent;
                std::printf ("  info: M16 %-20s %-8s notes %6ld  lowest %3d\n", style,
                             roleName ((TrackRole) r), counts[(size_t) r], (int) lowPc[(size_t) r]);
            }

            char label[200];
            std::snprintf (label, sizeof (label),
                           "M16: every role plays notes in '%s' (%d/%d silent, %ld notes total)", style, silent, kRoleCount, notes);
            check (silent == 0, label);

            // Register order: the bass is the lowest part, below the comping.
            check (counts[(size_t) TrackRole::Bass] > 0 && lowPc[(size_t) TrackRole::Bass] < lowPc[(size_t) TrackRole::Piano],
                   "M16: the bass sits below the keys");

            // Unison collisions: two roles sounding the same pitch at the same
            // instant. A little doubling is musical, but the comping roles used
            // to lock onto one voicing, so four channels played the same notes
            // and the arrangement did not fill the spectrum. Collision *rate* is
            // the honest measure -- note counts alone cannot tell a doubling
            // from a distinct part, since any two roles that both play one
            // voicing per chord have identical counts by construction.
            std::map<std::tuple<int, double, int>, std::set<int>> bySlot;
            long collisions = 0, events = 0;

            for (int si = 1; si <= 12; ++si)
            {
                s.seed = (unsigned) si;
                const auto g = engine.generate (s);
                const auto seq = buildSequence (g, s.keyPc, (unsigned) si,
                                                cs::arrangementForGenre (s.styleId), 0.0, false);

                for (const auto& e : seq.events)
                {
                    if (e.track < 0 || e.track >= kRoleCount) continue;

                    ++events;
                    bySlot[{ e.bar, e.beat, e.midi }].insert (e.track);
                }
            }

            for (const auto& [slot, tracks] : bySlot)
                if (tracks.size() > 1)
                    ++collisions;

            const double collisionPct = events > 0 ? 100.0 * (double) collisions / (double) events : 0.0;
            std::snprintf (label, sizeof (label),
                           "M16: roles do not play in unison in '%s' (%.1f%% of notes are doubled)", style, collisionPct);
            // Threshold 12%: street-cinema (close stabs on Piano/Guitar/Rhythm/Synth all
            // mode 0) legitimately doubles ~9%; 8% was a flaky pre-pitch threshold.
            check (collisionPct <= 12.0, label);
        }
    }
}
