// Malformed-input matrix for the JUCE-side loaders (ROADMAP Track 3 / checklist V5): .mid chord
// import, .progression JSON, pad-perform settings XML and the song XML inside a .cstudio.
// (.xpm/.csk are swept in DrumTests.cpp; the pure text formats in TheoryTests.cpp; .cstudio's
// envelope and hostile-project cases in ProjectTests / ProjectAcceptanceTests.)
//
// Each loader gets deterministic mutants of a valid seed (tests/MutantSet.h): every call must
// return without throwing or hanging, every rejection must carry a message, and whatever a loader
// accepts must be sane and survive being saved and loaded again.
#include <JuceHeader.h>

#include "music/MidiChordImport.h"
#include "music/PadPerformIo.h"
#include "music/ProgressionIo.h"
#include "chords/ChordEngine.h"
#include "music/SongFile.h"
#include "tests/AssertionCounter.h"
#include "tests/MutantSet.h"
#include "util/SafeParse.h"

#include <chrono>
#include <string>

using CheckFn = void (*) (bool, const char*);

namespace
{
    juce::File scratch (const char* name)
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    }

    void writeBytes (const juce::File& f, const std::string& bytes)
    {
        f.deleteFile();
        juce::FileOutputStream out (f);

        if (out.openedOk())
            out.write (bytes.data(), bytes.size());
    }

    std::string readBytes (const juce::File& f)
    {
        juce::MemoryBlock block;
        f.loadFileAsData (block);
        return std::string (static_cast<const char*> (block.getData()), block.getSize());
    }

    // `load` returns true when the loader accepted the mutant. It reports sanity problems through
    // `insane` and unloadable-after-save through `unstable`.
    template <typename Load>
    void sweep (CheckFn check, const std::string& name, const std::string& seed, Load&& load)
    {
        {
            // A sweep over a seed the loader rejects would prove nothing.
            juce::String seedError;
            bool seedSane = true, seedStable = true;
            check (load (seed, seedError, seedSane, seedStable) && seedSane && seedStable,
                   (name + ": the unmutated seed loads, sane and stable").c_str());
        }

        cs::test::MutantRng rng { 0xC0FFEEu };
        const auto t0 = std::chrono::steady_clock::now();
        int accepted = 0, rejected = 0, thrown = 0, silent = 0, insane = 0, unstable = 0;

        for (const auto& mutant : cs::test::mutantsOf (seed, rng, 250))
        {
            juce::String error;
            bool sane = true, stable = true;

            try
            {
                if (load (mutant, error, sane, stable))
                    ++accepted;
                else
                {
                    ++rejected;
                    if (error.isEmpty())
                        ++silent;
                }
            }
            catch (...) { ++thrown; }

            if (! sane) ++insane;
            if (! stable) ++unstable;
        }

        const auto ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  (%s sweep: %d accepted, %d rejected, %.0f ms)\n", name.c_str(), accepted, rejected, ms);
        check (thrown == 0, (name + ": no mutant throws").c_str());
        check (rejected > 0, (name + ": hostile input is rejected").c_str());
        check (silent == 0, (name + ": every rejection carries a message").c_str());
        check (insane == 0, (name + ": everything accepted is sane").c_str());
        check (unstable == 0, (name + ": everything accepted survives save and reload").c_str());
        check (ms < 120000.0, (name + ": no mutant makes the loader hang").c_str());
    }
}

void runMalformedMatrixTests (CheckFn check)
{
    std::printf ("\n== Malformed-input matrix (JUCE loaders)\n");

    // JUCE's parsers jassert on junk (compiled out in Release); ours must still assert nothing.
    cs::test::AssertionCounter::HostileInputScope hostile;

    // ---- .mid chord import ----------------------------------------------------------------
    {
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (480);
        juce::MidiMessageSequence track;
        const std::vector<std::vector<int>> chords = { { 60, 64, 67 }, { 65, 69, 72 }, { 67, 71, 74 }, { 57, 60, 64 } };

        for (size_t c = 0; c < chords.size(); ++c)
            for (int n : chords[c])
            {
                track.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), (double) c * 4.0 * 480.0);
                track.addEvent (juce::MidiMessage::noteOff (1, n), (double) c * 4.0 * 480.0 + 3.5 * 480.0);
            }

        midi.addTrack (track);
        const auto seedFile = scratch ("chordstudio_matrix_seed.mid");
        seedFile.deleteFile();
        {
            juce::FileOutputStream out (seedFile);
            midi.writeTo (out);
        }

        const auto seed = readBytes (seedFile);
        check (! seed.empty(), "matrix: MIDI seed written");
        const auto file = scratch ("chordstudio_matrix_mutant.mid");

        sweep (check, "mid", seed, [&] (const std::string& bytes, juce::String& error, bool& sane, bool&)
        {
            writeBytes (file, bytes);
            cs::Progression p;

            if (! cs::importProgressionFromMidi (file, p, error))
                return false;

            for (const auto& chord : p.chords)
                for (int n : chord.notes)
                    if (n < 0 || n > 127)
                        sane = false;

            if (p.chords.size() > 100000 || p.rootPc < -1 || p.rootPc > 11)
                sane = false;

            return true;
        });

        file.deleteFile();
        seedFile.deleteFile();
    }

    // ---- .progression JSON (same guards as ProgressionLibraryController's import) ------------
    {
        const std::string seed =
            R"({"progression":{"name":"Classic-Classic Major","rootNote":"C","scale":"Major","recordingOctave":4,)"
            R"("chords":[{"name":"Cmaj7","role":"Normal","notes":[60,64,67,71]},)"
            R"({"name":"Am7","role":"Normal","notes":[57,60,64,67]},)"
            R"({"name":"Dm7","role":"AboveRoot","notes":[62,65,69,72]}]}})";

        sweep (check, "progression", seed, [] (const std::string& bytes, juce::String& error, bool& sane, bool&)
        {
            const juce::String text (juce::CharPointer_UTF8 (bytes.c_str()));

            if (cs::safe::jsonDepthExceeds (text, cs::safe::kMaxJsonDepth))
            {
                error = "nesting too deep";
                return false;
            }

            const auto parsed = juce::JSON::parse (text);
            cs::Progression p;

            if (! cs::parseProgression (parsed, p, error))
                return false;

            for (const auto& chord : p.chords)
                for (int n : chord.notes)
                    if (n < 0 || n > 127)
                        sane = false;

            if (p.rootPc < -1 || p.rootPc > 11)
                sane = false;

            return true;
        });
    }

    // ---- pad-perform settings XML ------------------------------------------------------------
    {
        const auto seedFile = scratch ("chordstudio_matrix_seed_pp.xml");
        juce::String saveError;
        cs::PadPerformSettings defaults;
        check (cs::savePadPerformSettings (defaults, seedFile, saveError), "matrix: pad-perform seed written");
        const auto seed = readBytes (seedFile);
        const auto file = scratch ("chordstudio_matrix_mutant_pp.xml");
        const auto again = scratch ("chordstudio_matrix_again_pp.xml");

        sweep (check, "pad-perform", seed, [&] (const std::string& bytes, juce::String& error, bool&, bool& stable)
        {
            writeBytes (file, bytes);
            cs::PadPerformSettings s;

            if (! cs::loadPadPerformSettings (file, s, error))
                return false;

            juce::String e2;
            cs::PadPerformSettings t;

            if (! cs::savePadPerformSettings (s, again, e2) || ! cs::loadPadPerformSettings (again, t, e2))
                stable = false;

            return true;
        });

        file.deleteFile();
        again.deleteFile();
        seedFile.deleteFile();
    }

    // ---- song XML (the <song> inside a .cstudio), through the shared byte/depth-capped reader ---
    {
        // A real generated song (a default, empty SongState is rejected by design and would make
        // the sweep meaningless).
        cs::ChordEngine chordEngine;
        cs::EngineSettings settings;
        settings.styleId = "behind-beat-neosoul";
        settings.seed = 42;
        settings.tempo = 87.35;
        settings.keyPc = 9;
        settings.scale = "minor";
        cs::SongState defaults;
        defaults.settings = settings;
        defaults.composition = chordEngine.generate (settings);
        const auto seedXml = cs::songToXml (defaults);
        check (seedXml != nullptr, "matrix: song seed written");
        const std::string seed = seedXml != nullptr ? seedXml->toString().toStdString() : std::string();
        const auto file = scratch ("chordstudio_matrix_mutant_song.xml");

        sweep (check, "song xml", seed, [&] (const std::string& bytes, juce::String& error, bool&, bool& stable)
        {
            writeBytes (file, bytes);
            const auto doc = cs::safe::parseXmlFile (file, 64 * 1024 * 1024, cs::safe::kMaxXmlDepth, error);

            if (doc == nullptr)
                return false;

            cs::SongState song;

            if (! cs::songFromXml (*doc, song, error))
                return false;

            const auto out = cs::songToXml (song);

            if (out == nullptr)
            {
                stable = false;
                return true;
            }

            cs::SongState reloaded;
            juce::String e2;

            if (! cs::songFromXml (*out, reloaded, e2))
                stable = false;

            return true;
        });

        file.deleteFile();
    }
}
