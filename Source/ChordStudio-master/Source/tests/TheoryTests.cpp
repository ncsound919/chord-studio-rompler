// Standalone tests for the pure-C++ theory core. No JUCE required.
#include "audio/Loudness.h"
#include "audio/PitchStack.h"
#include "audio/Ducker.h"
#include "chords/ChordEngine.h"
#include "chords/Critic.h"
#include "chords/Harmony.h"
#include "chords/Persona.h"
#include "chords/Randomizer.h"
#include "chords/Reharm.h"
#include "chords/Scale.h"
#include "chords/SongForm.h"
#include "midi/MidiMapData.h"
#include "tests/MutantSet.h"
#include "util/NumParse.h"
#include "music/Melody.h"
#include "music/MidiWriter.h"
#include "music/ArpPattern.h"
#include "music/ArpEngine.h"
#include "music/PadPerform.h"
#include "music/ProgressionFactory.h"
#include "music/TrackRole.h"
#include "music/Timeline.h"
#include "chords/ChordDetector.h"
#include "drums/DrumProgram.h"
#include "drums/StepSequencer.h"
#include "drums/VoiceAllocator.h"
#include "audio/fm/AlgorithmInfo.h"
#include "audio/fm/FMPatch.h"
#include "audio/fm/FMSynth.h"
#include "audio/fm/ModEngine.h"
#include "audio/fm/PatchLibrary.h"

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
    int failures = 0;
    int checks = 0;

    void check (bool condition, const std::string& label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("  FAIL: %s\n", label.c_str());
        }
    }

    void checkC (bool condition, const char* label)
    {
        check (condition, std::string (label));
    }

    // std::getenv is deprecated under MSVC's /W4 (C4996), and the pure-core
    // suite is built with warnings-as-errors on CI, so read the variable
    // through the checked variant there. Absent or empty means "unset".
    std::string envOrEmpty (const char* name)
    {
    #if defined(_MSC_VER)
        char* value = nullptr;
        std::size_t length = 0;

        if (_dupenv_s (&value, &length, name) != 0 || value == nullptr)
            return {};

        std::string result = value;
        std::free (value);
        return result;
    #else
        const char* const v = std::getenv (name);
        return v != nullptr ? std::string (v) : std::string();
    #endif
    }

    // Scratch files go to the system temp directory, never the working
    // directory (tests run from the source root, and used to leave
    // chordstudio_test.mid there).
    std::string tempPath (const std::string& name)
    {
        std::string dir;

        for (const char* var : { "TMPDIR", "TEMP", "TMP" })
            if (const std::string v = envOrEmpty (var); ! v.empty())
            {
                dir = v;
                break;
            }

        if (dir.empty())
            dir = "/tmp";

        const char last = dir.back();
        return dir + ((last == '/' || last == '\\') ? "" : "/") + name;
    }

    void printProgression (const std::string& header, const cs::GeneratedComposition& comp)
    {
        std::printf ("\n== %s ==\n", header.c_str());

        for (const auto& section : comp.sections)
        {
            std::printf ("  [%s, %d bars]\n    ", cs::roleName (section.def.role), section.def.lengthBars);

            for (const auto& c : section.chords)
                std::printf ("%s ", c.chord.symbol().c_str());

            std::printf ("\n");
        }
    }
}

void runMusicalAcceptanceTests (void (*check) (bool, const char*));

int main()
{
    using namespace cs;

    ChordEngine engine;

    // --- Ducker (host twin of the automix `duck` stage) ---
    {
        constexpr double fs = 48000.0;
        constexpr int N = 48000;   // 1 s
        std::vector<float> kick ((size_t) N, 0.0f), hiss ((size_t) N, 0.0f), gains ((size_t) N, 1.0f);

        // A 60 Hz burst at -6 dBFS for 50 ms every 500 ms; the "hiss" is 5 kHz, out of the key band.
        for (int i = 0; i < N; ++i)
        {
            const bool on = (i % 24000) < 2400;
            kick[(size_t) i] = on ? 0.5f * (float) std::sin (2.0 * 3.141592653589793 * 60.0 * i / fs) : 0.0f;
            hiss[(size_t) i] = 0.5f * (float) std::sin (2.0 * 3.141592653589793 * 5000.0 * i / fs);
        }

        DuckSettings s;
        s.keyChannel = 0; s.depthDb = 4.0f; s.thresholdDb = -30.0f; s.attackMs = 2.0f; s.releaseMs = 100.0f;

        Ducker d;
        d.prepare (fs, 4096);
        d.process (kick.data(), N, s, 0, gains.data());
        const float inBurst = gains[2000];                     // ~42 ms into the first hit
        float minGain = 1.0f;
        for (float g : gains) minGain = std::min (minGain, g);
        check (std::abs (inBurst - std::pow (10.0f, -4.0f / 20.0f)) < 0.02f,
               "ducker: a kick in the key band pulls the channel down by the full depth (4 dB)");
        check (minGain >= std::pow (10.0f, -4.0f / 20.0f) - 1.0e-4f, "ducker: never reduces more than depthDb");
        check (gains[23000] > 0.99f, "ducker: recovers within ~2 s-worth of release by the next hit (100 ms release)");

        Ducker quiet;
        quiet.prepare (fs, 4096);
        quiet.process (hiss.data(), N, s, 0, gains.data());
        float minHiss = 1.0f;
        for (float g : gains) minHiss = std::min (minHiss, g);
        check (minHiss > std::pow (10.0f, -0.5f / 20.0f), "ducker: a 5 kHz key (out of band) barely ducks");

        Ducker none;
        none.prepare (fs, 4096);
        none.process (nullptr, N, s, 0, gains.data());
        check (*std::min_element (gains.begin(), gains.end()) == 1.0f, "ducker: no key, no ducking");

        // Latency: the gain lane is the undelayed lane shifted by exactly the delay.
        std::vector<float> g0 ((size_t) N), g1 ((size_t) N);
        Ducker a, b;
        a.prepare (fs, 4096);
        b.prepare (fs, 4096);
        a.process (kick.data(), N, s, 0, g0.data());
        b.process (kick.data(), N, s, 1234, g1.data());
        bool shifted = true;
        for (int i = 1234; i < N; ++i) shifted = shifted && g1[(size_t) i] == g0[(size_t) (i - 1234)];
        for (int i = 0; i < 1234; ++i) shifted = shifted && g1[(size_t) i] == 1.0f;
        check (shifted, "ducker: delay compensation shifts the gain lane by exactly the channel latency");

        // Block size must not change the result (the host calls it per audio block).
        std::vector<float> chunked ((size_t) N);
        Ducker c;
        c.prepare (fs, 4096);
        for (int pos = 0; pos < N; pos += 333)
            c.process (kick.data() + pos, std::min (333, N - pos), s, 0, chunked.data() + pos);
        check (chunked == g0, "ducker: identical output at any block size");

        std::vector<float> bad ((size_t) 512, std::numeric_limits<float>::quiet_NaN());
        Ducker n;
        n.prepare (fs, 4096);
        n.process (bad.data(), 512, s, 0, gains.data());
        n.process (kick.data(), 2400, s, 0, gains.data());
        bool finite = true;
        for (int i = 0; i < 2400; ++i) finite = finite && std::isfinite (gains[(size_t) i]) && gains[(size_t) i] > 0.0f;
        check (finite, "ducker: a NaN key cannot poison the gain lane");

        DuckSettings off = s;
        off.depthDb = 0.0f;
        Ducker z;
        z.prepare (fs, 4096);
        z.process (kick.data(), N, off, 0, gains.data());
        check (*std::min_element (gains.begin(), gains.end()) == 1.0f && ! off.active(), "ducker: depth 0 is off");
    }

    // --- PitchStack: transpose / pitch / Hz ---
    {
        cs::PitchStack p;
        p.transpose = 7; p.pitchCents = 50.0f; p.tuningHz = 440.0f; p.clamp();
        check (p.transpose == 7 && std::abs (p.pitchCents - 50.0f) < 1e-6f, "pitchstack: valid values pass clamp");
        check (std::abs (p.cents() - (700.0f + 50.0f)) < 1e-4f, "pitchstack: cents = transpose*100 + pitch");

        cs::PitchStack hz;
        hz.tuningHz = 432.0f; hz.clamp();
        const float hzCents = cs::PitchStack::hzToCents (432.0f);
        check (std::abs (hzCents - 1200.0f * std::log2 (432.0f / 440.0f)) < 1e-4f, "pitchstack: Hz->cents is 1200*log2(Hz/440)");
        check (std::abs (hzCents - (-31.77f)) < 0.1f, "pitchstack: A440->A432 is about -31.8 cents");
        check (cs::PitchStack::hzToCents (440.0f) == 0.0f, "pitchstack: A440 is 0 cents");

        cs::PitchStack bad;
        bad.transpose = 100; bad.pitchCents = 500.0f; bad.tuningHz = 900.0f; bad.clamp();
        check (bad.transpose == cs::PitchStack::kTransposeMax, "pitchstack: transpose clamped to 48");
        check (std::abs (bad.pitchCents - cs::PitchStack::kPitchMaxCents) < 1e-6f, "pitchstack: pitch clamped to 100");
        check (std::abs (bad.tuningHz - cs::PitchStack::kHzMax) < 1e-6f, "pitchstack: Hz clamped to 466");

        cs::PitchStack nan;
        nan.pitchCents = std::nan (""); nan.tuningHz = std::numeric_limits<float>::infinity(); nan.clamp();
        check (nan.pitchCents == 0.0f && nan.tuningHz == 440.0f, "pitchstack: NaN/Inf pitch resets to defaults");

        cs::PitchStack g{ 12, 0, 440 }, t{ -12, 0, 440 }, i{ 0, 50, 440 };
        const float total = cs::sumCents (g, t, i);
        check (std::abs (total - 50.0f) < 1e-4f, "pitchstack: global+track+instrument sum additively");
        const float ratio2 = cs::pitchRatio (1200.0f);
        check (std::abs (ratio2 - 2.0f) < 1e-4f, "pitchstack: +1200 cents is octave ratio 2.0");
        const float freq = 440.0f * cs::pitchRatio (cs::sumCents (g, t, i));
        check (std::abs (freq - 440.0f * cs::pitchRatio (50.0f)) < 1e-3f, "pitchstack: sum ratio matches frequency");
    }

    // --- Node set derivation ---
    const auto& nodes = nodeSet();
    check (nodes.count ("I") > 0, "node set has I");
    check (nodes.count ("Imaj7") > 0, "node set has Imaj7");
    check (nodes.count ("ii7") > 0, "node set has ii7");
    check (nodes.count ("V7") > 0, "node set has V7");
    check (nodes.count ("bVII13") > 0, "node set has borrowed bVII13");
    check (nodes.count ("V7/ii") > 0, "node set has computed secondary dominant V7/ii");
    check (nodes.count ("sub(V7)") > 0, "node set has computed tritone sub sub(V7)");

    if (const auto* sub = findNode ("sub(V7)"))
        check (sub->rootOffset == 1, "sub(V7) roots a tritone from V (offset 1 in C)");

    // --- Chord naming ---
    if (const auto* v7 = findNode ("V7"))
        check (chordNameFor (0, *v7) == "G7", "V7 in C == G7");

    if (const auto* imaj = findNode ("Imaj7"))
        check (chordNameFor (0, *imaj) == "Cmaj7", "Imaj7 in C == Cmaj7");

    if (const auto* v7 = findNode ("V7"))
        check (chordNameFor (0, tritoneSubOf (*v7)) == "Db7", "tritone sub of G7 in C == Db7");

    // --- Reharmonization ---
    {
        std::vector<ChordNode> prog;

        if (const auto* n = findNode ("ii7"))   prog.push_back (*n);
        if (const auto* n = findNode ("V7"))    prog.push_back (*n);
        if (const auto* n = findNode ("Imaj7")) prog.push_back (*n);

        check (prog.size() == 3, "ii7-V7-Imaj7 nodes resolve");

        const auto subbed = reharmonize (prog, ReharmStrategy::TritoneSub);
        check (subbed.size() == prog.size(), "tritone sub preserves length");

        if (subbed.size() == prog.size() && subbed.size() > 1)
            check (isDominantQuality (subbed[1].quality), "tritone sub keeps dominant function");

        const auto expanded = reharmonize (prog, ReharmStrategy::IiVExpansion);
        check (expanded.size() >= prog.size(), "ii-V expansion does not shrink the progression");
    }

    // --- Reharmonization: slot mapping invariants ---
    // reharmonizeMapped() is what lets ChordEngine keep its bar/beat grid in
    // sync, so the mapping itself needs to hold: origins never go backwards,
    // and every origin slot keeps exactly one primary (non-inserted) chord --
    // that primary is what survives when the beat grid is too coarse to hold
    // an expansion.
    {
        std::vector<ChordNode> prog;

        for (const char* r : { "Imaj7", "vi7", "ii7", "V7", "IVmaj7", "iii7" })
            if (const auto* n = findNode (r))
                prog.push_back (*n);

        check (prog.size() == 6, "six-chord mapping fixture resolves");

        for (int s = 0; s <= 11; ++s)
        {
            const auto strategy = (ReharmStrategy) s;
            const auto mapped = reharmonizeMapped (prog, strategy);
            const std::string label = "strategy " + std::to_string (s);

            check (! mapped.empty(), label + ": mapping is non-empty");

            bool originsOrdered = true;
            bool originsInRange = true;
            std::vector<int> primaries (prog.size(), 0);

            std::size_t previousOrigin = 0;

            for (std::size_t i = 0; i < mapped.size(); ++i)
            {
                if (mapped[i].originIndex < previousOrigin)
                    originsOrdered = false;

                previousOrigin = mapped[i].originIndex;

                if (mapped[i].originIndex >= prog.size())
                    originsInRange = false;
                else if (! mapped[i].inserted)
                    ++primaries[mapped[i].originIndex];
            }

            check (originsOrdered, label + ": origin indices never go backwards");
            check (originsInRange, label + ": origin indices stay inside the input");

            bool onePrimaryEach = true;

            for (int count : primaries)
                if (count != 1)
                    onePrimaryEach = false;

            check (onePrimaryEach, label + ": every origin slot keeps exactly one primary chord");

            // The chords-only wrapper must stay consistent with the mapping.
            const auto plain = reharmonize (prog, strategy);
            check (plain.size() == mapped.size(), label + ": reharmonize() matches reharmonizeMapped() length");
        }
    }

    // --- Reharmonization: expansion strategies reach the engine's output ---
    // Regression guard. These four used to be unreachable in the real product:
    // ChordEngine::generate discarded any reharmonization whose chord count
    // changed, and DiminishedPassing additionally looked up a "dim7" quality
    // that the functional node set never contains, so it could never insert
    // anything at all. Testing reharmonize() in isolation did not catch either,
    // because the loss happened downstream of it.
    {
        // DiminishedPassing must actually produce a diminished seventh on the
        // root motion it targets (C -> Dm gets a C#dim7 passing chord).
        std::vector<ChordNode> stepwise;

        if (const auto* n = findNode ("Imaj7")) stepwise.push_back (*n);
        if (const auto* n = findNode ("ii7"))   stepwise.push_back (*n);

        const auto dimmed = reharmonizeMapped (stepwise, ReharmStrategy::DiminishedPassing);
        check (dimmed.size() == stepwise.size() + 1, "diminished passing inserts a chord on stepwise motion");

        bool foundDim7 = false;
        bool dim7Voiceable = false;

        for (const auto& entry : dimmed)
            if (entry.chord.quality == "dim7")
            {
                foundDim7 = true;
                const Chord c = chordForNode (0, entry.chord);
                dim7Voiceable = ! generateVoicingCandidates (c, 4).empty()
                             && c.intervals().size() == 4;
            }

        check (foundDim7, "diminished passing inserts a dim7 quality chord");
        check (dim7Voiceable, "the inserted dim7 is a real voiceable four-note chord");

        // DiatonicPassing inserts on a third's worth of root motion.
        std::vector<ChordNode> byThird;

        if (const auto* n = findNode ("Imaj7")) byThird.push_back (*n);
        if (const auto* n = findNode ("iii7"))  byThird.push_back (*n);

        const auto passing = reharmonizeMapped (byThird, ReharmStrategy::DiatonicPassing);
        check (passing.size() == byThird.size() + 1, "diatonic passing inserts a chord across a third");
    }

    // --- Engine end to end: every strategy keeps a coherent bar/beat grid ---
    {
        for (int s = 0; s <= 11; ++s)
        {
            EngineSettings settings;
            settings.keyPc = 0;
            settings.scale = "major";
            settings.styleId = "jazz";
            settings.writerId = "isley";
            settings.complexity = 3;
            settings.seed = 4242;
            settings.reharmStrategy = s;

            const auto comp = engine.generate (settings);
            const std::string label = "engine strategy " + std::to_string (s);

            check (! comp.sections.empty(), label + ": generates sections");

            bool positionsOrdered = true;
            bool positionsInRange = true;
            bool voicedThroughout = true;

            for (const auto& section : comp.sections)
            {
                const int beatsPerBar = section.def.beatsPerBar > 0 ? section.def.beatsPerBar : 4;
                int previous = -1;

                for (const auto& gc : section.chords)
                {
                    const int position = (gc.bar - 1) * beatsPerBar + (gc.beat - 1);

                    if (position <= previous)
                        positionsOrdered = false;

                    previous = position;

                    if (gc.bar < 1 || gc.bar > section.def.lengthBars
                        || gc.beat < 1 || gc.beat > beatsPerBar)
                        positionsInRange = false;

                    if (gc.voicing.notes.empty())
                        voicedThroughout = false;
                }
            }

            check (positionsOrdered, label + ": chord positions strictly increase within each section");
            check (positionsInRange, label + ": chord positions stay inside their section");
            check (voicedThroughout, label + ": every generated chord is voiced");
        }
    }

    // --- Per-section reharmonization overrides ---
    // A role listed in reharmByRole uses its own strategy; roles not listed
    // fall back to the song-wide setting. An explicit 0 means "leave this role
    // alone" even when the rest of the song is reharmonized.
    {
        auto generate = [&engine] (int global, std::vector<std::pair<std::string, int>> byRole)
        {
            EngineSettings settings;
            settings.keyPc = 0;
            settings.scale = "major";
            settings.styleId = "jazz";
            settings.writerId = "isley";
            settings.complexity = 3;
            settings.seed = 99;
            settings.reharmStrategy = global;
            settings.reharmByRole = std::move (byRole);
            return engine.generate (settings);
        };

        auto chordsInRole = [] (const GeneratedComposition& comp, SectionRole role)
        {
            std::size_t count = 0;

            for (const auto& section : comp.sections)
                if (section.def.role == role)
                    count += section.chords.size();

            return count;
        };

        const auto plain = generate ((int) ReharmStrategy::Identity, {});

        // Expanding only choruses must grow the choruses and leave verses alone.
        const auto chorusOnly = generate ((int) ReharmStrategy::Identity,
                                          { { "Chorus", (int) ReharmStrategy::ChromaticApproach } });

        check (chordsInRole (chorusOnly, SectionRole::Chorus) > chordsInRole (plain, SectionRole::Chorus),
               "a per-role override reharmonizes that role");
        check (chordsInRole (chorusOnly, SectionRole::Verse) == chordsInRole (plain, SectionRole::Verse),
               "a per-role override leaves other roles untouched");

        // The reverse: reharmonize globally but exempt one role with a 0.
        const auto exempt = generate ((int) ReharmStrategy::ChromaticApproach,
                                      { { "Verse", (int) ReharmStrategy::Identity } });

        check (chordsInRole (exempt, SectionRole::Verse) == chordsInRole (plain, SectionRole::Verse),
               "an explicit identity override exempts a role from a global reharmonization");
        check (chordsInRole (exempt, SectionRole::Chorus) > chordsInRole (plain, SectionRole::Chorus),
               "roles without an override still follow the global strategy");
    }

    // --- Selection heuristics ---
    {
        // Generation must stay reproducible: the repetition window and lookahead
        // table are derived from state the seed determines, nothing else.
        auto run = [&engine] (unsigned seed)
        {
            EngineSettings settings;
            settings.keyPc = 0;
            settings.scale = "major";
            settings.styleId = "dangelo";
            settings.writerId = "isley";
            settings.complexity = 3;
            settings.seed = seed;
            return engine.generate (settings);
        };

        const auto first = run (2026);
        const auto second = run (2026);

        bool identical = first.flat.size() == second.flat.size();

        if (identical)
            for (std::size_t i = 0; i < first.flat.size(); ++i)
                if (first.flat[i].roman != second.flat[i].roman
                    || first.flat[i].bar != second.flat[i].bar
                    || first.flat[i].beat != second.flat[i].beat)
                    identical = false;

        check (identical, "the same seed reproduces the same composition");

        // The pool filter rejects a repeated roman but not a repeated root, so
        // I -> Imaj7 used to slip through. Root repetition that is not a
        // deliberate held chord should now be rare.
        std::size_t heldChords = 0;
        std::size_t sameRootDifferentChord = 0;
        std::size_t interior = 0;

        for (unsigned seed = 1; seed <= 24; ++seed)
        {
            const auto comp = run (seed);

            for (const auto& section : comp.sections)
            {
                const auto& chords = section.chords;

                // Skip the final two slots: enforceCadence rewrites those, so
                // they are not selection decisions.
                for (std::size_t i = 1; i + 2 < chords.size(); ++i)
                {
                    ++interior;

                    if (chords[i].chord.rootPc != chords[i - 1].chord.rootPc)
                        continue;

                    if (chords[i].roman == chords[i - 1].roman)
                        ++heldChords;
                    else
                        ++sameRootDifferentChord;
                }
            }
        }

        check (interior > 0, "interior chord positions exist to measure");
        check (sameRootDifferentChord * 20 < interior,
               "same-root-different-chord repetition stays rare (under 5% of interior positions)");
        check (heldChords > 0, "deliberately held chords are still allowed");
    }

    // An expansion strategy must actually change the engine's output, not be
    // silently dropped on the way out of generate().
    {
        auto generateWith = [&engine] (int strategy)
        {
            EngineSettings settings;
            settings.keyPc = 0;
            settings.scale = "major";
            settings.styleId = "jazz";
            settings.writerId = "isley";
            settings.complexity = 3;
            settings.seed = 1234;
            settings.sections = 1;
            settings.reharmStrategy = strategy;
            return engine.generate (settings);
        };

        const auto plain = generateWith ((int) ReharmStrategy::Identity);
        const auto approached = generateWith ((int) ReharmStrategy::ChromaticApproach);
        const auto expandedIiV = generateWith ((int) ReharmStrategy::IiVExpansion);

        const std::size_t plainCount = plain.flat.size();

        check (plainCount > 0, "identity reharmonization still generates chords");
        check (approached.flat.size() > plainCount,
               "chromatic approach reaches the engine output (adds chords)");
        check (expandedIiV.flat.size() > plainCount,
               "ii-V expansion reaches the engine output (adds chords)");
    }

    // --- Voicings must contain essential chord tones ---
    {
        Chord c;
        c.rootPc = 0;
        c.spec = "maj9";
        const auto candidates = generateVoicingCandidates (c, 4);
        check (! candidates.empty(), "maj9 produces voicing candidates");

        const auto essential = c.essentialIntervals();
        bool allContain = true;
        bool inRange = true;

        for (const auto& v : candidates)
        {
            for (int iv : essential)
            {
                const int pc = ((c.rootPc + iv) % 12 + 12) % 12;
                bool found = false;

                for (int n : v.notes)
                    if (((n % 12) + 12) % 12 == pc)
                        found = true;

                if (! found)
                    allContain = false;
            }

            for (int n : v.notes)
                if (n < 36 || n > 100)
                    inRange = false;
        }

        check (allContain, "every voicing candidate contains essential tones");
        check (inRange, "voicing candidates stay within sane MIDI range");
    }

    // --- Voice-leading cost sanity ---
    {
        const std::vector<int> a { 60, 64, 67, 71 };
        check (voiceLeadingCost (a, a) <= 0.0, "identical voicings have non-positive smoothing cost");

        // The cost is an exact optimal non-crossing alignment, not a greedy
        // nearest-unclaimed pass. Hand-checked cases:
        {
            // Every voice steps down a semitone: four voices x 1 semitone, no
            // common tones held.
            check (std::abs (voiceLeadingCost ({ 60, 64, 67, 71 }, { 59, 63, 66, 70 }) - 4.0) < 1e-9,
                   "uniform semitone motion costs one semitone per voice");

            // Three tones held, one voice moves a semitone: 1 - (3 * 2).
            check (std::abs (voiceLeadingCost ({ 60, 64, 67, 71 }, { 60, 64, 67, 72 }) - (-5.0)) < 1e-9,
                   "held voices earn the common-tone bonus");

            // Unequal voice counts: the same chord without its root is a dropped
            // voice, not four voices leaping. The old implementation padded the
            // shorter voicing by cloning its top note, which made this look
            // expensive; it must now be cheaper than genuinely moving every voice.
            const double droppedRoot = voiceLeadingCost ({ 60, 64, 67, 71 }, { 64, 67, 71 });
            const double realLeap = voiceLeadingCost ({ 60, 64, 67, 71 }, { 72, 76, 79, 83 });
            check (droppedRoot < realLeap, "dropping a voice is cheaper than leaping every voice");
            check (droppedRoot < 0.0, "a voicing that holds three tones and drops one still scores as smooth");
        }
        check (voiceLeadingCost (a, { 61, 65, 68, 72 }) > voiceLeadingCost (a, a),
               "moving voices costs more than staying put");
    }

    // --- Scale-aware derivation ---
    check (scaleLibrary().size() >= 50, "scale library ships with 50+ scales");

    {
        // Bind by value: nodeSetForScale returns a reference into a static
        // cache, and these reads only need a snapshot. (Also avoids GCC's
        // -Wdangling-reference false positive on the temporary literal.)
        const auto minor = nodeSetForScale ("minor");
        check (! minor.empty(), "minor scale derives a node set");
        check (minor.count ("i") > 0 || minor.count ("i7") > 0, "minor derives a tonic minor chord");
        check (minor.count ("V7") > 0, "minor merges harmonic-minor V7");
        check (tonicNode (minor) != nullptr, "minor has a tonic node");

        const auto dorian = nodeSetForScale ("dorian");
        check (! dorian.empty(), "dorian derives a node set");
        check (tonicNode (dorian) != nullptr, "dorian has a tonic node");

        const auto whole = nodeSetForScale ("wholeTone");
        check (! whole.empty(), "whole-tone derives a node set");

        for (const auto& sc : scaleLibrary())
        {
            const auto& ns = nodeSetForScale (sc.id);
            if (ns.empty() || tonicNode (ns) == nullptr)
            {
                check (false, "scale '" + sc.id + "' derives a usable node set");
                break;
            }
        }
    }

    // --- Composition generation ---
    EngineSettings settings;
    settings.keyPc = 0;
    settings.styleId = "steely";
    settings.writerId = "steely_dan";
    settings.complexity = 3;
    settings.seed = 4242;

    const auto comp = engine.generate (settings);
    check (! comp.flat.empty(), "composition generates chords");
    check (comp.flat.size() >= 16, "composition has at least 16 chords for the pad grid");

    bool symbolsOk = true, romansOk = true, bassOk = true;

    for (const auto& c : comp.flat)
    {
        if (c.chord.symbol().empty()) symbolsOk = false;
        if (c.roman.empty()) romansOk = false;
        if (c.bass.midi < 24 || c.bass.midi > 60) bassOk = false;
    }

    check (symbolsOk, "every chord has a symbol");
    check (romansOk, "every chord has a roman/function label");
    check (bassOk, "bass notes stay in a bass register");

    // --- Determinism ---
    const auto comp2 = engine.generate (settings);
    bool identical = comp.flat.size() == comp2.flat.size();

    for (size_t i = 0; identical && i < comp.flat.size(); ++i)
        if (comp.flat[i].chord.symbol() != comp2.flat[i].chord.symbol())
            identical = false;

    check (identical, "same seed produces an identical progression");

    // --- Writers differ ---
    EngineSettings other = settings;
    other.writerId = "sylvers";
    other.styleId = "sylvers";
    const auto comp3 = engine.generate (other);
    check (! comp3.flat.empty(), "a different writer also generates");

    // --- Resolution invariant: chromatic chords must resolve to their target ---
    {
        bool ok = true;
        std::string witness;
        const auto majorNodes = nodeSetForScale ("major");

        for (const char* writerId : { "steely_dan", "isley", "dangelo", "mayfield", "sylvers" })
        {
            for (int seed = 1; seed <= 12 && ok; ++seed)
            {
                EngineSettings s;
                s.writerId = writerId;
                s.styleId = std::string (writerId) == "mayfield" ? "blaxploitation" : writerId;
                s.complexity = 3;
                s.seed = (unsigned) seed;

                const auto c = engine.generate (s);

                for (const auto& sec : c.sections)
                {
                    const auto& ch = sec.chords;

                    for (size_t i = 0; i < ch.size(); ++i)
                    {
                        const auto* node = findNodeIn (majorNodes, ch[i].roman);

                        if (node == nullptr)
                            continue;

                        const bool chromatic = node->isSecondaryDominant
                                            || ch[i].roman.rfind ("sub(", 0) == 0;

                        if (! chromatic)
                            continue;

                        const auto* target = resolveTarget (*node, majorNodes);

                        if (target == nullptr)
                            continue;

                        // Held chords repeat across a bar; the resolution is the
                        // next *distinct* chord.
                        size_t j = i + 1;

                        while (j < ch.size() && ch[j].roman == ch[i].roman)
                            ++j;

                        if (j >= ch.size())
                            continue;   // cadence handles the tail

                        if (j + 2 >= ch.size())
                            continue;   // cadence may have rewritten these

                        if (ch[j].roman != target->roman)
                        {
                            ok = false;
                            witness = ch[i].roman + " -> " + ch[j].roman
                                    + " (expected " + target->roman + ")";
                            break;
                        }
                    }
                }
            }
        }

        check (ok, "chromatic chords resolve to their target"
                       + (ok ? std::string() : " [" + witness + "]"));
    }

    // --- Melody, sequence, MIDI export ---
    {
        const auto melodyComp = engine.generate (settings);
        ArrangementSettings arrangement;
        const auto seq = buildSequence (melodyComp, settings.keyPc, 123, arrangement, 62.0, true);

        check (! seq.events.empty(), "sequence has events");
        check (seq.totalBars > 0, "sequence has bars");
        check (seq.trackNames.size() == (size_t) kRoleCount, "sequence has 8 role tracks");

        bool allRolesUsed = true;

        for (int r = 0; r < kRoleCount; ++r)
        {
            bool used = false;

            for (const auto& e : seq.events)
                if (e.track == r)
                    used = true;

            if (! used)
                allRolesUsed = false;
        }

        check (allRolesUsed, "every role track receives notes");

        int compN = 0, bassN = 0, melN = 0;
        bool rangeOk = true;

        for (const auto& e : seq.events)
        {
            if (e.track == 0) ++compN;
            else if (e.track == 1) ++bassN;
            else if (e.track == 2) ++melN;

            if (e.midi < 12 || e.midi > 120)
                rangeOk = false;
        }

        check (compN > 0 && bassN > 0, "sequence includes comp and bass");
        check (melN > 0, "sequence includes melody");
        check (rangeOk, "all note events sit in a sane MIDI range");

        const std::string path = tempPath ("chordstudio_test.mid");
        check (writeMidiFile (seq, path), "MIDI file writes");

        std::ifstream in (path, std::ios::binary);
        char hdr[4] = { 0, 0, 0, 0 };
        in.read (hdr, 4);
        check (std::string (hdr, 4) == "MThd", "MIDI file has an MThd header");

        in.seekg (0, std::ios::end);
        check (in.tellg() > 200, "MIDI file has real content");

        std::remove (path.c_str());
    }

    // --- MPD226 mapping (measured preset #15 defaults) ---
    {
        MidiMapData map;
        check (map.padIndexForNote (36, 1) == 0, "pad A1 note 36 -> pad 0");
        check (map.padIndexForNote (51, 1) == 15, "pad A16 note 51 -> pad 15");
        check (map.padIndexForNote (99, 1) == 63, "pad D16 note 99 -> pad 63");
        check (map.padIndexForNote (35, 1) == -1, "unmapped note rejected");
        check (map.faderIndexForCc (20, 1) == 0, "fader CC20 -> fader 0");
        check (map.faderIndexForCc (23, 1) == 3, "fader CC23 -> fader 3");
        check (map.knobIndexForCc (9, 1) == 1, "knob CC9 -> knob 1");
        check (map.knobIndexForCc (15, 1) == 3, "knob CC15 -> knob 3");
        check (map.switchIndexForCc (36, 1) == 0, "switch CC36 -> switch 0");
        check (map.transportIndexForCc (118, 1) == 0, "transport CC118 -> play");
        check (map.transportIndexForCc (117, 1) == 1, "transport CC117 -> stop");

        map.channelFilter = 16;
        check (map.padIndexForNote (36, 1) == -1, "channel filter rejects other channels");
        check (map.padIndexForNote (36, 16) == 0, "channel filter accepts matching channel");
        map.channelFilter = 0;

        map.padNotes[0] = 40;
        map.faderCc[0] = 55;
        MidiMapData restored;
        restored.fromText (map.toText());
        check (restored.padNotes[0] == 40, "pad remap survives serialization");
        check (restored.faderCc[0] == 55, "fader remap survives serialization");
        check (restored.knobCc[2] == 14, "untouched fields survive serialization");
    }

    // --- Critic + style lens ---
    {
        const auto critiqueComp = engine.generate (settings);
        const auto generic = critiqueComposition (critiqueComp);
        check (generic.score >= 0 && generic.score <= 100, "critique score is in range");
        check (! generic.summary.empty(), "critique has a summary");

        const auto lensed = applyStyleLens (generic, settings.writerId);
        check (lensed.score >= 0 && lensed.score <= 100, "style-lensed score is in range");

        // Synthetic: low-register collision + static harmony.
        GeneratedComposition synth;
        synth.settings.styleId = "steely";
        synth.settings.writerId = "steely_dan";

        GeneratedSection sec;
        sec.def.id = "t";
        sec.def.role = SectionRole::Verse;
        sec.def.lengthBars = 8;

        for (int i = 0; i < 5; ++i)
        {
            GeneratedChord gc;
            gc.bar = i + 1;
            gc.beat = 1;
            gc.roman = "I";
            gc.chord.rootPc = 0;
            gc.chord.spec = "maj7";
            gc.voicing.notes = { 41, 45, 48 };
            gc.bass.midi = 40;               // bass 40, comp low 41 -> collision
            sec.chords.push_back (gc);
            synth.flat.push_back (gc);
        }

        synth.sections.push_back (sec);

        const auto sc = critiqueComposition (synth);

        bool collision = false, stasis = false;

        for (const auto& f : sc.findings)
        {
            if (f.category == "register_collision") collision = true;
            if (f.category == "harmonic_stasis") stasis = true;
        }

        check (collision, "critic flags low-register collision");
        check (stasis, "critic flags harmonic stasis");

        const auto excused = applyStyleLens (sc, "mayfield");   // breakdownToGroove
        check (excused.contradictionsFound > 0, "style lens excuses a breakdown writer's stasis");
        check (excused.score >= sc.score, "style lens does not lower the score");

        bool anyExcused = false;

        for (const auto& f : excused.findings)
            if (f.category == "harmonic_stasis" && f.styleExcused)
                anyExcused = true;

        check (anyExcused, "stasis finding is marked style-excused for a breakdown writer");
    }

    // --- External scale CSV import ---
    {
        const std::string csvPath = tempPath ("chordstudio_scales_test.csv");

        {
            std::ofstream out (csvPath);
            out << "# test\nzzz-test-scale,Test Scale,0;2;3;5;7;10\n";
        }

        const int added = loadScalesFromCsv (csvPath);
        check (added == 1, "CSV import adds one scale");
        check (findScale ("zzz-test-scale") != nullptr, "imported scale is findable by id");
        check (scaleIntervalsOrMajor ("zzz-test-scale").size() == 6, "imported intervals parse");
        check (loadScalesFromCsv (csvPath) == 0, "re-importing the same scale is a no-op");

        std::remove (csvPath.c_str());
    }

    // --- Scale reference resolution + root note parsing ---
    // .progression stores MPC display strings ("Natural Minor", "A#"); the
    // importer resolves them to a canonical id / pitch class.
    {
        check (resolveScaleId ("minor") == "minor", "exact scale id resolves to itself");
        check (resolveScaleId ("Natural Minor") == "minor", "MPC 'Natural Minor' resolves");
        check (resolveScaleId ("natural minor") == "minor", "scale name match is case-insensitive");
        check (resolveScaleId ("Pentatonic Minor") == "minorPentatonic",
               "MPC 'Pentatonic Minor' resolves");
        check (resolveScaleId ("Major (Ionian)") == "major", "built-in display name resolves");
        check (resolveScaleId ("Chromatic") == "chromatic", "MPC 'Chromatic' resolves");
        check (resolveScaleId ("Rock/Blues") == "mixoBlues", "MPC 'Rock/Blues' alias resolves");
        check (resolveScaleId ("not-a-scale").empty(), "unknown scale reference resolves to empty");
        check (resolveScaleId ("").empty(), "empty scale reference resolves to empty");

        check (noteNameToPitchClass ("C") == 0, "C -> pitch class 0");
        check (noteNameToPitchClass ("A#") == 10, "A# -> pitch class 10");
        check (noteNameToPitchClass ("Bb") == 10, "Bb -> pitch class 10");
        check (noteNameToPitchClass ("Db") == 1, "Db -> pitch class 1");
        check (noteNameToPitchClass ("Ab-Maj") == 8, "MPC 'Ab-Maj' root parses");
        check (noteNameToPitchClass ("H") == -1, "invalid note name -> -1");
    }

    // --- External style / writer CSV import ---
    // Same contract as the scale importer: additive, idempotent, and a row the
    // engine could not use is rejected rather than half-applied.
    {
        const std::string stylePath = tempPath ("chordstudio_styles_test.csv");

        {
            std::ofstream out (stylePath);
            out << "# id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo\n";
            out << "zzz-test-style,Test Style,1.5,1.2,0.8,1.1,backdoor,drop3,0.07,88\n";
            out << "zzz-bad-cadence,Bad Cadence,1,1,1,1,nonsense,close,0,90\n";
            out << "zzz-bad-voicing,Bad Voicing,1,1,1,1,plagal,nonsense,0,90\n";
            out << "zzz-short-row,Too Few Fields,1,1\n";
        }

        const int addedStyles = loadStyleProfilesFromCsv (stylePath);
        check (addedStyles == 1, "style CSV adds only the well-formed row");
        check (loadStyleProfilesFromCsv (stylePath) == 0, "re-importing the same style is a no-op");
        check (findStyleProfile ("zzz-bad-cadence") == nullptr, "a bad cadence name is rejected");
        check (findStyleProfile ("zzz-bad-voicing") == nullptr, "a bad voicing name is rejected");

        if (const auto* imported = findStyleProfile ("zzz-test-style"))
        {
            check (imported->name == "Test Style", "imported style keeps its name");
            check (imported->preferredCadence == Cadence::Backdoor, "imported cadence parses");
            check (imported->defaultVoicing == VoicingStyle::Drop3, "imported voicing parses");
            check (imported->defaultTempo == 88, "imported tempo parses");
            check (std::abs (imported->favorsSecondaryDominants - 1.5) < 1e-9, "imported weights parse");
        }
        else
        {
            check (false, "imported style is findable by id");
        }

        // An imported style has to actually drive generation, not just exist.
        {
            EngineSettings imported;
            imported.keyPc = 0;
            imported.scale = "major";
            imported.styleId = "zzz-test-style";
            imported.writerId = "isley";
            imported.complexity = 3;
            imported.seed = 7;

            const auto styleComp = engine.generate (imported);
            check (! styleComp.flat.empty(), "an imported style generates a composition");
        }

        std::remove (stylePath.c_str());

        const std::string writerPath = tempPath ("chordstudio_writers_test.csv");

        {
            std::ofstream out (writerPath);
            out << "# id,name,form,styleId,flags,sectionLengths\n";
            out << "zzz-test-writer,Test Writer,Neo-Soul,jazz,keyChangeOnBridge;extendedVampOutro,";
            out << "Intro=4;Verse=8;Chorus=8;Outro Vamp=16\n";
            out << "zzz-bad-form,Bad Form,Not A Form,jazz,,Verse=8\n";
            out << "zzz-no-sections,No Sections,Ballad,jazz,,\n";
        }

        const int addedWriters = loadWriterProfilesFromCsv (writerPath);
        check (addedWriters == 1, "writer CSV adds only the well-formed row");
        check (loadWriterProfilesFromCsv (writerPath) == 0, "re-importing the same writer is a no-op");
        check (findWriter ("zzz-bad-form") == nullptr, "an unknown form name is rejected");
        check (findWriter ("zzz-no-sections") == nullptr, "a writer with no section lengths is rejected");

        if (const auto* writer = findWriter ("zzz-test-writer"))
        {
            check (writer->form == FormArchetype::NeoSoulForm, "imported form parses");
            check (writer->keyChangeOnBridge, "listed flags are applied");
            check (writer->extendedVampOutro, "several flags can be listed");
            check (! writer->meterShifts, "unlisted flags stay off");
            check (writer->sectionLengthBars.count (SectionRole::VampOut) == 1,
                   "a multi-word role name parses");
            check (writer->sectionLengthBars.at (SectionRole::VampOut) == 16,
                   "section lengths parse");
        }
        else
        {
            check (false, "imported writer is findable by id");
        }

        {
            EngineSettings imported;
            imported.keyPc = 0;
            imported.scale = "major";
            imported.styleId = "jazz";
            imported.writerId = "zzz-test-writer";
            imported.complexity = 2;
            imported.seed = 11;

            const auto writerComp = engine.generate (imported);
            check (! writerComp.sections.empty(), "an imported writer frames a song");
        }

        std::remove (writerPath.c_str());
    }

    // --- Reharmonization strategy ---
    {
        EngineSettings base = settings;
        base.reharmStrategy = 0;
        const auto plain = engine.generate (base);

        EngineSettings tri = settings;
        tri.reharmStrategy = (int) ReharmStrategy::TritoneSub;
        const auto rehar = engine.generate (tri);

        check (rehar.flat.size() == plain.flat.size(), "tritone reharm preserves chord count");

        bool hasSub = false;

        for (const auto& c : rehar.flat)
            if (c.roman.rfind ("sub(", 0) == 0)
                hasSub = true;

        check (hasSub, "tritone reharm introduces tritone subs");
    }

    // --- Randomizer ---
    {
        EngineSettings base;
        base.keyPc = 5;
        base.scale = "major";
        base.styleId = "steely";
        base.writerId = "steely_dan";
        base.complexity = 2;
        base.reharmStrategy = 0;
        base.tempo = 88;

        RandomizeLocks allLocked;
        allLocked.key = true;
        allLocked.scale = true;
        allLocked.style = true;
        allLocked.writer = true;
        allLocked.complexity = true;
        allLocked.reharm = true;
        allLocked.tempo = true;
        allLocked.form = true;

        const auto kept = randomizeSettings (base, allLocked, 99u);
        check (kept.keyPc == base.keyPc && kept.scale == base.scale,
               "randomizer honors key/scale locks");
        check (kept.styleId == base.styleId && kept.writerId == base.writerId,
               "randomizer honors style/writer locks");
        check (kept.complexity == base.complexity && kept.reharmStrategy == base.reharmStrategy,
               "randomizer honors complexity/reharm locks");
        check (kept.tempo == base.tempo && kept.sections == base.sections
                   && kept.barsPerSection == base.barsPerSection,
               "randomizer honors tempo/form locks");

        RandomizeLocks none;
        bool valid = true;

        for (unsigned seed = 1; seed <= 40; ++seed)
        {
            const auto rolled = randomizeSettings (base, none, seed);

            if (rolled.keyPc < 0 || rolled.keyPc > 11) valid = false;
            if (findScale (rolled.scale) == nullptr) valid = false;
            if (findStyleProfile (rolled.styleId) == nullptr) valid = false;
            if (findWriter (rolled.writerId) == nullptr) valid = false;
            if (rolled.complexity < 1 || rolled.complexity > 3) valid = false;
            if (rolled.tempo < 60 || rolled.tempo > 170) valid = false;
            if (rolled.sections < 0 || rolled.barsPerSection < 0) valid = false;
        }

        check (valid, "randomizer always produces valid, findable settings");

        const auto a = randomizeSettings (base, none, 1234u);
        const auto b = randomizeSettings (base, none, 1234u);
        check (a.keyPc == b.keyPc && a.scale == b.scale && a.styleId == b.styleId
                   && a.writerId == b.writerId && a.complexity == b.complexity
                   && a.reharmStrategy == b.reharmStrategy && a.tempo == b.tempo
                   && a.sections == b.sections && a.barsPerSection == b.barsPerSection,
               "same randomizer seed reproduces the same settings");

        EngineSettings rolled = randomizeSettings (base, none, 777u);
        rolled.seed = 777u;
        check (! engine.generate (rolled).flat.empty(),
               "randomized settings generate a composition");
    }

    // --- BS.1770 integrated loudness ---
    {
        const double fs = 48000.0;
        const int n = (int) (fs * 3.0);
        const double amp = 0.1;
        std::vector<float> left ((size_t) n), right ((size_t) n);

        for (int i = 0; i < n; ++i)
        {
            const double s = amp * std::sin (2.0 * 3.14159265358979323846 * 1000.0
                                                 * (double) i / fs);
            left[(size_t) i] = (float) s;
            right[(size_t) i] = (float) s;
        }

        const float* stereo[2] = { left.data(), right.data() };
        const double stereoLufs = measureIntegratedLufs (stereo, 2, n, fs);
        std::printf ("  1 kHz sine @ -20 dBFS stereo = %.3f LUFS\n", stereoLufs);

        // The K-weighting high-shelf contributes ~+0.647 dB at 1 kHz (verified
        // from the BS.1770 coefficients), so a -20 dBFS peak stereo sine lands
        // near -20.04 LUFS rather than the naive -20.69.
        check (std::fabs (stereoLufs - (-20.044)) < 0.15,
               "1 kHz stereo sine at -20 dBFS reads about -20.04 LUFS");

        const float* mono[1] = { left.data() };
        const double monoLufs = measureIntegratedLufs (mono, 1, n, fs);
        check (std::fabs (monoLufs - (stereoLufs - 3.01)) < 0.15,
               "mono reads ~3 LU below the same signal in stereo");

        for (int i = 0; i < n; ++i)
        {
            left[(size_t) i] *= 2.0f;
            right[(size_t) i] *= 2.0f;
        }

        const double louder = measureIntegratedLufs (stereo, 2, n, fs);
        check (std::fabs ((louder - stereoLufs) - 6.02) < 0.15,
               "doubling amplitude adds ~6 dB of loudness");

        std::vector<float> silence ((size_t) n, 0.0f);
        const float* quiet[2] = { silence.data(), silence.data() };
        check (! std::isfinite (measureIntegratedLufs (quiet, 2, n, fs)),
               "silence reads as -infinity LUFS");
    }

    // --- Eyes-on samples ---
    printProgression ("Steely Dan / C / complexity 3", comp);

    {
        EngineSettings s;
        s.styleId = "isley";
        s.writerId = "isley";
        s.seed = 7;
        printProgression ("Isley ballad / C", engine.generate (s));
    }

    {
        EngineSettings s;
        s.styleId = "dangelo";
        s.writerId = "dangelo";
        s.seed = 9;
        printProgression ("D'Angelo / C", engine.generate (s));
    }

    {
        EngineSettings s;
        s.styleId = "blaxploitation";
        s.writerId = "mayfield";
        s.seed = 11;
        s.scale = "minor";
        printProgression ("Mayfield blaxploitation / C", engine.generate (s));
    }

    {
        // Blending: continuous "favors" averages by weight; the result must be
        // distinct from either pure sensibility.
        const auto steely = resolveStyle ("steely", {});
        const auto gospel = resolveStyle ("gospel", {});
        const auto blended = blendStyles ({ { "steely", 1.0 }, { "gospel", 1.0 } });

        check (std::fabs (blended.favorsBorrowed
                              - (steely.favorsBorrowed + gospel.favorsBorrowed) / 2.0) < 1e-9,
               "blendStyles averages favorsBorrowed by weight");

        check (std::fabs (blended.favorsTritoneSubs
                              - (steely.favorsTritoneSubs + gospel.favorsTritoneSubs) / 2.0) < 1e-9,
               "blendStyles averages favorsTritoneSubs by weight");

        check (std::fabs (blended.swing - (steely.swing + gospel.swing) / 2.0) < 1e-9,
               "blendStyles averages swing by weight");

        check (std::fabs (blended.favorsSecondaryDominants - steely.favorsSecondaryDominants) > 1e-9
                   || std::fabs (blended.favorsSecondaryDominants - gospel.favorsSecondaryDominants) > 1e-9,
               "blend is not identical to either pure sensibility");

        // A single weight reproduces that sensibility exactly.
        const auto solo = blendStyles ({ { "steely", 1.0 } });
        check (std::fabs (solo.favorsBorrowed - steely.favorsBorrowed) < 1e-9,
               "a single weight reproduces the pure sensibility");
        check (std::fabs (solo.favorsPlaning - steely.favorsPlaning) < 1e-9,
               "blend carries the planing weight");
        check (std::fabs (solo.favorsStaticVamp - steely.favorsStaticVamp) < 1e-9,
               "blend carries the static-vamp weight");
    }

    {
        // Planing: same-family chromatic slides scale with favorsPlaning.
        ChordNode from, to;
        from.roman = "X7"; from.rootOffset = 0; from.quality = "7";
        from.fn = HarmonicFunction::Tonic;
        to.roman = "Y7"; to.rootOffset = 1; to.quality = "7";
        to.fn = HarmonicFunction::Dominant;

        StyleProfile hi, lo;
        hi.favorsPlaning = 2.0;
        lo.favorsPlaning = 0.5;

        const double wHi = scoreTransition (from, to, hi);
        const double wLo = scoreTransition (from, to, lo);
        check (wHi > wLo, "a planing slide scores higher for a planing voice");
        check (std::fabs (wHi / wLo - 4.0) < 1e-9,
               "the planing multiplier applies exactly once");

        // Non-planing moves (different family, wide step) ignore the knob.
        ChordNode far = to;
        far.rootOffset = 5;
        far.quality = "m7";
        check (std::fabs (scoreTransition (from, far, hi) - scoreTransition (from, far, lo)) < 1e-9,
               "unrelated moves ignore favorsPlaning");

        // Static vamp: repeating the same roman scales with favorsStaticVamp.
        StyleProfile still, restless;
        still.favorsStaticVamp = 2.0;
        restless.favorsStaticVamp = 1.0;
        check (scoreTransition (from, from, still) > scoreTransition (from, from, restless),
               "a vamp voice repeats more readily");
    }

    {
        // CSV: 12-field rows parse the new weights; 10-field rows default to 1.0.
        const std::string csvPath = tempPath ("chordstudio_planing_test.csv");
        {
            std::ofstream out (csvPath);
            out << "# id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo,planing,staticVamp\n";
            out << "zzz-planing,Planing Voice,1,1,1,1,plagal,close,0,90,1.7,1.6\n";
            out << "zzz-legacy,Legacy Voice,1,1,1,1,plagal,close,0,90\n";
        }

        check (loadStyleProfilesFromCsv (csvPath) == 2, "both planing rows load");
        if (const auto* p = findStyleProfile ("zzz-planing"))
        {
            check (std::fabs (p->favorsPlaning - 1.7) < 1e-9, "planing weight parses");
            check (std::fabs (p->favorsStaticVamp - 1.6) < 1e-9, "static-vamp weight parses");
        }
        else
        {
            check (false, "planing style is findable");
        }
        if (const auto* p = findStyleProfile ("zzz-legacy"))
        {
            check (std::fabs (p->favorsPlaning - 1.0) < 1e-9, "missing planing defaults to 1.0");
            check (std::fabs (p->favorsStaticVamp - 1.0) < 1e-9, "missing static-vamp defaults to 1.0");
        }
        else
        {
            check (false, "legacy style is findable");
        }
        std::remove (csvPath.c_str());
    }

    {
        // Mu-major is a real node on I and IV once complexity allows sevenths.
        check (findNode ("Imu") != nullptr, "Imu exists");
        check (findNode ("IVmu") != nullptr, "IVmu exists");

        bool muInTriads = false, muInSevenths = false;

        for (const auto* n : nodesForComplexity (1))
            if (n->roman == "Imu")
                muInTriads = true;

        for (const auto* n : nodesForComplexity (2))
            if (n->roman == "Imu")
                muInSevenths = true;

        check (! muInTriads, "mu is not a triad-level chord");
        check (muInSevenths, "mu arrives with sevenths");
    }

    {
        // Turnaround: sections of 6+ chords close with a style-flavored pair
        // feeding the cadence. The Mack seed's turnaround is ii7/V7.
        EngineSettings s;
        s.keyPc = 0;
        s.scale = "major";
        s.styleId = "soul";
        s.writerId = "isley";
        s.complexity = 2;
        s.archetypeId = "mack-theme";
        s.seed = 42;

        const auto seeded = engine.generate (s);
        check (! seeded.sections.empty(), "archetype-seeded composition exists");

        // Turnaround zone self-consistency (R1/R2): a chromatic chord before
        // the zone resolves into it; a chromatic zone opener resolves out.
        {
            const auto majorNodes = nodeSetForScale ("major");
            bool zoneOk = true;

            auto owedTarget = [&majorNodes] (const std::string& roman) -> std::string
            {
                const auto* n = findNodeIn (majorNodes, roman);

                if (n == nullptr)
                    return {};

                if (! (n->isSecondaryDominant || roman.rfind ("sub(", 0) == 0))
                    return {};

                const auto* t = resolveTarget (*n, majorNodes);
                return t != nullptr ? t->roman : std::string();
            };

            for (const auto& sec : seeded.sections)
            {
                if (sec.chords.size() < 6)
                    continue;

                const auto& ch = sec.chords;
                const std::string pre = ch[ch.size() - 5].roman;
                const std::string a = ch[ch.size() - 4].roman;
                const std::string b = ch[ch.size() - 3].roman;

                const std::string owedIn = owedTarget (pre);

                if (! owedIn.empty() && a != owedIn)
                    zoneOk = false;

                const std::string owedOut = owedTarget (a);

                if (! owedOut.empty() && b != owedOut)
                    zoneOk = false;
            }

            check (zoneOk, "turnaround zone honors pending resolutions");
        }

        // Archetype seed: sections open on the loop's first chord.
        bool sawSeed = false;

        for (const auto& sec : seeded.sections)
            if (! sec.chords.empty() && sec.chords.front().roman == "Imaj9")
                sawSeed = true;

        check (sawSeed, "sections open on the archetype seed");

        // Motivic recall: choruses restate the verse hook.
        std::string hookA, hookB;
        bool haveHook = false, recallHolds = true, sawChorus = false;

        for (const auto& sec : seeded.sections)
        {
            if (sec.def.role == SectionRole::Verse && sec.chords.size() >= 2 && ! haveHook)
            {
                hookA = sec.chords[0].roman;
                hookB = sec.chords[1].roman;
                haveHook = true;
            }
            else if (sec.def.role == SectionRole::Chorus && haveHook && sec.chords.size() >= 2)
            {
                sawChorus = true;

                if (sec.chords[0].roman != hookA || sec.chords[1].roman != hookB)
                    recallHolds = false;
            }
        }

        check (sawChorus, "form has a chorus after a verse");
        check (recallHolds, "choruses restate the verse hook");
    }

    {
        // Facet robustness: chromatic obligations hold with archetype and
        // personas active across writers and seeds.
        const auto majorNodes = nodeSetForScale ("major");
        bool ok = true;
        std::string witness;

        for (const char* writerId : { "steely_dan", "isley", "dangelo" })
        {
            for (int seed = 1; seed <= 6 && ok; ++seed)
            {
                EngineSettings s;
                s.writerId = writerId;
                s.styleId = "dangelo";
                s.complexity = 3;
                s.seed = (unsigned) seed;
                s.archetypeId = "world-loop";
                s.keysPersonaId = "smoked-glass";
                s.bassPersonaId = "counterpoint-pocket";
                s.guitarPersonaId = "wah-pocket";

                const auto c = engine.generate (s);

                for (const auto& sec : c.sections)
                {
                    const auto& ch = sec.chords;

                    for (size_t i = 0; i < ch.size(); ++i)
                    {
                        const auto* node = findNodeIn (majorNodes, ch[i].roman);

                        if (node == nullptr)
                            continue;

                        const bool chromatic = node->isSecondaryDominant
                                            || ch[i].roman.rfind ("sub(", 0) == 0;

                        if (! chromatic)
                            continue;

                        const auto* target = resolveTarget (*node, majorNodes);

                        if (target == nullptr)
                            continue;

                        size_t j = i + 1;

                        while (j < ch.size() && ch[j].roman == ch[i].roman)
                            ++j;

                        if (j >= ch.size() || j + 2 >= ch.size())
                            continue;

                        if (ch[j].roman != target->roman)
                        {
                            ok = false;
                            witness = ch[i].roman + " -> " + ch[j].roman
                                    + " (expected " + target->roman + ")";
                            break;
                        }
                    }

                    if (! ok)
                        break;
                }
            }
        }

        check (ok, "facets keep chromatic resolutions intact"
                       + (ok ? std::string() : " [" + witness + "]"));
    }

    {
        // Persona registries load and bass motions behave.
        check (findPersona ("counterpoint-pocket") != nullptr, "bass persona resolves");
        check (findPersona ("smoked-glass") != nullptr, "keys persona resolves");
        check (findArchetype ("world-loop") != nullptr, "archetype resolves");

        const auto pedal = generateBassNoteWithMotion (0, 7, true, BassMotion::Pedal);
        check (pedal.midi == midiForPitchClass (0, 2), "pedal bass holds the root");

        const auto walk = generateBassNoteWithMotion (0, 7, true, BassMotion::Walk);
        check (walk.midi == midiForPitchClass (0, 2), "walk bass keeps the root on the downbeat");
        check (walk.pickup == midiForPitchClass (7, 2) - 1, "walk bass approaches chromatically as a pickup");

        const std::string personaPath = tempPath ("chordstudio_personas_test.csv");
        {
            std::ofstream out (personaPath);
            out << "# id,name,instrument,voicing,swing,tempoFeel,density,note,motion\n";
            out << "zzz-keys,Test Keys,keys,drop2,0.05,pocket,medium,test keys,pocket\n";
            out << "zzz-bad,Bas Voicing,bass,nonsense,0,pocket,medium,bad,pocket\n";
        }
        check (loadPersonasFromCsv (personaPath) == 1, "persona CSV adds the valid row");
        check (loadPersonasFromCsv (personaPath) == 0, "persona re-import is a no-op");
        std::remove (personaPath.c_str());

        const std::string archPath = tempPath ("chordstudio_archetypes_test.csv");
        {
            std::ofstream out (archPath);
            out << "# id,name,romans,turnaround,feel\n";
            out << "zzz-arch,Test Arch,Imaj7;vi7,V7-I,groove\n";
            out << "zzz-empty,Empty Arch,,V7-I,groove\n";
        }
        check (loadArchetypesFromCsv (archPath) == 1, "archetype CSV adds the valid row");
        check (findArchetype ("zzz-arch") != nullptr, "imported archetype resolves");
        std::remove (archPath.c_str());
    }

    {
        // Vamp-lock: a high-staticVamp style is allowed to repeat the same
        // roman in a row (single-chord vamps), where a normal style never can.
        const std::string vampPath = tempPath ("chordstudio_vamp_test.csv");
        {
            std::ofstream out (vampPath);
            out << "# id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo,planing,staticVamp\n";
            out << "zzz-vamp,Vamp Style,0.3,0.3,0.8,0.7,plagal,close,0.05,90,0.6,2.0\n";
            out << "zzz-walk,Walk Style,0.3,0.3,0.8,0.7,plagal,close,0.05,90,0.6,1.0\n";
        }
        check (loadStyleProfilesFromCsv (vampPath) == 2, "vamp styles load");

        auto countRepeats = [&engine] (const std::string& styleId)
        {
            std::size_t repeats = 0;

            for (unsigned seed = 1; seed <= 40; ++seed)
            {
                EngineSettings s;
                s.styleId = styleId;
                s.writerId = "isley";
                s.complexity = 2;
                s.seed = seed;

                const auto comp = engine.generate (s);

                for (const auto& sec : comp.sections)
                    for (std::size_t i = 1; i < sec.chords.size(); ++i)
                        if (sec.chords[i].roman == sec.chords[i - 1].roman)
                            ++repeats;
            }

            return repeats;
        };

        const std::size_t vampRepeats = countRepeats ("zzz-vamp");
        const std::size_t walkRepeats = countRepeats ("zzz-walk");

        check (vampRepeats > walkRepeats, "a vamp style repeats chords far more than a walk style");
        check (vampRepeats > 0, "vamp style actually sits on chords");
        std::remove (vampPath.c_str());
    }

    {
        // Persona density is audible: sparse keys voice with fewer notes than
        // dense keys on the same seed, at the same voicing style.
        auto averageVoiceSize = [&engine] (const std::string& personaId)
        {
            EngineSettings s;
            s.styleId = "jazz";
            s.writerId = "steely_dan";
            s.complexity = 3;
            s.keysPersonaId = personaId;
            s.seed = 77;

            const auto comp = engine.generate (s);
            double sum = 0.0;
            std::size_t n = 0;

            for (const auto& gc : comp.flat)
            {
                sum += (double) gc.voicing.notes.size();
                ++n;
            }

            return n > 0 ? sum / (double) n : 0.0;
        };

        const double sparse = averageVoiceSize ("ink-minimal");
        const double dense = averageVoiceSize ("smoked-glass");
        check (sparse > 0.0 && dense > 0.0, "persona voicings render");
        check (sparse <= dense, "sparse personas voice with no more notes than dense ones");
    }

    {
        // Exclusions: a banned device never appears in the walk, the seed or
        // the turnaround, across many seeds.
        EngineSettings s;
        s.styleId = "jazz";
        s.writerId = "steely_dan";
        s.complexity = 3;
        s.excludePatterns = { "sub(" };

        const auto banned = engine.generate (s);
        bool sawBanned = false;

        for (const auto& sec : banned.sections)
            for (const auto& gc : sec.chords)
                if (gc.roman.rfind ("sub(", 0) == 0)
                    sawBanned = true;

        check (! sawBanned, "a banned device never appears in the output");

        // With "sub(" banned, tritone-rich jazz output uses none; without the
        // ban, some seed produces subs (the style favours them strongly).
        EngineSettings clean = s;
        clean.excludePatterns.clear();
        std::size_t tritoneSeeds = 0;

        for (unsigned seed = 1; seed <= 8; ++seed)
        {
            clean.seed = seed;
            const auto compClean = engine.generate (clean);

            for (const auto& sec : compClean.sections)
                for (const auto& gc : sec.chords)
                    if (gc.roman.rfind ("sub(", 0) == 0)
                    {
                        ++tritoneSeeds;
                        goto nextSeed;
                    }

            nextSeed:;
        }

        check (tritoneSeeds > 0, "a tritone style uses subs when not excluded");
    }

    {
        // Exclusions win everywhere: the walk, the cadence and reharm overlays
        // must never resurrect a banned device.
        EngineSettings s;
        s.styleId = "jazz";
        s.writerId = "steely_dan";
        s.complexity = 3;
        s.excludePatterns = { "sub(", "maj7", "bVII" };
        s.reharmStrategy = (int) ReharmStrategy::TritoneSub;   // would reintroduce sub()
        s.seed = 5;

        const auto excluded = engine.generate (s);
        bool sawBanned = false;
        std::string witness;

        for (const auto& sec : excluded.sections)
            for (const auto& gc : sec.chords)
                for (const auto& pat : s.excludePatterns)
                    if (gc.roman.find (pat) != std::string::npos)
                    {
                        sawBanned = true;
                        witness = gc.roman;
                    }

        check (! sawBanned, "exclusions hold across walk, cadence and reharm"
                   + (sawBanned ? std::string (" [" + witness + "]") : std::string()));
    }

    {
        // Gospel library: the vamp-driven rows load, and a vamp row actually
        // sits on the vamp (the tradition's signature device). The a cappella
        // sextet row is checked for dense, extension-rich voicings.
        const std::string gStyles = tempPath ("chordstudio_gospel_styles.csv");
        {
            std::ofstream out (gStyles);
            out << "# id,name,sd,ts,borrowed,ext,cadence,voicing,swing,tempo,planing,staticVamp\n";
            out << "zzz-vamp-choir,Vamp Choir,0.9,0.6,1.3,1.1,plagal,close,0.03,84,0.7,1.8\n";
            out << "zzz-sextet,Sextet Voices,1.5,1.6,1.2,1.9,authentic,rootless,0.10,108,1.3,1.0\n";
        }
        check (loadStyleProfilesFromCsv (gStyles) == 2, "gospel style rows load");

        const std::string gArch = tempPath ("chordstudio_gospel_arch.csv");
        {
            std::ofstream out (gArch);
            out << "# id,name,romans,turnaround,feel\n";
            out << "zzz-gospel-vamp,Gospel Vamp,I;IV,I-IV-I,groove\n";
        }
        check (loadArchetypesFromCsv (gArch) == 1, "gospel archetype loads");

        std::size_t vampRepeats = 0;

        for (unsigned seed = 1; seed <= 10; ++seed)
        {
            EngineSettings g;
            g.styleId = "zzz-vamp-choir";
            g.writerId = "isley";
            g.complexity = 2;
            g.archetypeId = "zzz-gospel-vamp";
            g.seed = seed;

            const auto vamp = engine.generate (g);
            check (! vamp.flat.empty(), "gospel vamp composition generates");

            for (const auto& sec : vamp.sections)
                for (std::size_t i = 1; i < sec.chords.size(); ++i)
                    if (sec.chords[i].roman == sec.chords[i - 1].roman)
                        ++vampRepeats;
        }

        check (vampRepeats > 0, "gospel vamp row sits on chords");

        // Sextet row: extension-rich (9/11/13) output.
        EngineSettings sx;
        sx.styleId = "zzz-sextet";
        sx.writerId = "isley";
        sx.complexity = 3;
        sx.seed = 4;

        const auto sextet = engine.generate (sx);
        std::size_t extended = 0;

        for (const auto& gc : sextet.flat)
            if (gc.roman.find ('9') != std::string::npos
                || gc.roman.find ("11") != std::string::npos
                || gc.roman.find ("13") != std::string::npos)
                ++extended;

        check (extended > 0, "sextet row voices with extensions");

        std::remove (gStyles.c_str());
        std::remove (gArch.c_str());
    }

    {
        // Legal rename: no artist-derived name is a live id any more, but the
        // old ids still resolve through the alias map so old projects load.
        const std::pair<const char*, const char*> styleAliases[] = {
            { "isley", "velvet-ballad" },
            { "steely", "polished-jazzpop" },
            { "dangelo", "behind-beat-neosoul" },
            { "ahmadJamal", "sparse-souljazz" },
            { "winbush", "silk-storm" },
            { "sylvers", "kin-harmony-early" },
            { "blaxploitation", "street-cinema" },
        };

        for (const auto& a : styleAliases)
        {
            const auto* legacy = findStyleProfile (a.first);
            check (legacy != nullptr && legacy->id == a.second,
                   std::string ("legacy style id ") + a.first + " resolves to " + a.second);
        }

        const std::pair<const char*, const char*> writerAliases[] = {
            { "bacharach", "angular-pop" },
            { "sylvers", "family-dance" },
            { "mayfield", "message-soul" },
            { "sly_stone", "murk-funk" },
            { "steely_dan", "through-composed-studio" },
            { "dangelo", "neo-soul-vamp" },
            { "isley", "velvet-ballad-form" },
            { "winbush", "silk-storm-form" },
            { "ahmad_jamal", "sparse-jazz-form" },
            { "blaxploitation", "street-cinema-form" },
        };

        for (const auto& a : writerAliases)
        {
            const auto* legacy = findWriter (a.first);
            check (legacy != nullptr && legacy->id == a.second,
                   std::string ("legacy writer id ") + a.first + " resolves to " + a.second);
        }

        // A writer's default styleId is a live canonical id.
        if (const auto* w = findWriter ("through-composed-studio"))
            check (findStyleProfile (w->styleId) != nullptr,
                   "writer default styleId resolves to a live style");
    }

    {
        // The generated composition must follow the blend, not a single style.
        // Compare across several seeds so the check is deterministic.
        const auto symbolsOf = [] (const GeneratedComposition& c)
        {
            std::string all;

            for (const auto& gc : c.flat)
                all += gc.chord.symbol() + " ";

            return all;
        };

        int differingSeeds = 0;
        GeneratedComposition lastMixed;
        bool haveMixed = false;

        for (unsigned seed = 1; seed <= 6; ++seed)
        {
            EngineSettings pure;
            pure.styleId = "steely";
            pure.writerId = "steely_dan";
            pure.seed = seed;

            EngineSettings mixed = pure;
            mixed.styleBlend = { { "steely", 1.0 }, { "gospel", 1.0 } };

            const auto pureComp = engine.generate (pure);
            const auto mixedComp = engine.generate (mixed);

            if (symbolsOf (pureComp) != symbolsOf (mixedComp))
                ++differingSeeds;

            lastMixed = mixedComp;
            haveMixed = true;
        }

        check (differingSeeds > 0,
               "a steely/gospel blend changes the progression vs pure steely");

        if (haveMixed)
            printProgression ("Blend: steely 50 / gospel 50 / C", lastMixed);
    }

    {
        // Groove macro: neutral is identity; extremes move rhythm parameters.
        ArrangementSettings base;
        const GrooveSettings neutral;
        const auto same = applyGroove (base, neutral);

        check (same.roles[3].rate == base.roles[3].rate, "neutral groove keeps subdivision rate");
        check (std::fabs (same.roles[1].gatePct - base.roles[1].gatePct) < 1e-6,
               "neutral groove keeps gate length");
        check (std::fabs (same.roles[2].strumMs - base.roles[2].strumMs) < 1e-6,
               "neutral groove keeps strum");

        GrooveSettings hot;
        hot.density = 1.0f;
        hot.sustain = 1.0f;
        hot.strum = 1.0f;
        const auto busy = applyGroove (base, hot);

        check (busy.roles[3].rate >= base.roles[3].rate, "higher density raises subdivision");
        check (busy.roles[1].gatePct > base.roles[1].gatePct, "higher sustain lengthens gate");
        check (busy.roles[2].strumMs > base.roles[2].strumMs, "strum adds roll");

        GrooveSettings sparse;
        sparse.density = 0.0f;
        sparse.sustain = 0.0f;
        const auto soft = applyGroove (base, sparse);

        check (soft.roles[3].rate <= base.roles[3].rate, "lower density lowers subdivision");
        check (soft.roles[1].gatePct < base.roles[1].gatePct, "lower sustain shortens gate");
    }

    {
        // --- Drum program model (MPC-shaped, 64 pads x 1 layer) ---
        const auto program = makeDefaultDrumProgram();

        check (defaultPadNote (0) == 37, "MPC default pad 1 -> note 37");
        check (defaultPadNote (1) == 36, "MPC default pad 2 -> note 36");
        check (defaultPadNote (3) == 82, "MPC default pad 4 -> note 82");
        check (defaultPadNote (16) == 54, "MPC default pad 17 (bank B) -> note 54");
        check (defaultPadNote (48) == 83, "MPC default pad 49 (bank D) -> note 83");

        check (drumBankOf (17) == 1 && drumPadInBank (17) == 1, "pad 18 is bank B slot 2");
        check (drumPadIndex (1, 1) == 17, "bank B slot 2 -> pad index 17");

        check (program.pads[30].outputChannel == 30 % kDrumChannelCount,
               "default routing pad -> channel index mod 24");

        check (drumVelocityFromFloat (0.0f) == 0, "velocity 0 -> 0");
        check (drumVelocityFromFloat (1.0f) == 127, "velocity 1 -> 127");
        check (drumVelocityFromFloat (0.5f) == 64, "velocity 0.5 -> 64");

        // Mute groups (MPC's choke groups).
        auto grouped = makeDefaultDrumProgram();
        grouped.pads[0].muteGroup = 1;
        grouped.pads[1].muteGroup = 1;
        grouped.pads[2].muteGroup = 2;

        check (drumMuteGroupChokes (grouped, 0, 1), "same non-zero mute group chokes");
        check (! drumMuteGroupChokes (grouped, 0, 2), "different mute group does not choke");
        check (! drumMuteGroupChokes (grouped, 0, 0), "a pad does not choke itself");
        check (! drumMuteGroupChokes (grouped, 0, 3), "group 0 never chokes");

        // Voice allocation.
        VoiceAllocator allocator;
        check (allocator.activeCount() == 0, "allocator starts empty");

        const int v0 = allocator.allocate (5);
        const int v1 = allocator.allocate (5);
        check (v0 != v1, "retrigger gets a second voice while one is free");
        check (allocator.padOf (v0) == 5 && allocator.padOf (v1) == 5, "allocated voices report their pad");
        check (allocator.activeCount() == 2, "two active voices after two hits");

        const int v2 = allocator.allocate (9);
        check (v2 != v0 && v2 != v1, "a different pad gets its own voice");

        for (int i = 3; i < VoiceAllocator::kMaxVoices; ++i)
            allocator.allocate (i);

        check (allocator.activeCount() == VoiceAllocator::kMaxVoices, "pool fills to capacity");

        const int stolen = allocator.allocate (7);
        check (allocator.isActive (stolen), "allocating past capacity steals a voice");
        check (allocator.activeCount() == VoiceAllocator::kMaxVoices, "stealing keeps the pool full");

        allocator.freeVoice (stolen);
        check (! allocator.isActive (stolen), "freed voice is inactive");
        check (allocator.allocate (7) == stolen, "freed voice is reused");
    }

        // --- Internal FM synth (ChordStudio CS-6 chip) ---
        {
            const auto init = fm::FMPatch::initPatch();
            check (init.algorithm() == fm::kNumAlgorithms - 1, "CS-6 init patch uses the parallel-carrier algorithm");
            check (init.op[0].outputLevel == 99, "CS-6 init patch operator 1 output level is 99");
            check (fm::operatorIsCarrier (init, 0) && fm::operatorIsCarrier (init, 5),
                   "the parallel algorithm makes every operator a carrier");

            // --- Patch field access + serialization round-trip ---
            fm::FMPatch authored;
            authored.setName ("MY SOUND");
            authored.algorithmIndex = 3;
            authored.op[2].coarse = 7;
            authored.op[2].fine = 25;
            authored.op[2].wave = 1;
            authored.op[2].level2 = 41;
            authored.lfoSpeed = 30;
            authored.lfoPitchDepth = 12;
            authored.pitchLevel[1] = 80;

            check (authored.intField ("op2.coarse") != nullptr
                       && *authored.intField ("op2.coarse") == 7,
                   "CS-6 patch resolves an operator field by path");
            check (authored.intField ("lfo.speed") != nullptr
                       && *authored.intField ("lfo.speed") == 30,
                   "CS-6 patch resolves a global field by path");
            check (authored.intField ("nope.bad") == nullptr, "unknown field paths resolve to null");

            int lo = 0, hi = 0;
            check (fm::FMPatch::fieldRange ("op2.detune", lo, hi) && lo == 0 && hi == 14,
                   "CS-6 field range reports detune bounds");

            const auto text = authored.serialize();
            fm::FMPatch roundTrip;
            check (fm::FMPatch::deserialize (text, roundTrip), "CS-6 patch serializes and deserializes");
            check (roundTrip.getName() == "MY SOUND", "CS-6 round-trip keeps the name");
            check (roundTrip.algorithmIndex == 3, "CS-6 round-trip keeps the algorithm");
            check (roundTrip.op[2].coarse == 7 && roundTrip.op[2].fine == 25, "CS-6 round-trip keeps operator tuning");
            check (roundTrip.op[2].wave == 1 && roundTrip.op[2].level2 == 41, "CS-6 round-trip keeps operator wave/level");
            check (roundTrip.lfoSpeed == 30 && roundTrip.lfoPitchDepth == 12, "CS-6 round-trip keeps LFO settings");
            check (roundTrip.pitchLevel[1] == 80, "CS-6 round-trip keeps pitch-envelope levels");
            check (! fm::FMPatch::deserialize ("garbage", roundTrip), "CS-6 deserialize reports bad text");
            check (! fm::FMPatch::deserialize ("", roundTrip), "CS-6 deserialize rejects empty text");
            check (! fm::FMPatch::deserialize ("v1 1 2 3", roundTrip), "CS-6 deserialize rejects a wrong version tag");
            check (! fm::FMPatch::deserialize ("v2 a b c |name", roundTrip), "CS-6 deserialize rejects non-numeric fields");
            check (! fm::FMPatch::deserialize (std::string (200000, '9'), roundTrip),
                   "CS-6 deserialize rejects oversized garbage without crashing");

            fm::FMPatch dirty;
            dirty.algorithmIndex = 99;
            dirty.op[0].coarse = 99;
            dirty.op[0].wave = 42;
            dirty.lfoWave = 77;
            dirty.sanitize();
            check (dirty.algorithmIndex == fm::kNumAlgorithms - 1 && dirty.op[0].coarse == 31
                       && dirty.op[0].wave == 3 && dirty.lfoWave == 5,
                   "sanitize clamps out-of-range fields");

            fm::FMSynth synth;
            synth.prepare (48000.0);
            synth.setPatch (fm::FMPatch::initPatch());

            std::vector<float> left (512, 0.0f), right (512, 0.0f);
            float* buffers[2] = { left.data(), right.data() };

            synth.render (buffers, 2, 512);
            float peakSilent = 0.0f;
            for (float s : left) peakSilent = std::max (peakSilent, std::abs (s));
            check (peakSilent < 1.0e-6f, "CS-6 synth is silent before any note");

            synth.noteOn (60, 1.0f);
            synth.render (buffers, 2, 512);
            float peakOn = 0.0f;
            for (float s : left) peakOn = std::max (peakOn, std::abs (s));
            check (peakOn > 1.0e-3f, "CS-6 synth produces audio after note-on");
            check (left == right, "CS-6 synth copies mono output to both channels");
            check (synth.isActive(), "CS-6 synth reports an active voice after note-on");

            synth.setPitchBend (0.5f);
            synth.setModWheel (0.7f);
            synth.render (buffers, 2, 512);
            check (true, "CS-6 pitch bend and mod wheel do not crash");

            synth.noteOff (60);
            for (int block = 0; block < 200; ++block)
                synth.render (buffers, 2, 512);

            float peakOff = 0.0f;
            for (float s : left) peakOff = std::max (peakOff, std::abs (s));
            check (peakOff < 1.0e-3f, "CS-6 synth decays to silence after note-off");
            check (! synth.isActive(), "CS-6 synth has no active voices after release");

            // Voice stealing past the 16-voice pool must not crash.
            fm::FMSynth poly;
            poly.prepare (44100.0);

            for (int n = 40; n < 40 + 24; ++n)
                poly.noteOn (n, 0.8f);

            poly.render (buffers, 2, 512);
            check (true, "CS-6 synth survives allocating past 16 voices");

            // --- CS-6 voice controls: pitch, aliasing, unison, spread, glide, volume ---
            {
                constexpr double sr = 48000.0;

                // Renders `seconds` of a held note; returns {left, right}.
                auto renderNote = [sr] (const fm::FMPatch& p, int note, double seconds, int channels = 2)
                {
                    auto s = std::make_unique<fm::FMSynth>();
                    s->prepare (sr);
                    s->setPatch (p);
                    s->noteOn (note, 0.8f);
                    const int n = (int) (seconds * sr);
                    std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);

                    for (int pos = 0; pos < n; pos += 256)
                    {
                        float* out[2] = { l.data() + pos, r.data() + pos };
                        s->render (out, channels, std::min (256, n - pos));
                    }

                    return std::make_pair (l, r);
                };

                // Frequency of a near-sinusoid from interpolated upward zero
                // crossings in [from, to).
                auto zeroCrossHz = [sr] (const std::vector<float>& x, size_t from, size_t to)
                {
                    double first = -1.0, last = -1.0;
                    int crossings = 0;

                    for (size_t i = std::max<size_t> (from, 1); i < to && i < x.size(); ++i)
                    {
                        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
                        {
                            const double t = (double) (i - 1) + x[i - 1] / (double) (x[i - 1] - x[i]);
                            if (first < 0.0) first = t;
                            last = t;
                            ++crossings;
                        }
                    }

                    return crossings > 1 ? (crossings - 1) * sr / (last - first) : 0.0;
                };

                auto cents = [] (double hz, double ref) { return 1200.0 * std::log2 (hz / ref); };
                auto midiHz = [] (int note) { return 440.0 * std::pow (2.0, (note - 69) / 12.0); };
                auto rms = [] (const std::vector<float>& x, size_t from, size_t to)
                {
                    double e = 0.0;
                    for (size_t i = from; i < to; ++i) e += (double) x[i] * x[i];
                    return std::sqrt (e / (double) std::max<size_t> (1, to - from));
                };

                // Pitch: in every algorithm, each carrier sounding alone (all
                // other operators muted, so nothing modulates it) lands within
                // 1 cent of equal temperament at C2, C4 and C6.
                double worstCents = 0.0;
                int carriersChecked = 0;

                for (int alg = 0; alg < fm::kNumAlgorithms; ++alg)
                {
                    for (int carrier = 0; carrier < fm::kNumOperators; ++carrier)
                    {
                        if (! fm::algorithmOpIsCarrier (alg, carrier))
                            continue;

                        fm::FMPatch p;
                        p.algorithmIndex = alg;

                        for (int op = 0; op < fm::kNumOperators; ++op)
                        {
                            auto& o = p.op[(size_t) op];
                            o.outputLevel = op == carrier ? 99 : 0;
                            o.coarse = 1; o.fine = 0; o.detune = 7; o.wave = 0;
                            o.level1 = o.level2 = o.level3 = 99;
                        }

                        ++carriersChecked;

                        for (int note : { 36, 60, 84 })
                        {
                            const auto [l, r] = renderNote (p, note, 0.4);
                            const double hz = zeroCrossHz (l, (size_t) (0.1 * sr), l.size());
                            worstCents = std::max (worstCents, std::abs (cents (hz, midiHz (note))));
                        }
                    }
                }

                check (carriersChecked > 16 && worstCents < 1.0,
                       ("CS-6 tuning: every carrier of all 16 algorithms within 1 cent at C2/C4/C6 (worst "
                        + std::to_string (worstCents) + ")").c_str());

                // Aliasing: a PolyBLEP saw carrier at A7 (3520 Hz). Energy away
                // from the harmonic series must stay 40 dB under the total.
                {
                    fm::FMPatch p;
                    p.op[0].wave = 1;
                    p.op[0].level1 = p.op[0].level2 = p.op[0].level3 = 99;
                    const auto [l, r] = renderNote (p, 105, 0.3);
                    const int n = 8192;
                    const size_t start = (size_t) (0.1 * sr);
                    const double f0 = midiHz (105);
                    double harmonic = 0.0, total = 0.0;

                    for (int k = 1; k < n / 2; ++k)
                    {
                        double re = 0.0, im = 0.0;
                        for (int i = 0; i < n; ++i)
                        {
                            const double w = 0.5 - 0.5 * std::cos (2.0 * 3.14159265358979 * i / (n - 1));
                            const double a = 2.0 * 3.14159265358979 * k * i / n;
                            re += w * l[start + (size_t) i] * std::cos (a);
                            im -= w * l[start + (size_t) i] * std::sin (a);
                        }
                        const double power = re * re + im * im;
                        const double hz = k * sr / n;
                        const double h = hz / f0;
                        total += power;
                        if (std::abs (h - std::round (h)) * f0 < 4.0 * sr / n && std::round (h) >= 1.0)
                            harmonic += power;
                    }

                    const double aliasDb = 10.0 * std::log10 (std::max (1.0e-30, total - harmonic) / total);
                    check (aliasDb < -40.0, ("CS-6 saw at A7: inharmonic (alias) energy under -40 dB ("
                                             + std::to_string (aliasDb) + " dB)").c_str());
                }

                // Volume: 0 is silent, 99 is +7.6 dB over the unity default of 80.
                {
                    fm::FMPatch p;
                    const auto [l80, r80] = renderNote (p, 60, 0.3);
                    p.volume = 99;
                    const auto [l99, r99] = renderNote (p, 60, 0.3);
                    p.volume = 0;
                    const auto [l0, r0] = renderNote (p, 60, 0.3);
                    const size_t a = (size_t) (0.1 * sr), b = l80.size();
                    const double gainDb = 20.0 * std::log10 (rms (l99, a, b) / rms (l80, a, b));
                    check (std::abs (gainDb - 7.6) < 0.3, ("CS-6 volume 99 is +7.6 dB over 80 (got "
                                                           + std::to_string (gainDb) + ")").c_str());
                    check (rms (l0, 0, l0.size()) < 1.0e-7, "CS-6 volume 0 is silent");
                }

                // Unison: a 3-voice stack keeps loudness within 3 dB of one
                // voice, actually detunes (the signals differ), and noteOff
                // releases every voice in the stack.
                {
                    fm::FMPatch p;
                    const auto [l1, r1] = renderNote (p, 60, 0.5);
                    p.unison = 3;
                    p.unisonDetune = 60;
                    const auto [l3, r3] = renderNote (p, 60, 0.5);
                    const size_t a = (size_t) (0.1 * sr), b = l1.size();
                    const double diffDb = 20.0 * std::log10 (rms (l3, a, b) / rms (l1, a, b));
                    check (std::abs (diffDb) < 3.0, ("CS-6 unison x3 stays within 3 dB of one voice ("
                                                     + std::to_string (diffDb) + " dB)").c_str());

                    double maxDiff = 0.0;
                    for (size_t i = a; i < b; ++i) maxDiff = std::max (maxDiff, (double) std::abs (l3[i] - l1[i]));
                    check (maxDiff > 1.0e-3, "CS-6 unison detune changes the signal");

                    auto s = std::make_unique<fm::FMSynth>();
                    s->prepare (sr);
                    s->setPatch (p);
                    std::vector<float> l (512), r (512);
                    float* out[2] = { l.data(), r.data() };
                    s->noteOn (60, 0.8f);
                    s->render (out, 2, 512);
                    s->noteOff (60);
                    for (int i = 0; i < 400; ++i) s->render (out, 2, 512);
                    check (! s->isActive(), "CS-6 noteOff releases the whole unison stack");

                    // Stacks of 4 on 9 keys (36 voices) steal without crashing.
                    p.unison = 4;
                    s->setPatch (p);
                    for (int k = 0; k < 9; ++k) s->noteOn (48 + k, 0.8f);
                    s->render (out, 2, 512);
                    bool finite = true;
                    for (float v : l) finite = finite && std::isfinite (v);
                    check (finite, "CS-6 unison x4 past the voice pool stays finite");
                }

                // Spread: with one voice per key, spread pans by key (a high
                // note leans right); spread 0 keeps both channels identical.
                {
                    fm::FMPatch p;
                    p.spread = 99;
                    const auto [l, r] = renderNote (p, 84, 0.3);
                    const size_t a = (size_t) (0.1 * sr), b = l.size();
                    check (rms (r, a, b) > 1.5 * rms (l, a, b), "CS-6 spread pans a high key to the right");

                    p.unison = 2;
                    p.spread = 99;
                    const auto [ul, ur] = renderNote (p, 60, 0.3);
                    double maxDiff = 0.0;
                    for (size_t i = a; i < b; ++i) maxDiff = std::max (maxDiff, (double) std::abs (ul[i] - ur[i]));
                    check (maxDiff > 1.0e-3, "CS-6 unison spread makes the channels differ");

                    const auto [ml, mr] = renderNote (p, 60, 0.3, 1);
                    check (rms (ml, a, b) > 1.0e-3, "CS-6 spread patch still renders to a mono output");
                }

                // Glide: C3 then C4 with glide on starts below C4 and arrives
                // within 2 cents of it; with glide off it starts on pitch.
                {
                    for (int glide : { 0, 40 })
                    {
                        fm::FMPatch p;
                        p.glide = glide;
                        p.op[0].level1 = p.op[0].level2 = p.op[0].level3 = 99;
                        auto s = std::make_unique<fm::FMSynth>();
                        s->prepare (sr);
                        s->setPatch (p);
                        std::vector<float> l (48000), r (48000);
                        float* out[2] = { l.data(), r.data() };
                        s->noteOn (48, 0.8f);
                        s->render (out, 2, 4800);
                        s->noteOff (48);
                        s->render (out, 2, 4800);
                        s->noteOn (60, 0.8f);

                        for (int pos = 0; pos < 48000; pos += 256)
                        {
                            float* o[2] = { l.data() + pos, r.data() + pos };
                            s->render (o, 2, std::min (256, 48000 - pos));
                        }

                        const double early = zeroCrossHz (l, 480, 2880);
                        const double late = zeroCrossHz (l, 38400, 48000);

                        if (glide == 0)
                            check (std::abs (cents (early, midiHz (60))) < 5.0, "CS-6 glide off: the new note starts on pitch");
                        else
                        {
                            check (cents (early, midiHz (60)) < -100.0, "CS-6 glide: the new note starts below its target");
                            check (std::abs (cents (late, midiHz (60))) < 2.0, "CS-6 glide: the note arrives on pitch");
                        }
                    }
                }

                // Serialization: the voice block round-trips, and a patch saved
                // before it existed loads with the defaults.
                {
                    fm::FMPatch p;
                    p.volume = 71; p.unison = 3; p.unisonDetune = 44; p.spread = 55; p.glide = 12;
                    fm::FMPatch back;
                    const bool ok = fm::FMPatch::deserialize (p.serialize(), back);
                    check (ok && back.volume == 71 && back.unison == 3 && back.unisonDetune == 44
                               && back.spread == 55 && back.glide == 12,
                           "CS-6 voice block (volume/unison/detune/spread/glide) round-trips");

                    // Strip the five trailing voice fields to mimic an older file.
                    std::string text = p.serialize();
                    const auto bar = text.find (" |");
                    std::string fields = text.substr (0, bar);
                    for (int k = 0; k < 5; ++k) fields = fields.substr (0, fields.rfind (' '));
                    fm::FMPatch old;
                    old.volume = 1;
                    const bool oldOk = fm::FMPatch::deserialize (fields + text.substr (bar), old);
                    check (oldOk && old.volume == 80 && old.unison == 1 && old.spread == 0 && old.glide == 0,
                           "CS-6 patch saved before the voice block loads with defaults");
                }

                // Factory loudness: the measured trims put at least 21 of the
                // 26 factory sounds within 2 dB of -22 dBFS (loudest 30 ms RMS
                // of C4 at velocity 0.8). Guards against trims drifting when
                // the engine changes; not a perceptual loudness claim.
                {
                    fm::PatchLibrary factory;
                    factory.loadFactory();
                    int within = 0, total = 0;

                    for (const auto& item : factory.patches())
                    {
                        const auto [l, r] = renderNote (item.patch, 60, 2.0);
                        double best = 0.0;
                        for (size_t a = 0; a + 1440 <= l.size(); a += 1440)
                            best = std::max (best, rms (l, a, a + 1440));
                        const double db = 20.0 * std::log10 (best + 1.0e-12);
                        ++total;
                        if (std::abs (db + 22.0) <= 2.0) ++within;
                    }

                    check (total > 0 && within >= 21, ("factory trims: " + std::to_string (within) + "/"
                                                       + std::to_string (total) + " patches within 2 dB of -22 dBFS").c_str());
                }
            }

            // --- Patch library + categorization ---
            fm::PatchLibrary lib;
            lib.loadFactory();

            check (! lib.patches().empty(), "factory library has patches");

            const auto cats = lib.categories();
            auto hasCat = [&cats] (const char* name)
            {
                for (const auto& c : cats)
                    if (c.name == name)
                        return true;
                return false;
            };

            check (hasCat ("Bass") && hasCat ("Keys") && hasCat ("Pads") && hasCat ("FX"),
                   "factory library covers multiple categories");

            check (fm::PatchLibrary::categorizeByName ("SLAP BASS") == "Bass",
                   "name classifier maps bass");
            check (fm::PatchLibrary::categorizeByName ("E.PIANO") == "Keys",
                   "name classifier maps keys");
            check (fm::PatchLibrary::categorizeByName ("TUBULAR") == "Bells",
                   "name classifier maps bells");
            check (fm::PatchLibrary::categorizeByName ("ZZQ123") == "Other",
                   "name classifier falls back to Other");

            // User patch dropped into data/patches/<Category>/ as a .cspatch file.
            namespace fs = std::filesystem;
            const auto root = fs::temp_directory_path() / "cs_patchlib_test";
            const auto folder = root / "MySounds";
            std::error_code ec;
            fs::remove_all (root, ec);
            fs::create_directories (folder, ec);

            fm::FMPatch userPatch;
            userPatch.setName ("USER LEAD");
            {
                std::ofstream out ((folder / "user.cspatch").string(), std::ios::binary);
                const auto userText = userPatch.serialize();
                out.write (userText.data(), static_cast<std::streamsize> (userText.size()));
            }

            lib.scanDirectory (root.string());

            bool foundUser = false;
            for (const auto& lp : lib.patches())
                if (lp.source == "user.cspatch" && lp.category == "MySounds")
                    foundUser = true;

            check (foundUser, "user .cspatch patch scanned into its folder category");
            check (! lib.patches().empty() && lib.patches().front().source == "Factory",
                   "factory entries survive a directory scan");

            fs::remove_all (root, ec);

            // --- Algorithm topology ---
            const auto par = fm::algorithmGraph (fm::kNumAlgorithms - 1);
            bool allCarriers = true;

            for (int op = 0; op < fm::kNumOperators; ++op)
                if (! par.ops[(size_t) op].carrier)
                    allCarriers = false;

            check (allCarriers, "the parallel algorithm marks all six operators as carriers");

            const auto stack = fm::algorithmGraph (0);
            check (stack.ops[0].carrier && ! stack.ops[5].carrier,
                   "the six-op stack makes only operator 1 a carrier");
            check (stack.ops[5].feedback, "the six-op stack gives the top operator a feedback loop");
            check (stack.ops[0].inputFrom == 1 && stack.ops[5].inputFrom == -1,
                   "the six-op stack routes each operator into the one below it");
            check (fm::algorithmOpIsCarrier (0, 0) && ! fm::algorithmOpIsCarrier (0, 5),
                   "algorithmOpIsCarrier agrees with the graph");

            // --- Modulation engine ---
            fm::ModConfig mc;
            mc.reset();
            mc.numSlots = 2;
            mc.slots[0] = { fm::MS_Macro1, fm::MD_Pitch, 0.5f };
            mc.slots[1] = { fm::MS_Lfo1, fm::MD_Op1Level, -0.25f };
            mc.lfos[0].wave = 1;
            mc.lfos[0].rateHz = 5.0f;
            mc.envs[0].attack = 0.01f;
            mc.macros[0] = 0.7f;

            const auto modText = mc.serialize();
            fm::ModConfig modRoundTrip;
            check (modRoundTrip.deserialize (modText), "mod config deserializes");
            check (std::fabs (modRoundTrip.macros[0] - 0.7f) < 1.0e-4f, "mod config keeps macro value");
            check (modRoundTrip.numSlots == 2, "mod config keeps slot count");
            check (modRoundTrip.slots[1].source == fm::MS_Lfo1 && modRoundTrip.slots[1].dest == fm::MD_Op1Level,
                   "mod config keeps slot routing");
            check (! fm::ModConfig().deserialize ("garbage"), "mod config rejects bad text");

            fm::ModEngine mod;
            mod.prepare (48000.0);

            fm::ModOutput idle;
            mod.processFrame (64, idle);
            check (idle.masterTune == 0.0f && idle.ampGain == 1.0f
                       && idle.ops.opLevel[0] == 1.0f,
                   "mod engine is unity with no routing");

            fm::ModConfig pitchOnly;
            pitchOnly.reset();
            pitchOnly.numSlots = 1;
            pitchOnly.slots[0] = { fm::MS_Macro1, fm::MD_Pitch, 0.5f };
            mod.setConfig (pitchOnly);
            mod.setMacro (0, 1.0f);

            fm::ModOutput pitched;
            for (int i = 0; i < 200; ++i)
                mod.processFrame (64, pitched);

            check (std::fabs (pitched.masterTune - 6.0f) < 0.05f,
                   "macro to pitch modulation reaches +6 semitones");

            // Envelope source: attack should raise amp gain above unity.
            fm::ModConfig envConfig;
            envConfig.reset();
            envConfig.numSlots = 1;
            envConfig.slots[0] = { fm::MS_Env1, fm::MD_Amp, 1.0f };
            envConfig.envs[0].attack = 0.005f;
            envConfig.envs[0].sustain = 1.0f;
            mod.setConfig (envConfig);
            mod.noteOn (1.0f, 60);

            fm::ModOutput envOut;
            for (int i = 0; i < 100; ++i)
                mod.processFrame (64, envOut);

            check (envOut.ampGain > 1.5f, "envelope source drives amp gain");

            // Analog destinations are exposed through the same matrix.
            fm::ModConfig cutoffConfig;
            cutoffConfig.reset();
            cutoffConfig.numSlots = 1;
            cutoffConfig.slots[0] = { fm::MS_Macro1, fm::MD_Cutoff, 1.0f };
            cutoffConfig.macros[0] = 1.0f;
            mod.setConfig (cutoffConfig);

            fm::ModOutput cutoffOut;
            for (int i = 0; i < 200; ++i)
                mod.processFrame (32, cutoffOut);

            check (cutoffOut.cutoff > 0.5f, "macro routes to the analog filter cutoff");

            // Engine hook: op-level modulation at -1 must silence the carrier.
            fm::FMSynth ms;
            ms.prepare (48000.0);
            ms.setPatch (fm::FMPatch::initPatch());

            fm::ModConfig silence;
            silence.reset();
            silence.numSlots = 1;
            silence.slots[0] = { fm::MS_Macro1, fm::MD_Op1Level, -1.0f };
            silence.macros[0] = 1.0f;
            ms.setModConfig (silence);
            ms.noteOn (60, 1.0f);

            std::vector<float> ml (512, 0.0f), mr (512, 0.0f);
            float* mbuf[2] = { ml.data(), mr.data() };

            for (int i = 0; i < 40; ++i)
                ms.render (mbuf, 2, 512);

            float peakMod = 0.0f;
            for (float s : ml) peakMod = std::max (peakMod, std::abs (s));
            check (peakMod < 1.0e-3f, "op-level modulation silences the carrier (engine hook works)");

            // --- Per-operator waveforms ---
            fm::FMSynth sineSynth;
            sineSynth.prepare (48000.0);
            sineSynth.setPatch (fm::FMPatch::initPatch());
            sineSynth.noteOn (60, 1.0f);

            std::vector<float> sineL (512, 0.0f), sineR (512, 0.0f);
            float* sineBuf[2] = { sineL.data(), sineR.data() };

            for (int i = 0; i < 10; ++i)
                sineSynth.render (sineBuf, 2, 512);

            fm::FMPatch sawPatch = fm::FMPatch::initPatch();
            sawPatch.op[0].wave = 1;

            fm::FMSynth sawSynth;
            sawSynth.prepare (48000.0);
            sawSynth.setPatch (sawPatch);
            sawSynth.noteOn (60, 1.0f);

            std::vector<float> sawL (512, 0.0f), sawR (512, 0.0f);
            float* sawBuf[2] = { sawL.data(), sawR.data() };

            for (int i = 0; i < 10; ++i)
                sawSynth.render (sawBuf, 2, 512);

            float sawPeak = 0.0f;
            float difference = 0.0f;

            for (size_t i = 0; i < sawL.size(); ++i)
            {
                sawPeak = std::max (sawPeak, std::abs (sawL[i]));
                difference += std::abs (sawL[i] - sineL[i]);
            }

            check (sawPeak > 1.0e-3f, "saw-waveform operator produces audio");
            check (difference > 1.0f, "per-operator waveform changes the oscillator output");
            check (sawPatch.op[0].wave == 1, "patch keeps the per-operator waveform");

            // --- Analog chip (Juno / Moog) ---
            {
                fm::FMPatch ap;
                ap.engine = fm::FMPatch::kEngineAnalog;
                ap.analog.model = 0;
                ap.analog.osc1Wave = 1; // saw
                ap.analog.osc2Level = 60;
                ap.analog.cutoff = 100;
                ap.analog.resonance = 20;
                ap.analog.aAttack = 99;
                ap.analog.aDecay = 40;
                ap.analog.aSustain = 80;
                ap.analog.aRelease = 20;
                ap.setName ("ANALOG TEST");

                const auto apText = ap.serialize();
                fm::FMPatch ap2;
                check (fm::FMPatch::deserialize (apText, ap2), "analog patch round-trips");
                check (ap2.engine == fm::FMPatch::kEngineAnalog && ap2.analog.cutoff == 100
                           && ap2.analog.osc2Level == 60,
                       "analog round-trip keeps engine and parameters");

                fm::FMSynth an;
                an.prepare (48000.0);
                an.setPatch (ap);
                an.noteOn (60, 1.0f);

                std::vector<float> al (512, 0.0f), ar (512, 0.0f);
                float* ab[2] = { al.data(), ar.data() };

                for (int i = 0; i < 12; ++i) an.render (ab, 2, 512);

                float anPeak = 0.0f;
                for (float s : al) anPeak = std::max (anPeak, std::abs (s));
                check (anPeak > 1.0e-3f, "analog chip produces audio");
                check (an.isActive(), "analog chip reports active after note-on");

                an.noteOff (60);
                for (int i = 0; i < 200; ++i) an.render (ab, 2, 512);

                float anOff = 0.0f;
                for (float s : al) anOff = std::max (anOff, std::abs (s));
                check (anOff < 1.0e-3f, "analog chip decays after note-off");

                // Closing the filter must attenuate the saw.
                auto renderAnalogPeak = [] (int cutoff, int model)
                {
                    fm::FMPatch p;
                    p.engine = fm::FMPatch::kEngineAnalog;
                    p.analog.model = model;
                    p.analog.osc1Wave = 1;
                    p.analog.cutoff = cutoff;
                    p.analog.resonance = 0;
                    p.analog.filterEnvAmount = 100;
                    p.analog.aAttack = 99;
                    p.analog.aDecay = 40;
                    p.analog.aSustain = 99;
                    p.analog.aRelease = 10;

                    fm::FMSynth s;
                    s.prepare (48000.0);
                    s.setPatch (p);
                    s.noteOn (60, 1.0f);

                    std::vector<float> l (512, 0.0f), r (512, 0.0f);
                    float* b[2] = { l.data(), r.data() };

                    for (int i = 0; i < 20; ++i) s.render (b, 2, 512);

                    float peak = 0.0f;
                    for (float v : l) peak = std::max (peak, std::abs (v));
                    return peak;
                };

                const float openJuno = renderAnalogPeak (127, 0);
                const float closedJuno = renderAnalogPeak (20, 0);
                check (openJuno > closedJuno * 1.5f, "analog filter cutoff attenuates the signal");

                const float moog = renderAnalogPeak (90, 1);
                check (moog > 1.0e-3f, "Moog model produces audio");

                // Envelope time mapping: a larger Attack value must mean a
                // slower rise (guards against the inverted-rate regression).
                auto renderAnalogAttackPeak = [] (int attack)
                {
                    fm::FMPatch p;
                    p.engine = fm::FMPatch::kEngineAnalog;
                    p.analog.osc1Wave = 1;
                    p.analog.cutoff = 120;
                    p.analog.resonance = 0;
                    p.analog.filterEnvAmount = 100;
                    p.analog.fAttack = 0;
                    p.analog.aAttack = attack;
                    p.analog.aDecay = 40;
                    p.analog.aSustain = 99;
                    p.analog.aRelease = 10;

                    fm::FMSynth s;
                    s.prepare (48000.0);
                    s.setPatch (p);
                    s.noteOn (60, 1.0f);

                    std::vector<float> l (256, 0.0f), r (256, 0.0f);
                    float* b[2] = { l.data(), r.data() };

                    for (int i = 0; i < 4; ++i) s.render (b, 2, 256); // ~21 ms

                    float peak = 0.0f;
                    for (float v : l) peak = std::max (peak, std::abs (v));
                    return peak;
                };

                const float fastAttack = renderAnalogAttackPeak (0);
                const float slowAttack = renderAnalogAttackPeak (90);
                check (fastAttack > slowAttack * 3.0f,
                       "analog attack time increases with the knob value");

                // Engine toggle on a live synth must not crash.
                fm::FMSynth toggle;
                toggle.prepare (48000.0);
                toggle.setPatch (fm::FMPatch::initPatch());
                toggle.noteOn (64, 1.0f);
                toggle.render (ab, 2, 512);
                toggle.setPatch (ap);
                toggle.noteOn (67, 1.0f);
                toggle.render (ab, 2, 512);
                check (true, "CS-6 to Analog engine toggle does not crash");
            }
        }

    {
        // MPD226 drum performance functions (learnable as CC or note).
        MidiMapData map;
        map.functionCc[0] = 44;
        map.functionNotes[1] = 60;

        check (map.functionIndexForCc (44, 0) == 0, "function resolves from a CC");
        check (map.functionIndexForNote (60, 0) == 1, "function resolves from a note");
        check (map.functionIndexForCc (0, 0) == -1, "unassigned function CC is ignored");
        check (map.functionIndexForNote (99, 0) == -1, "unknown function note is ignored");

        MidiMapData parsed;
        check (parsed.fromText (map.toText()), "midi map text round-trips");
        check (parsed.functionCc[0] == 44, "function CC persists");
        check (parsed.functionNotes[1] == 60, "function note persists");
    }

    {
        // Step sequencer.
        StepSequencer seq;
        check (seq.length() == 16, "sequencer defaults to one bar of 16 steps");
        check (! seq.stepOn (0, 0), "steps start empty");

        seq.toggleStep (3, 0);
        check (seq.stepOn (3, 0), "toggling a step turns it on");
        seq.toggleStep (3, 0);
        check (! seq.stepOn (3, 0), "toggling again turns it off");

        seq.setStep (3, 4, true, 0.5f);
        check (seq.stepOn (3, 4) && std::fabs (seq.stepVelocity (3, 4) - 0.5f) < 1e-6,
               "setStep stores velocity");

        seq.clearPad (3);
        check (! seq.stepOn (3, 4), "clearPad clears the row");

        seq.setLength (32);
        check (seq.length() == 32, "length can be set to 32");
        seq.setLength (1000);
        check (seq.length() == kDrumMaxSteps, "length clamps to 64");
        seq.setLength (2);
        check (seq.length() == kDrumStepsPerBar, "length clamps to a minimum bar");

        seq.setSwing (0.5);
        check (std::fabs (seq.stepDurationScale (0) - 0.5) < 1e-6,
               "swing shortens even steps");
        check (std::fabs (seq.stepDurationScale (1) - 1.5) < 1e-6,
               "swing lengthens odd steps");
        seq.setSwing (2.0);
        check (seq.swing() <= 0.5, "swing clamps");
    }

    // --- Arpeggiator: pure step ordering ---
    {
        const std::vector<int> triad { 60, 64, 67 };

        auto notesAt = [] (const ArpPattern& p, int i)
        {
            return p.at (i).notes;
        };

        {
            const auto up = buildArpPattern (triad, ArpType::Up, 2);
            check (up.length() == 6, "Up over 2 octaves yields 6 steps");
            check (notesAt (up, 0) == std::vector<int> { 60 }, "Up starts low");
            check (notesAt (up, 3) == std::vector<int> { 72 }, "Up crosses the octave");
            check (notesAt (up, 5) == std::vector<int> { 79 }, "Up ends high");
        }

        {
            const auto down = buildArpPattern (triad, ArpType::Down, 1);
            check (notesAt (down, 0) == std::vector<int> { 67 }, "Down starts high");
            check (notesAt (down, 2) == std::vector<int> { 60 }, "Down ends low");
        }

        {
            const auto incl = buildArpPattern (triad, ArpType::Incl, 1);
            check (incl.length() == 6, "Incl is up+down with retriggered endpoints");
            check (notesAt (incl, 2) == std::vector<int> { 67 }
                   && notesAt (incl, 3) == std::vector<int> { 67 },
                   "Incl retriggers the top");
            check (notesAt (incl, 0) == std::vector<int> { 60 }
                   && notesAt (incl, 5) == std::vector<int> { 60 },
                   "Incl retriggers the bottom");
        }

        {
            const auto excl = buildArpPattern (triad, ArpType::Excl, 1);
            check (excl.length() == 4, "Excl drops both endpoints");
            check (notesAt (excl, 2) == std::vector<int> { 67 }, "Excl turns at the top");
            check (notesAt (excl, 0) == std::vector<int> { 60 }
                   && notesAt (excl, 3) == std::vector<int> { 64 },
                   "Excl does not retrigger the bottom");
        }

        {
            const std::vector<int> asPlayed { 67, 60, 64 };
            const auto order = buildArpPattern (asPlayed, ArpType::Order, 1);
            check (notesAt (order, 0) == std::vector<int> { 67 }, "Order preserves performance order");
            check (notesAt (order, 1) == std::vector<int> { 60 }, "Order keeps the second press");
        }

        {
            const auto chord = buildArpPattern (triad, ArpType::Chord, 1);
            check (chord.length() == 1, "Chord is a single step");
            check (chord.at (0).notes.size() == 3, "Chord stacks every note");
        }

        {
            const auto a = buildArpPattern (triad, ArpType::Rand, 1, 0, 0, 1234);
            const auto b = buildArpPattern (triad, ArpType::Rand, 1, 0, 0, 1234);

            bool same = a.length() == b.length();

            for (int i = 0; same && i < a.length(); ++i)
                same = notesAt (a, i) == notesAt (b, i);

            check (same, "Rand is deterministic for a seed");

            std::vector<int> got;
            for (int i = 0; i < a.length(); ++i) got.push_back (notesAt (a, i)[0]);
            std::sort (got.begin(), got.end());
            check (got == std::vector<int> { 60, 64, 67 }, "Rand keeps the note set");
        }

        {
            const auto rotated = buildArpPattern (triad, ArpType::Up, 1, 1);
            check (notesAt (rotated, 0) == std::vector<int> { 64 }, "variation rotates the start");
            check (notesAt (rotated, 2) == std::vector<int> { 60 }, "rotation wraps");
        }

        {
            const auto tiled = buildArpPattern (triad, ArpType::Up, 1, 0, 5);
            check (tiled.length() == 5, "pattern length tiles/trims the cycle");
            check (notesAt (tiled, 3) == std::vector<int> { 60 }, "tiling restarts the cycle");
        }

        {
            const auto empty = buildArpPattern ({}, ArpType::Up, 1);
            check (empty.empty(), "no held notes gives an empty pattern");
        }

        check (std::fabs (arpDivisionBeats (ArpDivision::Quarter) - 1.0) < 1e-9,
               "1/4 is one beat");
        check (std::fabs (arpDivisionBeats (ArpDivision::EighthTriplet) - 1.0 / 3.0) < 1e-9,
               "1/8T is a third of a beat");
        check (arpTypeFromId (arpTypeId (ArpType::Excl)) == ArpType::Excl, "arp type id round-trips");
        check (arpDivisionFromId (arpDivisionId (ArpDivision::SixteenthTriplet))
                   == ArpDivision::SixteenthTriplet,
               "arp division id round-trips");
    }

    // --- Arpeggiator: clock, gate, swing ---
    {
        ArpSettings s;
        s.type = ArpType::Up;
        s.division = ArpDivision::Eighth;
        s.gatePct = 50.0;
        s.velocity = 100;

        ArpEngine e;
        e.setSettings (s);
        e.setNotes ({ 60, 64, 67 });

        std::vector<NoteEvent> out;
        e.render (1.0, 3.0, 5, 2, out);

        check (out.size() == 4, "eighth-note arp lays 4 steps over 2 beats");

        if (out.size() == 4)
        {
            check (std::fabs (out[0].beat - 1.0) < 1e-9
                       && std::fabs (out[1].beat - 1.5) < 1e-9,
                   "arp steps sit on the subdivision grid");
            check (out[0].midi == 60 && out[1].midi == 64 && out[3].midi == 60,
                   "arp cycles the pattern");
            check (std::fabs (out[0].durationBeats - 0.25) < 1e-9, "gate scales the step length");
            check (out[0].track == 5 && out[0].bar == 2, "track/bar are passed through");
        }

        ArpSettings swung = s;
        swung.swingPct = 100.0 / 1.5;   // 66.7% -> 2:1 triplet
        ArpEngine se;
        se.setSettings (swung);
        se.setNotes ({ 60, 64, 67 });
        std::vector<NoteEvent> sout;
        se.render (1.0, 2.0, 0, 1, sout);

        check (sout.size() == 2, "two swung eighths fit in a beat");

        if (sout.size() == 2)
            check (std::fabs (sout[1].beat - (1.5 + 1.0 / 12.0)) < 1e-9,
                   "swing delays the off-beat step by a twelfth of a beat");
    }

    // --- Arpeggiator: accent / normal probability ---
    {
        ArpSettings s;
        s.division = ArpDivision::Sixteenth;
        s.gatePct = 60.0;
        s.velocity = 90;
        s.accentBoost = 30;

        {
            s.accentPct = 100.0;
            s.normalPct = 0.0;
            ArpEngine e;
            e.setSettings (s);
            e.setNotes ({ 60 });
            std::vector<NoteEvent> out;
            e.render (0.0, 1.0, 0, 1, out);
            check (! out.empty(), "accent-only pattern still plays");
            check (! out.empty() && out[0].velocity == 120, "accent adds the boost");
        }

        {
            s.accentPct = 0.0;
            s.normalPct = 0.0;
            ArpEngine e;
            e.setSettings (s);
            e.setNotes ({ 60 });
            std::vector<NoteEvent> out;
            e.render (0.0, 1.0, 0, 1, out);
            check (out.empty(), "zero accent and normal probabilities rest every step");
        }

        {
            s.accentPct = 50.0;
            s.normalPct = 50.0;
            ArpEngine e;
            e.setSettings (s);
            e.setNotes ({ 60 });
            std::vector<NoteEvent> out;
            e.render (0.0, 4.0, 0, 1, out);
            check (out.size() == 16, "accent+normal of 100% never rests");

            bool velocityOk = true;
            for (const auto& ev : out)
                if (ev.velocity != 90 && ev.velocity != 120)
                    velocityOk = false;
            check (velocityOk, "each step is either normal or accented");
        }

        {
            s.accentPct = 0.0;
            s.normalPct = 100.0;
            s.action = ArpAction::Pattern;
            ArpEngine e;
            e.setSettings (s);
            e.setNotes ({ 60 });
            std::vector<NoteEvent> out;
            e.render (0.0, 2.0, 0, 1, out);
            check (out.empty(), "phase-2 actions stay silent");
        }
    }

    // --- Arpeggiator: latch ---
    {
        ArpSettings s;
        s.latch = true;
        s.latchMode = LatchMode::Reset;

        ArpEngine e;
        e.setSettings (s);
        e.noteOn (60);
        e.noteOff (60);
        check (e.hasNotes() && e.notes() == std::vector<int> { 60 }, "latch holds a released note");

        e.noteOn (64);
        e.noteOn (67);
        check (e.notes() == std::vector<int> { 64, 67 }, "Reset latch replaces on a new chord");

        e.noteOff (64);
        e.noteOff (67);
        check (e.notes() == std::vector<int> { 64, 67 }, "latched notes survive release");

        e.allNotesOff();
        check (! e.hasNotes(), "allNotesOff clears the latch");

        s.latchMode = LatchMode::Add;
        ArpEngine a;
        a.setSettings (s);
        a.noteOn (60);
        a.noteOff (60);
        a.noteOn (64);
        check (a.notes() == std::vector<int> { 60, 64 }, "Add latch stacks new chords");

        s.latch = false;
        ArpEngine n;
        n.setSettings (s);
        n.noteOn (60);
        n.noteOn (64);
        n.noteOff (60);
        check (n.notes() == std::vector<int> { 64 }, "unlatched release drops the note");
    }

    // --- Arpeggiator: real-time clock continuity ---
    {
        ArpSettings s;
        s.division = ArpDivision::Quarter;
        s.gatePct = 100.0;

        ArpEngine e;
        e.setSettings (s);
        e.setNotes ({ 60, 64, 67 });
        e.reset (7);

        std::vector<ArpEvent> first;
        e.advance (0.5, first);
        check (first.size() == 1 && first[0].beat == 0.0 && first[0].midi == 60,
               "first clock block onsets step 0 at its start");

        std::vector<ArpEvent> second;
        e.advance (1.0, second);
        check (second.size() == 1 && std::fabs (second[0].beat - 0.5) < 1e-9
                   && second[0].midi == 64,
               "next block onsets step 1 relative to the block start");
    }

    // --- Pad Perform: pad -> notes for every MPC type ---
    {
        PadPerformSettings s;
        const PadPerformContext ctx { 0, "major" }; // C major

        // Chromatic: one semitone per pad.
        s.type = PadPerformType::Chromatic;
        check (padPerformNotes (s, ctx, 0) == std::vector<int> { 60 }, "chromatic pad 0 is the root");
        check (padPerformNotes (s, ctx, 4) == std::vector<int> { 64 },
               "chromatic pad 4 is a major third up");

        // Notes: one scale degree per pad.
        s.type = PadPerformType::Notes;
        check (padPerformNotes (s, ctx, 1) == std::vector<int> { 62 }, "notes pad 1 is D");
        check (padPerformNotes (s, ctx, 7) == std::vector<int> { 72 }, "notes wrap to the octave");

        // Chords: diatonic triads by default, seventh/ninth by setting.
        s.type = PadPerformType::Chords;
        s.scaleBasedChord = 0;
        check (padPerformNotes (s, ctx, 1) == std::vector<int> { 62, 65, 69 },
               "chords pad 1 is a D minor triad");
        s.scaleBasedChord = 1;
        check (padPerformNotes (s, ctx, 0) == std::vector<int> { 60, 64, 67, 71 },
               "chords pad 0 with sevenths is Cmaj7");

        // Chromatic Chords: a fixed out-of-key quality on a scale-degree root.
        s.type = PadPerformType::ChromaticChords;
        s.chromaticChord = PadChordQuality::Dominant7;
        check (padPerformNotes (s, ctx, 1) == std::vector<int> { 62, 66, 69, 72 },
               "chromatic-chords applies the quality to the degree root");

        // Base note / scale / octave overrides.
        s = PadPerformSettings {};
        s.type = PadPerformType::Chords;
        s.baseNotePc = 2;      // force D
        s.scaleId = "minor";
        s.startOctave = 1;
        check (padPerformNotes (s, ctx, 0).front() == 74,
               "base note + scale + octave override the mapping");

        // Bank behaviour: Reset restarts every 16-pad bank.
        s = PadPerformSettings {};
        s.type = PadPerformType::Chromatic;
        s.bankBehaviour = 1;
        check (padPerformNotes (s, ctx, 16) == std::vector<int> { 60 },
               "bank reset maps pad 16 back to the root");

        // Progressions and Custom are resolved by the caller.
        s.type = PadPerformType::Progressions;
        check (padPerformNotes (s, ctx, 0).empty(), "progressions are resolved by the caller");

        // Enum name round-trip used by the settings file.
        check (std::string (padPerformTypeName (PadPerformType::ChromaticChords)) == "ChromaticChords"
                   && padPerformTypeFromName ("chromaticchords") == PadPerformType::ChromaticChords,
               "pad perform type names round-trip");
        check (padChordQualityFromName ("Minor9") == PadChordQuality::Minor9,
               "chromatic chord quality names parse");
    }

    // --- MIDI chord + key detection (Convert To Progression) ---
    {
        auto note = [] (double beat, int midi, double dur = 1.0)
        {
            DetectedNote n;
            n.startBeat = beat;
            n.durationBeats = dur;
            n.midi = midi;
            n.velocity = 100;
            return n;
        };

        // Chord symbol naming.
        check (detectChordSymbol ({ 60, 64, 67 }) == "C", "major triad -> C");
        check (detectChordSymbol ({ 57, 60, 64 }) == "Am", "minor triad -> Am");
        check (detectChordSymbol ({ 60, 64, 67, 71 }) == "Cmaj7", "major seventh -> Cmaj7");
        check (detectChordSymbol ({ 59, 62, 66, 69 }) == "Bm7", "minor seventh -> Bm7");
        check (detectChordSymbol ({ 60, 63, 66 }) == "Cdim", "diminished -> Cdim");
        check (detectChordSymbol ({ 64, 67, 72 }) == "C/E", "slash bass named");
        check (detectChordSymbol ({}).empty(), "empty pitch set has no symbol");

        // C major I-IV-V-vi, one chord per bar (beats 0, 4, 8, 12).
        const std::vector<std::vector<int>> majorChords = {
            { 60, 64, 67 }, { 65, 69, 72 }, { 67, 71, 74 }, { 57, 60, 64 } };

        std::vector<DetectedNote> prog;

        for (size_t c = 0; c < majorChords.size(); ++c)
            for (int m : majorChords[c])
                prog.push_back (note ((double) c * 4.0, m, 3.5));

        Progression det;
        check (detectProgression (prog, det), "progression detected from note events");
        check (det.rootPc == 0 && det.scaleId == "major", "key detected as C major");
        check (det.chords.size() == 4, "four chords segmented");

        if (det.chords.size() == 4)
        {
            check (det.chords[0].name == "C" && det.chords[1].name == "F"
                       && det.chords[2].name == "G" && det.chords[3].name == "Am",
                   "chord symbols in order");
            check (det.chords[0].roleKind == ProgressionRole::Root, "first chord is Root");
        }

        // A minor progression must resolve to the minor tonality.
        const std::vector<std::vector<int>> minorChords = {
            { 57, 60, 64 }, { 62, 65, 69 }, { 64, 67, 71 }, { 57, 60, 64 } };

        std::vector<DetectedNote> minorProg;

        for (size_t c = 0; c < minorChords.size(); ++c)
            for (int m : minorChords[c])
                minorProg.push_back (note ((double) c * 4.0, m, 3.5));

        Progression detMinor;
        check (detectProgression (minorProg, detMinor), "minor progression detected");
        check (detMinor.scaleId == "minor" && detMinor.rootPc == 9, "key detected as A minor");
    }

    // --- Drum velocity layers (MPC parity) ---
    {
        DrumPad pad;
        pad.layer.active = true;
        pad.layer.velStart = 100;
        pad.layer.velEnd = 127;
        pad.layer.sampleName = "Hard";
        pad.altLayers[0].active = true;
        pad.altLayers[0].velStart = 0;
        pad.altLayers[0].velEnd = 99;
        pad.altLayers[0].sampleName = "Soft";

        check (drumLayerForVelocity (pad, 127).sampleName == "Hard",
               "high velocity picks layer 1");
        check (drumLayerForVelocity (pad, 20).sampleName == "Soft",
               "low velocity picks the alt layer");

        DrumPad single;
        single.layer.active = true;
        single.layer.velStart = 1;
        single.layer.velEnd = 127;
        single.layer.sampleName = "Only";
        check (drumLayerForVelocity (single, 60).sampleName == "Only",
               "single-layer pad plays its layer inside the window");
        // Velocity 0 is outside [1,127]: the fallback branch (no layer claims
        // it) still has to play the primary layer.
        check (drumLayerForVelocity (single, 0).sampleName == "Only",
               "single-layer pad falls back outside the window");
    }

    // --- Step velocity encodes on/off for the UI ---
    {
        StepSequencer seq;
        seq.setStep (1, 0, true, 0.9f);
        check (seq.stepVelocity (1, 0) > 0.0f, "active step reports its velocity");

        seq.setStep (1, 0, false, 0.9f);
        check (seq.stepVelocity (1, 0) == 0.0f,
               "cleared step reports zero velocity (the UI's on/off signal)");
        check (! seq.stepOn (1, 0), "cleared step is off");

        check (seq.stepVelocity (1, 1) == 0.0f, "untouched step reports zero velocity");
    }

    // --- Generated progression bank (ProgressionFactory) ---
    {
        const auto starters = generateStarterProgressions();

        check (starters.size() >= 4, "starter bank produces several progressions");
        check (starters.size() <= 32, "starter bank stays bounded");

        bool allValid = true;
        bool allHaveChords = true;
        bool allHaveNotes = true;
        bool namesDistinct = true;
        std::vector<std::string> seenNames;

        for (const auto& p : starters)
        {
            if (p.rootPc < 0 || p.rootPc > 11)              allValid = false;
            if (p.rootNote.empty())                         allValid = false;
            if (p.scaleId.empty() || p.scale.empty())       allValid = false;
            if (p.chords.empty())                           allHaveChords = false;

            if (std::find (seenNames.begin(), seenNames.end(), p.name) != seenNames.end())
                namesDistinct = false;

            seenNames.push_back (p.name);

            for (const auto& c : p.chords)
            {
                if (c.name.empty())                          allValid = false;
                if (c.notes.empty())                         allHaveNotes = false;

                for (int n : c.notes)
                    if (n < 0 || n > 127)                    allValid = false;
            }

            if (! p.chords.empty() && p.chords.front().roleKind != ProgressionRole::Root)
                allValid = false;
        }

        check (allValid, "every starter progression has a valid root/scale/chords");
        check (allHaveChords, "every starter progression has at least one chord");
        check (allHaveNotes, "every starter chord carries playable MIDI notes");
        check (namesDistinct, "starter progressions have distinct names");

        // Determinism: the same settings must yield the same bank.
        const auto again = generateStarterProgressions();

        check (again.size() == starters.size(), "starter bank is deterministic in size");

        bool same = again.size() == starters.size();

        if (same)
            for (size_t i = 0; i < starters.size(); ++i)
                if (starters[i].name != again[i].name
                    || starters[i].rootPc != again[i].rootPc
                    || starters[i].chords.size() != again[i].chords.size())
                    same = false;

        check (same, "starter bank is deterministic across runs");

        // The converter collapses consecutive repeats and honours the voicing.
        {
            EngineSettings converterSettings;
            converterSettings.keyPc = 0;
            converterSettings.scale = "major";
            converterSettings.styleId = "jazz";
            converterSettings.writerId = "isley";
            converterSettings.seed = 7;

            ChordEngine converterEngine;
            const auto converterComp = converterEngine.generate (converterSettings);
            const auto prog = progressionFromComposition (converterComp, "Test Progression");

            check (prog.name == "Test Progression", "converted progression keeps the name");
            check (prog.rootNote == "C" && prog.scaleId == "major",
                   "converted progression carries the key and scale");
            check (prog.rootPc == 0, "converted progression carries the root pitch class");
            check (! prog.chords.empty(), "converted progression has chords");

            if (! converterComp.flat.empty() && ! prog.chords.empty())
            {
                check (prog.chords.front().roleKind == ProgressionRole::Root,
                       "first chord is Root, matching the MIDI detector");
                check (prog.chords.front().notes == converterComp.flat.front().voicing.notes,
                       "chord notes come from the generated voicing");
            }
        }

        // --- Random progression generation ---
        {
            RandomProgressionParams p;
            p.keyPc = 0;              // fixed key
            p.scale = "major";        // fixed scale
            p.seed = 1234;            // reproducible roll for the rest

            const auto fixed = generateRandomProgression (p);

            check (! fixed.chords.empty(), "random progression produces chords");
            check (fixed.rootPc == 0, "random progression honours a fixed key");
            check (fixed.scaleId == "major", "random progression honours a fixed scale");
            check (fixed.rootNote == "C", "random progression spells the key for MPC");

            const auto randomRepeat = generateRandomProgression (p);

            check (randomRepeat.name == fixed.name, "random progression is reproducible with a seed");

            // Unlocked fields vary: different seeds give different banks.
            RandomProgressionParams a;
            a.seed = 1;

            RandomProgressionParams b;
            b.seed = 2;

            const auto ra = generateRandomProgression (a);
            const auto rb = generateRandomProgression (b);

            check (! ra.chords.empty() && ! rb.chords.empty(),
                   "unlocked random rolls still produce chords");
        }

        // --- Critic score rides along on generated progressions (export target) ---
        {
            const auto bank = generateStarterProgressions();

            bool allScored = ! bank.empty();

            for (const auto& p : bank)
                if (p.score < 0 || p.score > 100)
                    allScored = false;

            check (allScored, "every generated progression carries a 0..100 Critic score");

            EngineSettings scoreSettings;
            scoreSettings.keyPc = 0;
            scoreSettings.scale = "major";
            scoreSettings.styleId = "jazz";
            scoreSettings.writerId = "isley";
            scoreSettings.seed = 7;

            ChordEngine scoreEngine;
            const auto scoreComp = scoreEngine.generate (scoreSettings);
            const auto scored = progressionFromComposition (scoreComp, "Scored");

            const int expected = applyStyleLens (critiqueComposition (scoreComp),
                                                 scoreComp.settings.writerId,
                                                 scoreComp.settings.styleId).score;

            check (scored.score == expected, "converted progression score equals the Critic's own score");

            // A progression that was never engine-scored (e.g. an import) must
            // stay -1, so a missing target is never mistaken for a real zero.
            const Progression unscored;
            check (unscored.score == -1, "a default progression is unscored (-1)");
        }

        // --- Genre changer: same notes, different genre/arrangement ---
        {
            EngineSettings base;
            base.keyPc = 0;
            base.scale = "major";
            base.styleId = "jazz";
            base.writerId = "sparse-jazz-form";
            base.seed = 5;

            ChordEngine genreEngine;
            const auto original = genreEngine.generate (base);

            EngineSettings target = base;
            target.styleId = "pop";   // Close voicing vs jazz's Rootless

            const auto revoiced = genreEngine.revoice (original, target);

            check (revoiced.flat.size() == original.flat.size(),
                   "genre change keeps the chord count");
            check (revoiced.sections.size() == original.sections.size(),
                   "genre change keeps the section layout");

            bool sameChords = original.flat.size() == revoiced.flat.size();

            if (sameChords)
                for (size_t i = 0; i < original.flat.size(); ++i)
                    if (original.flat[i].chord.symbol() != revoiced.flat[i].chord.symbol())
                        sameChords = false;

            check (sameChords, "genre change keeps every chord spelling (same notes)");

            bool voicingChanged = false;

            if (original.flat.size() == revoiced.flat.size())
                for (size_t i = 0; i < original.flat.size(); ++i)
                    if (original.flat[i].voicing.notes != revoiced.flat[i].voicing.notes)
                        voicingChanged = true;

            check (voicingChanged, "genre change re-voices at least one chord");

            const auto jazzArr = arrangementForGenre ("jazz");
            const auto balladArr = arrangementForGenre ("velvet-ballad");
            const auto funkArr = arrangementForGenre ("murk-funk-vamp");

            check (jazzArr.roles[(int) TrackRole::Bass].mode == 3,
                   "jazz genre walks the bass");
            check (balladArr.roles[(int) TrackRole::Bass].mode == 0,
                   "ballad genre sits on the root");
            check (funkArr.roles[(int) TrackRole::Guitar].strumMs
                       > jazzArr.roles[(int) TrackRole::Guitar].strumMs,
                   "funk genre strums harder than jazz");
            check (arrangementForGenre ("unknown-style").roles[(int) TrackRole::Bass].mode
                       == ArrangementSettings().roles[(int) TrackRole::Bass].mode,
                   "unknown genre returns the default arrangement");

            // Genre tempo: the changer adopts the style's default, so these
            // values are the tempo a re-voice lands on.
            check (resolveStyle ("jazz", {}).defaultTempo == 120,
                   "jazz genre carries its default tempo");
            check (resolveStyle ("velvet-ballad", {}).defaultTempo == 74,
                   "ballad genre carries its default tempo");
            check (resolveStyle ("jazz", {}).defaultTempo
                       != resolveStyle ("velvet-ballad", {}).defaultTempo,
                   "genres carry distinct default tempos");
        }
    }

    // Malformed-input sweep (ROADMAP Track 3 / checklist V5) for the pure text formats: FM patches
    // (.cspatch), the modulation matrix, and the MIDI map. Deterministic mutants of a valid seed --
    // empty, truncated at every 1/41, doubled, 1 MB of junk, random byte edits, numeric extremes --
    // must never crash, hang, or leave a config that will not serialise; whatever a loader accepts
    // must round-trip and contain no NaN/inf. Runs under ASan/UBSan/TSan in the core CI job.
    {
        cs::test::MutantRng rng { 0x9E3779B9u };
        const auto mutantsOf = [&rng] (const std::string& seed) { return cs::test::mutantsOf (seed, rng); };

        const auto hasNonFinite = [] (std::string text)
        {
            for (auto& c : text)
                c = (char) std::tolower ((unsigned char) c);
            return text.find ("nan") != std::string::npos || text.find ("inf") != std::string::npos;
        };

        // requireRejection: true for strict formats; the MIDI map is lenient by design (unknown keys are
        // skipped, out-of-range values are clamped by sanitize()), so there the invariant is a sane map.
        const auto sweep = [&] (const char* name, const std::string& seed, bool requireRejection, auto&& tryLoad)
        {
            const auto t0 = std::chrono::steady_clock::now();
            int accepted = 0, rejected = 0, crashed = 0, unstable = 0;

            for (const auto& mutant : mutantsOf (seed))
            {
                try
                {
                    if (tryLoad (mutant)) ++accepted; else ++rejected;
                }
                catch (...) { ++crashed; }

                (void) unstable;
            }

            const auto ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
            std::printf ("  (%s sweep: %d accepted, %d rejected, %.0f ms)\n", name, accepted, rejected, ms);
            check (crashed == 0, (std::string (name) + ": no mutant throws").c_str());
            if (requireRejection)
                check (rejected > 0, (std::string (name) + ": hostile input is rejected, not swallowed").c_str());
            check (ms < 30000.0, (std::string (name) + ": no mutant makes the loader hang").c_str());
        };

        int badRoundTrips = 0, nonFinite = 0;

        sweep ("FM patch", fm::FMPatch::initPatch().serialize(), true, [&] (const std::string& text)
        {
            fm::FMPatch p;
            if (! fm::FMPatch::deserialize (text, p))
                return false;

            const auto again = p.serialize();
            fm::FMPatch q;
            if (! fm::FMPatch::deserialize (again, q) || q.serialize() != again)
                ++badRoundTrips;
            if (hasNonFinite (again))
                ++nonFinite;
            return true;
        });

        sweep ("mod config", fm::ModConfig().serialize(), true, [&] (const std::string& text)
        {
            fm::ModConfig c;
            if (! c.deserialize (text))
                return false;

            const auto again = c.serialize();
            fm::ModConfig d;
            if (! d.deserialize (again) || d.serialize() != again || c.numSlots < 0 || c.numSlots > fm::kMaxModSlots)
                ++badRoundTrips;
            if (hasNonFinite (again))
                ++nonFinite;
            return true;
        });

        int midiMapOutOfRange = 0;

        sweep ("MIDI map", MidiMapData().toText(), false, [&] (const std::string& text)
        {
            MidiMapData m;
            if (! m.fromText (text))
                return false;

            const auto inRange = [] (const int* v, int n, int lo, int hi)
            {
                for (int i = 0; i < n; ++i)
                    if (v[i] < lo || v[i] > hi)
                        return false;
                return true;
            };
            if (m.channelFilter < 0 || m.channelFilter > 16 || m.velocityCurve < 0 || m.velocityCurve > 2
                || ! inRange (m.padNotes, MidiMapData::kPadCount, -1, 127)
                || ! inRange (m.functionNotes, MidiMapData::kFunctionCount, -1, 127)
                || ! inRange (m.faderCc, MidiMapData::kFaderCount, 0, 127)
                || ! inRange (m.knobCc, MidiMapData::kKnobCount, 0, 127)
                || ! inRange (m.switchCc, MidiMapData::kSwitchCount, 0, 127)
                || ! inRange (m.transportCc, MidiMapData::kTransportCount, 0, 127)
                || ! inRange (m.functionCc, MidiMapData::kFunctionCount, 0, 127))
                ++midiMapOutOfRange;

            const auto again = m.toText();
            MidiMapData n;
            if (! n.fromText (again) || n.toText() != again)
                ++badRoundTrips;
            return true;
        });

        check (midiMapOutOfRange == 0, "every MIDI map a hostile file yields is inside legal ranges");
        check (badRoundTrips == 0, "everything a text loader accepts round-trips");
        check (nonFinite == 0, "no accepted text format leaves NaN/inf in a config");
    }

    // cs::num::parseDouble: atof's forgiving contract, minus the locale dependence.
    {
        check (cs::num::parseDouble ("1.5") == 1.5, "parseDouble reads a plain decimal");
        check (cs::num::parseDouble ("  \t0.25") == 0.25, "parseDouble skips leading whitespace");
        check (cs::num::parseDouble ("+2.5") == 2.5, "parseDouble accepts a leading plus");
        check (cs::num::parseDouble ("-0.75") == -0.75, "parseDouble reads negatives");
        check (cs::num::parseDouble ("1e-2") == 0.01, "parseDouble reads exponents");
        check (cs::num::parseDouble ("1.5xyz") == 1.5, "parseDouble takes the numeric prefix, like atof");
        check (cs::num::parseDouble ("") == 0.0 && cs::num::parseDouble ("abc") == 0.0, "parseDouble yields 0 for non-numbers");
        check (cs::num::parseDouble ("abc", 7.0) == 7.0, "parseDouble yields the fallback for non-numbers");
        check (cs::num::parseDouble ("1,5") == 1.0, "parseDouble never treats a comma as a decimal point");
    }

    // Locale independence. The data CSVs (styles, personas) write decimals with '.', but a hosted
    // plugin (they load in-process) may call setlocale(LC_ALL, ""), and on a comma-decimal machine
    // std::atof("1.5") then returns 1 -- silently wrong style weights and persona swing. Runs only
    // where a comma-decimal locale is installed (Windows: German/French; Linux: locale-gen).
    {
        const char* candidates[] = { "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "fr_FR.utf8",
                                     "German_Germany.1252", "French_France.1252" };
        const char* previous = std::setlocale (LC_ALL, nullptr);
        const std::string saved = previous != nullptr ? previous : "C";
        bool commaLocale = false;

        for (const auto* name : candidates)
        {
            if (std::setlocale (LC_ALL, name) != nullptr && std::atof ("1,5") == 1.5)
            {
                commaLocale = true;
                std::printf ("  (locale test running under %s)\n", name);
                break;
            }
        }

        if (! commaLocale)
            std::printf ("  (locale test skipped: no comma-decimal locale installed)\n");
        else
        {
            check (std::atof ("1.5") == 1.0, "locale test is meaningful: atof('1.5') is 1 here");

            const std::string stylePath = tempPath ("chordstudio_locale_styles.csv");
            {
                std::ofstream out (stylePath);
                out << "zzz-locale-style,Locale Style,1.5,1.2,0.8,1.1,backdoor,drop3,0.07,88,1.7,1.6\n";
            }
            check (loadStyleProfilesFromCsv (stylePath) == 1, "locale: style row loads");
            std::remove (stylePath.c_str());

            if (const auto* p = findStyleProfile ("zzz-locale-style"))
            {
                check (std::abs (p->favorsSecondaryDominants - 1.5) < 1e-9, "locale: secondary-dominant weight is 1.5");
                check (std::abs (p->favorsTritoneSubs - 1.2) < 1e-9, "locale: tritone-sub weight is 1.2");
                check (std::abs (p->favorsBorrowed - 0.8) < 1e-9, "locale: borrowed weight is 0.8");
                check (std::abs (p->favorsExtensions - 1.1) < 1e-9, "locale: extensions weight is 1.1");
                check (std::abs (p->swing - 0.07) < 1e-9, "locale: swing is 0.07");
                check (std::abs (p->favorsPlaning - 1.7) < 1e-9, "locale: planing weight is 1.7");
                check (std::abs (p->favorsStaticVamp - 1.6) < 1e-9, "locale: static-vamp weight is 1.6");
            }
            else
                check (false, "locale: imported style resolves");

            const std::string personaPath = tempPath ("chordstudio_locale_personas.csv");
            {
                std::ofstream out (personaPath);
                out << "zzz-locale-keys,Locale Keys,keys,drop2,0.12,pocket,medium,locale test,pocket\n";
            }
            check (loadPersonasFromCsv (personaPath) == 1, "locale: persona row loads");
            std::remove (personaPath.c_str());

            if (const auto* persona = findPersona ("zzz-locale-keys"))
                check (std::abs (persona->swing - 0.12) < 1e-9, "locale: persona swing is 0.12");
            else
                check (false, "locale: imported persona resolves");
        }

        std::setlocale (LC_ALL, saved.c_str());
    }

    // Timeline: the user-owned clips that survive a regenerate.
    {
        Timeline tl;
        const int clip = tl.addMidiClip (3, 8.0, 4.0, "Rompler pad");
        check (clip > 0, "timeline: add a clip");
        check (tl.addNote (clip, { 0.0, 1.0, 60, 100 }) && tl.addNote (clip, { 2.0, 8.0, 64, 90 }) && tl.addNote (clip, { 5.0, 1.0, 67, 90 }),
               "timeline: add notes");

        Sequence seq;
        seq.beatsPerBar = 4;
        seq.totalBars = 2;
        tl.compileInto (seq);
        check (seq.events.size() == 2, "timeline: a note past the clip end is not played");
        check (seq.events[0].track == 3 && seq.events[0].bar == 3 && std::abs (seq.events[0].beat - 1.0) < 1e-9,
               "timeline: clip start 8 beats is bar 3 beat 1 on its channel");
        check (std::abs (seq.events[1].durationBeats - 2.0) < 1e-9, "timeline: a long note is cut at the clip end");
        check (seq.totalBars == 3 && seq.trackNames.size() > 3, "timeline: the song grows to the clip, track names cover the channel");

        tl.setClipMuted (clip, true);
        Sequence quiet;
        quiet.beatsPerBar = 4;
        tl.compileInto (quiet);
        check (quiet.events.empty(), "timeline: a muted clip plays nothing");
        tl.setClipMuted (clip, false);

        // A take lands on bar edges, one clip per channel, and channels above 2 survive.
        Timeline take;
        std::vector<RecordedNote> rec;
        rec.push_back ({ 5, 60, 100, 5.5, 6.0 });
        rec.push_back ({ 5, 64, 100, 9.0, 9.5 });
        rec.push_back ({ 12, 40, 80, 1.0, 2.0 });
        check (take.addRecordedTake (rec, 4) == 3, "timeline: take stores every note");
        check (take.midiClips().size() == 2, "timeline: take makes one clip per channel");
        bool edgesOk = true;
        for (const auto& c : take.midiClips())
            edgesOk = edgesOk && std::fmod (c.startBeat, 4.0) == 0.0 && std::fmod (c.lengthBeats, 4.0) == 0.0;
        check (edgesOk, "timeline: take clips start and end on bars");
        Sequence out;
        out.beatsPerBar = 4;
        take.compileInto (out);
        bool byChannel = false;
        for (const auto& e : out.events) byChannel = byChannel || (e.track == 12 && e.midi == 40 && e.bar == 1 && std::abs (e.beat - 2.0) < 1e-9);
        check (out.events.size() == 3 && byChannel, "timeline: take replays at its recorded beats on channel 12");

        // Edit ops.
        check (tl.moveClip (clip, 16.0) && tl.resizeClip (clip, 8.0) && tl.setClipChannel (clip, 99), "timeline: move/resize/channel");
        check (tl.midiClips()[0].channel == kTimelineChannels - 1, "timeline: channel is clamped to the mixer");
        check (! tl.moveClip (clip, -1.0) && ! tl.resizeClip (clip, 0.0) && ! tl.moveClip (9999, 1.0), "timeline: bad edits are refused");
        const int drum = tl.addDrumClip (2, 32.0, 16.0);
        check (drum > 0 && tl.endBeat() == 48.0, "timeline: drum clips count toward the song end");

        // Text round trip, exact.
        const auto text = tl.toText();
        Timeline back;
        std::string err;
        check (Timeline::fromText (text, back, err) && back.toText() == text, "timeline: text round trip is exact");
        check (back.drumClips().size() == 1 && back.drumClips()[0].pattern == 2, "timeline: drum clip survives the round trip");
        const int fresh = back.addMidiClip (0, 0.0, 4.0);
        check (fresh > clip && fresh > drum, "timeline: ids stay unique after a reload");

        // Untrusted input: every truncation and some garbage must be refused or valid, never crash.
        bool safe = true;
        for (size_t cut = 0; cut < text.size(); cut += 3)
        {
            Timeline t2;
            std::string e2;
            const bool ok = Timeline::fromText (text.substr (0, cut), t2, e2);
            safe = safe && (ok || t2.empty());
        }
        for (const char* bad : { "", "T1", "T1 5\nM 1 99 0 4 0 0 x", "T1 5\nM 1 0 nan 4 0 0 x", "T1 5\nM 1 0 0 4 0 2 x\nN 0 1 60 100",
                                 "T1 5\nN 0 1 60 100", "T1 5\nM 1 0 0 4 0 1 x\nN 0 1 200 100", "T1 5\nQ 1" })
        {
            Timeline t3;
            std::string e3;
            safe = safe && ! Timeline::fromText (bad, t3, e3) && t3.empty();
        }
        check (safe, "timeline: truncated and malformed text is refused");

        // Markers (locators) + single-timeline song order.
        {
            Timeline mk;
            const int a = mk.addMarker (0.0, "Intro");
            const int b = mk.addMarker (16.0, "Verse");
            const int c = mk.addMarker (32.0, "Chorus");
            check (a > 0 && b > 0 && c > 0 && mk.markers().size() == 3, "markers: added");
            check (mk.addSongStep (a, 2) && mk.addSongStep (c, 1) && mk.song().size() == 2, "song: steps added");
            check (! mk.addSongStep (9999, 1), "song: an unknown marker is refused");

            const int cl = mk.addMidiClip (0, 0.0, 48.0);
            mk.addNote (cl, { 0.0, 1.0, 60, 100 });
            Sequence s;
            s.beatsPerBar = 4;
            mk.compileInto (s);
            check (s.songSpans.size() == 2, "song: spans compiled");
            check (std::abs (s.songSpans[0].startBeat - 0.0) < 1e-9 && s.songSpans[0].repeats == 2,
                   "song: first span is Intro x2");
            check (std::abs (s.songSpans[1].startBeat - 32.0) < 1e-9 && std::abs (s.songSpans[1].lengthBeats - 16.0) < 1e-9,
                   "song: second span is Chorus to the timeline end");

            const auto t2 = mk.toText();
            Timeline b2;
            std::string e2;
            check (Timeline::fromText (t2, b2, e2) && b2.markers().size() == 3 && b2.song().size() == 2,
                   "song: markers and steps round-trip");
            check (mk.removeMarker (b) && mk.markers().size() == 2, "markers: remove");
        }

        // Drum segments: split at clip edges, gaps omitted, contiguous, last ends on the block end.
        std::vector<DrumPlacement> clips { { 1, 0.0, 4.0 }, { 2, 4.0, 4.0 } };
        DrumSegment seg[8];
        int n = computeDrumSegments (clips, 3.0, 5.0, 0, 480, 240.0, seg, 8);
        check (n == 2 && seg[0].pattern == 1 && seg[0].startSample == 0 && seg[0].endSample == 240
                   && seg[1].pattern == 2 && seg[1].startSample == 240 && seg[1].endSample == 480,
               "timeline: a block crossing a clip edge splits there");
        check (std::abs (seg[0].beatsIntoClip - 3.0) < 1e-9 && std::abs (seg[1].beatsIntoClip) < 1e-9,
               "timeline: segment positions are measured from each clip's start");
        n = computeDrumSegments (clips, 9.0, 10.0, 0, 100, 100.0, seg, 8);
        check (n == 0, "timeline: no drum clip, no segment");
        std::vector<DrumPlacement> gap { { 0, 0.0, 1.0 }, { 3, 2.0, 1.0 } };
        n = computeDrumSegments (gap, 0.0, 3.0, 0, 300, 100.0, seg, 8);
        check (n == 2 && seg[0].endSample == 100 && seg[1].startSample == 200 && seg[1].endSample == 300,
               "timeline: a gap between drum clips is silent");
        std::vector<DrumPlacement> over { { 0, 0.0, 8.0 }, { 5, 2.0, 2.0 } };
        n = computeDrumSegments (over, 0.0, 6.0, 0, 600, 100.0, seg, 8);
        check (n == 3 && seg[0].pattern == 0 && seg[1].pattern == 5 && seg[2].pattern == 0
                   && seg[2].startSample == 400 && std::abs (seg[2].beatsIntoClip - 4.0) < 1e-9,
               "timeline: the later-starting clip wins where clips overlap, the earlier resumes after it");

        // Note edit, duplicate, split.
        Timeline ed;
        const int ec = ed.addMidiClip (1, 4.0, 8.0, "Edit");
        ed.addNote (ec, { 0.0, 1.0, 60, 100 });
        ed.addNote (ec, { 2.0, 1.0, 62, 100 });
        ed.addNote (ec, { 6.0, 1.0, 64, 100 });
        const int moved = ed.setNote (ec, 0, { 7.0, 0.5, 72, 50 });
        check (moved == 2 && ed.midiClips()[0].notes[2].midi == 72 && ed.midiClips()[0].notes[0].midi == 62,
               "timeline: editing a note re-sorts it and reports its new index");
        check (ed.setNote (ec, 9, { 0.0, 1.0, 60, 100 }) == -1 && ed.setNote (ec, 0, { -1.0, 1.0, 60, 100 }) == -1,
               "timeline: a bad note edit is refused");
        const int dup = ed.duplicateClip (ec);
        check (dup > 0 && ed.midiClips().back().startBeat == 12.0 && ed.midiClips().back().notes.size() == 3,
               "timeline: duplicate lands right after the original with its notes");
        const int right = ed.splitClip (ec, 8.0);
        const auto& left = ed.midiClips()[0];
        const auto& rc = ed.midiClips().back();
        check (right > 0 && left.lengthBeats == 4.0 && left.notes.size() == 1 && rc.id == right
                   && rc.startBeat == 8.0 && rc.lengthBeats == 4.0 && rc.notes.size() == 2
                   && std::abs (rc.notes[0].startBeat - 2.0) < 1e-9,
               "timeline: split hands notes to each side, rebased on the right");
        check (ed.splitClip (ec, 4.0) == 0 && ed.splitClip (ec, 99.0) == 0, "timeline: a split outside the clip is refused");
        const int dc = ed.addDrumClip (1, 0.0, 8.0);
        const int dright = ed.splitClip (dc, 4.0);
        check (dright > 0 && ed.drumClips()[0].lengthBeats == 4.0 && ed.drumClips().back().startBeat == 4.0
                   && ed.setDrumClipPattern (dright, 6) && ed.drumClips().back().pattern == 6,
               "timeline: drum clips split and change pattern");

        Timeline withDrums;
        withDrums.addDrumClip (3, 8.0, 4.0);
        const int muted = withDrums.addDrumClip (4, 0.0, 4.0);
        withDrums.setClipMuted (muted, true);
        Sequence ds;
        withDrums.compileInto (ds);
        check (ds.drumClips.size() == 1 && ds.drumClips[0].pattern == 3 && ds.drumClips[0].startBeat == 8.0,
               "timeline: unmuted drum clips are handed to the sequence");

        // Audio clips.
        Timeline au;
        check (au.addAudioClip (0, 0.0, 4.0, "") == 0 && au.addAudioClip (0, 0.0, 4.0, "a\nb") == 0
                   && au.addAudioClip (0, 0.0, 4.0, "/x.wav", -1.0) == 0,
               "timeline: audio clips need a clean path and a non-negative offset");
        const int ac = au.addAudioClip (3, 4.0, 8.0, "/music/my loop.wav", 1.0);
        check (ac > 0 && au.audioClips().size() == 1 && ! au.empty() && au.endBeat() == 12.0,
               "timeline: an audio clip is added and counts toward the song end");
        check (au.setAudioClipParams (ac, -6.0, 1.0, 100.0) && au.findAudioClip (ac)->fadeOutBeats == 8.0
                   && au.setAudioClipParams (ac, 50.0, 0.0, 0.0) && au.findAudioClip (ac)->gainDb == 12.0,
               "timeline: audio gain and fades are clamped");
        au.setAudioClipParams (ac, -6.0, 1.0, 2.0);
        // Song at 120 BPM: 0.5 s per beat. Trimming the left edge 2 beats in moves the
        // file offset 1 s on and keeps the audio where it was.
        check (au.trimAudioClipStart (ac, 6.0, 120.0) && au.findAudioClip (ac)->startBeat == 6.0
                   && au.findAudioClip (ac)->lengthBeats == 6.0 && std::abs (au.findAudioClip (ac)->offsetSeconds - 2.0) < 1e-9,
               "timeline: trimming an audio clip's start advances its file offset");
        check (! au.trimAudioClipStart (ac, 1.0, 120.0) && ! au.trimAudioClipStart (ac, 12.0, 120.0),
               "timeline: trimming before the file start or past the clip end is refused");
        check (au.trimAudioClipStart (ac, 4.0, 120.0) && std::abs (au.findAudioClip (ac)->offsetSeconds - 1.0) < 1e-9,
               "timeline: trimming back out restores the offset");
        const int as = au.splitClip (ac, 8.0, 120.0);
        check (as > 0 && au.findAudioClip (ac)->lengthBeats == 4.0 && au.findAudioClip (ac)->fadeOutBeats == 0.0
                   && au.findAudioClip (as)->startBeat == 8.0 && std::abs (au.findAudioClip (as)->offsetSeconds - 3.0) < 1e-9
                   && au.findAudioClip (as)->fadeInBeats == 0.0 && au.findAudioClip (as)->fadeOutBeats == 2.0,
               "timeline: splitting an audio clip offsets the right half's file position");
        const int ad = au.duplicateClip (as);
        check (ad > 0 && au.findAudioClip (ad)->startBeat == 12.0 && au.moveClip (ad, 20.0) && au.resizeClip (ad, 1.0)
                   && au.findAudioClip (ad)->fadeOutBeats == 1.0 && au.setClipChannel (ad, 9)
                   && au.findAudioClip (ad)->channel == 9 && au.setClipMuted (ad, true),
               "timeline: audio clips duplicate, move, resize, re-channel and mute through the shared edits");
        Sequence aseq;
        au.compileInto (aseq);
        check (aseq.audioClips.size() == 2 && aseq.audioClips[0].startBeat == 4.0 && aseq.audioClips[1].startBeat == 8.0
                   && std::abs (aseq.audioClips[0].gain - std::pow (10.0, -6.0 / 20.0)) < 1e-9
                   && aseq.audioClips[0].path == "/music/my loop.wav" && aseq.audioClips[0].channel == 3
                   && aseq.totalBars == 3 && aseq.trackNames.size() >= 4,
               "timeline: unmuted audio clips compile into the sequence, earliest first, gain linear");
        Timeline aback;
        std::string aerr;
        check (Timeline::fromText (au.toText(), aback, aerr) && aback.audioClips().size() == 3
                   && aback.findAudioClip (ac)->path == "/music/my loop.wav"
                   && std::abs (aback.findAudioClip (as)->offsetSeconds - 3.0) < 1e-9
                   && aback.findAudioClip (ad)->muted && aback.findAudioClip (ad)->channel == 9
                   && aback.addMidiClip (0, 0.0, 1.0) > ad,
               "timeline: audio clips survive a save round trip (path with spaces, ids continue)");
        check (! Timeline::fromText ("T1 5\nA 1 0 0 4 0 0 0 0 0\n", aback, aerr)
                   && ! Timeline::fromText ("T1 5\nA 1 0 0 4 0 0 30 0 0 /x.wav\n", aback, aerr)
                   && ! Timeline::fromText ("T1 5\nA 1 0 0 4 0 -1 0 0 0 /x.wav\n", aback, aerr)
                   && ! Timeline::fromText ("T1 5\nA 1 0 0 4 0 0 0 5 0 /x.wav\n", aback, aerr),
               "timeline: malformed audio clip lines are refused");
        check (au.removeClip (ad) && au.audioClips().size() == 2, "timeline: audio clips are removed");

        // Warp: a warped clip's beats are the file's own (source tempo), so a
        // trim at another song tempo moves the file offset by source time.
        Timeline wp;
        const int wc = wp.addAudioClip (0, 0.0, 8.0, "/loop.wav", 0.0, kAudioWarpStretch, 90.0);
        check (wc > 0 && wp.findAudioClip (wc)->warp == kAudioWarpStretch && wp.findAudioClip (wc)->sourceBpm == 90.0,
               "timeline: an audio clip can be added warped");
        check (wp.addAudioClip (0, 0.0, 8.0, "/loop.wav", 0.0, kAudioWarpRepitch, 0.0) == 0
                   && ! wp.setAudioClipWarp (wc, 7, 90.0) && ! wp.setAudioClipWarp (wc, kAudioWarpStretch, 1000.0),
               "timeline: a warp without a valid source tempo is refused");
        check (wp.trimAudioClipStart (wc, 3.0, 140.0) && std::abs (wp.findAudioClip (wc)->offsetSeconds - 2.0) < 1e-9,
               "timeline: a warped clip trims in source-tempo seconds, whatever the song tempo");
        check (wp.setAudioClipWarp (wc, kAudioWarpOff, 0.0) && wp.findAudioClip (wc)->sourceBpm == 0.0
                   && wp.setAudioClipWarp (wc, kAudioWarpRepitch, 100.0),
               "timeline: warp can be switched");
        Timeline wback;
        check (Timeline::fromText (wp.toText(), wback, aerr) && wback.findAudioClip (wc)->warp == kAudioWarpRepitch
                   && wback.findAudioClip (wc)->sourceBpm == 100.0
                   && Timeline::fromText ("T1 5\nA 1 0 0 4 0 0 0 0 0 /old.wav\n", wback, aerr)
                   && wback.audioClips()[0].warp == kAudioWarpOff && wback.audioClips()[0].path == "/old.wav"
                   && ! Timeline::fromText ("T1 5\nA2 1 0 0 4 0 0 0 0 0 1 5 /x.wav\n", wback, aerr),
               "timeline: warp survives a round trip; old unwarped lines still load; bad source tempo refused");
        Sequence wseq;
        wp.compileInto (wseq);
        check (wseq.audioClips.size() == 1 && wseq.audioClips[0].warp == kAudioWarpRepitch && wseq.audioClips[0].sourceBpm == 100.0,
               "timeline: warp compiles into the sequence");
        check (wp.relinkAudio ("/loop.wav", "/proj/Audio/loop.wav") == 1 && wp.findAudioClip (wc)->path == "/proj/Audio/loop.wav",
               "timeline: audio clips relink to a copied file");
        wp.mapAudioPaths ([] (const std::string& s) { return s.substr (6); });
        check (wp.findAudioClip (wc)->path == "Audio/loop.wav", "timeline: audio paths map (relative save)");
    }

    runMusicalAcceptanceTests (&checkC);

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
