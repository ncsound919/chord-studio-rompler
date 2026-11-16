// JUCE-side drum tests: .xpm import/export round-trip, .csk round-trip,
// malformed-input safety and audio-thread safety.
#include "tests/AssertionCounter.h"
#include <JuceHeader.h>

#include "audio/AudioClipPlayer.h"
#include "audio/StretchCache.h"
#include "audio/DrumEngine.h"
#include "audio/InputSampler.h"
#include "audio/Sample.h"
#include "audio/SampleChopper.h"
#include "audio/SampleEdit.h"
#include "audio/SampleLibrary.h"
#include "audio/SamplePool.h"
#include "audio/Sampler.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "music/Timeline.h"
#include "tests/MutantSet.h"
#include "util/SafeParse.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <thread>

namespace
{
    // Per-run scratch folder under the OS temp dir: fixed names there made two
    // overlapping test runs (CI matrix, a dev rerun) corrupt each other's
    // files and fail spuriously. Removed when the process exits.
    juce::File testTempDir()
    {
        struct Dir
        {
            juce::File file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("chordstudio-tests-"
                                                 + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
            Dir() { file.createDirectory(); }
            ~Dir() { file.deleteRecursively(); }
        };

        static Dir dir;
        return dir.file;
    }

    int checks = 0;
    int failures = 0;

    void check (bool condition, const char* label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("FAIL: %s\n", label);
        }
    }

    juce::File writeTestWav (const juce::File& file, int numSamples = 4410)
    {
        file.deleteFile();

        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

        if (stream != nullptr)
        {
            juce::WavAudioFormat wav;

            auto options = juce::AudioFormatWriterOptions {}
                               .withSampleRate (44100.0)
                               .withNumChannels (1)
                               .withBitsPerSample (16);

            if (auto writer = wav.createWriterFor (stream, options))
            {
                juce::AudioBuffer<float> data (1, numSamples);

                for (int i = 0; i < numSamples; ++i)
                    data.setSample (0, i, 0.5f * std::sin (2.0f * 3.14159265f * 440.0f
                                                           * (float) i / 44100.0f));

                writer->writeFromAudioSampleBuffer (data, 0, numSamples);
            }
        }

        return file;
    }

    cs::SamplePtr makeSineSample (int numSamples = 4800)
    {
        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, numSamples);
        sample->buffer.clear();

        for (int i = 0; i < numSamples; ++i)
            sample->buffer.setSample (0, i, 0.5f * std::sin (2.0f * 3.14159265f * 440.0f
                                                             * (float) i / 48000.0f));

        return sample;
    }
}

void runMpcParityTests (void (*check) (bool, const char*));

static int drumTestsBody()
{
    // First, so assertions from anything below are counted.
    cs::test::AssertionCounter assertions;

    // 1. Import a real MPC 2.10 program if it is present on this machine.
    {
       #if JUCE_WINDOWS
        const juce::File mpc ("C:/Users/User/Documents/MPC/patteer_[ProjectData]/Program 001.Drum.xpm");
       #else
        // Machine-local file on the Windows dev box; a drive path is not an
        // absolute path elsewhere (and trips a JUCE assertion in Debug).
        const juce::File mpc;
       #endif

        if (mpc.existsAsFile())
        {
            cs::DrumProgramSettings program;
            juce::String error;

            check (cs::importXpm (mpc, program, error), "import real MPC .xpm");

            check (program.pads[0].layer.sampleName == "Boom Kick 1",
                   "imported pad 1 sample name is 'Boom Kick 1'");
            check (program.pads[0].padNote == 37, "imported pad 1 note is 37");
            check (program.pads[1].padNote == 36, "imported pad 2 note is 36");
            check (program.pads[0].volume > 0.0f && program.pads[0].volume <= 2.0f,
                   "imported pad 1 volume is sane");
        }
        else
        {
            std::printf ("note: real MPC .xpm not found, skipping import-of-real-file check\n");
        }
    }

    // 2. Export -> import round-trip of the fields we model.
    {
        auto program = cs::makeDefaultDrumProgram();
        auto& pad = program.pads[3];

        pad.layer.sampleName = "Snare Test";
        pad.layer.samplePath = "C:/samples/snare.wav";
        pad.layer.active = true;
        pad.layer.velStart = 10;
        pad.layer.velEnd = 100;
        pad.layer.direction = 1;
        pad.volume = 0.75f;
        pad.pan = 0.4f;
        pad.pitch = 2;
        pad.muteGroup = 2;
        pad.triggerMode = cs::DrumTriggerMode::Gate;
        pad.padNote = 42;

        const auto temp = testTempDir()
                              .getChildFile ("chordstudio_roundtrip.xpm");

        juce::String error;
        check (cs::exportXpm (program, temp, "RoundTrip", error), "export .xpm");

        cs::DrumProgramSettings restored;
        check (cs::importXpm (temp, restored, error), "re-import exported .xpm");

        const auto& r = restored.pads[3];
        check (r.layer.sampleName == "Snare Test", "roundtrip sampleName");
        check (r.layer.samplePath == "C:/samples/snare.wav", "roundtrip samplePath");
        check (r.layer.active, "roundtrip layer active");
        check (r.padNote == 42, "roundtrip pad note");
        check (r.muteGroup == 2, "roundtrip mute group");
        check (r.triggerMode == cs::DrumTriggerMode::Gate, "roundtrip trigger mode");
        check (r.pitch == 2, "roundtrip pad pitch");
        check (std::fabs (r.volume - 0.75f) < 0.001f, "roundtrip pad volume");
        check (std::fabs (r.pan - 0.4f) < 0.001f, "roundtrip pad pan");
        check (r.layer.velStart == 10 && r.layer.velEnd == 100, "roundtrip velocity range");
        check (r.layer.direction == 1, "roundtrip direction");
        check (restored.pads[0].padNote == cs::defaultPadNote (0), "roundtrip default note map intact");

        temp.deleteFile();
    }

    // 2b. Velocity layers survive an .xpm round-trip. MPC pads carry four
    //     layers; before this, layers 2..4 were silently discarded on import.
    {
        auto program = cs::makeDefaultDrumProgram();
        program.pads[5].layer.active = true;
        program.pads[5].layer.sampleName = "Hard";
        program.pads[5].layer.velStart = 100;
        program.pads[5].layer.velEnd = 127;
        program.pads[5].layer.loop = true;
        program.pads[5].layer.loopMode = 1;             // ping-pong
        program.pads[5].layer.loopCrossfadeSamples = 64;
        program.pads[5].layer.attackMs = 5.0;
        program.pads[5].layer.releaseMs = 120.0;
        program.pads[5].altLayers[1].active = true;
        program.pads[5].altLayers[1].sampleName = "Soft";
        program.pads[5].altLayers[1].velStart = 0;
        program.pads[5].altLayers[1].velEnd = 99;

        const auto temp = testTempDir()
                              .getChildFile ("chordstudio_layers.xpm");
        juce::String error;
        check (cs::exportXpm (program, temp, "Layers", error), "export .xpm with layers");

        cs::DrumProgramSettings restored;
        check (cs::importXpm (temp, restored, error), "re-import layered .xpm");
        check (restored.pads[5].layer.sampleName == "Hard", "xpm layer 1 name round-trips");
        check (restored.pads[5].altLayers[1].active
                   && restored.pads[5].altLayers[1].sampleName == "Soft",
               "xpm layer 3 name round-trips (previously discarded)");
        check (restored.pads[5].altLayers[1].velStart == 0
                   && restored.pads[5].altLayers[1].velEnd == 99,
               "xpm layer 3 velocity window round-trips");
        check (restored.pads[5].layer.loop && restored.pads[5].layer.loopMode == 1,
               "xpm loop + ping-pong mode round-trip");
        check (restored.pads[5].layer.loopCrossfadeSamples == 64,
               "xpm loop crossfade round-trips");
        check (restored.pads[5].layer.attackMs > 4.9 && restored.pads[5].layer.releaseMs > 119.0,
               "xpm amp envelope times round-trip");
        temp.deleteFile();
    }

    // 2c. A ping-pong loop keeps sounding past the sample end; a one-shot stops.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 480);
        sample->buffer.clear();

        for (int i = 0; i < 480; ++i)
            sample->buffer.setSample (0, i,
                                      0.5f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / 48000.0f));

        auto program = cs::makeDefaultDrumProgram();
        program.pads[0].layer.active = true;
        program.pads[0].layer.loop = true;
        program.pads[0].layer.loopMode = 1;             // ping-pong
        program.pads[0].layer.loopStart = 0;
        program.pads[0].layer.loopEnd = 479;
        program.pads[0].layer.loopCrossfadeSamples = 32;
        engine->setProgram (program);
        engine->setSample (0, sample);
        engine->triggerPad (0, 1.0f);

        juce::AudioBuffer<float> bus (2, 256);

        for (int i = 0; i < 200; ++i)
        {
            bus.clear();
            engine->render (bus, 256);
        }

        check (engine->activeVoices() >= 1,
               "ping-pong loop keeps the voice alive past the sample end");
    }

    // 3. Render a loaded one-shot, and swap the program while rendering.
    //    DrumEngine is large (~290 KB: 8 pattern banks of 64x64 steps), so it
    //    lives on the heap -- stacking it overflowed the 1 MB test thread stack.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 4800);
        sample->buffer.clear();

        for (int i = 0; i < 4800; ++i)
            sample->buffer.setSample (0, i,
                                      0.5f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / 48000.0f));

        engine->setSample (0, sample);
        engine->triggerPad (0, 1.0f);

        juce::AudioBuffer<float> bus (2, 256);
        bus.clear();
        engine->render (bus, 256);

        check (engine->activeVoices() >= 1, "voice is active after a pad trigger");
        check (bus.getMagnitude (0, 256) > 0.0f, "drum bus produced signal");

        // Concurrent program/sample publication against the audio-thread render.
        std::atomic<bool> stop { false };
        std::thread publisher ([&engine, &stop]
        {
            int n = 0;

            while (! stop.load())
            {
                auto program = engine->programCopy();
                program.pads[1].muteGroup = 1 + (n % 4);
                program.pads[1].volume = 0.5f;
                engine->setProgram (program);
                engine->triggerPad (1, 0.8f);
                ++n;
            }
        });

        for (int i = 0; i < 3000; ++i)
        {
            bus.clear();
            engine->render (bus, 256);
        }

        stop = true;
        publisher.join();

        check (true, "survived concurrent program swap + render without crashing");
    }

    // 3b. Pad mute and pad solo gate the trigger. Pad `solo` round-tripped
    //     through .csk/.xpm and showed in the state payload for a long time
    //     while the engine ignored it entirely -- a pad marked solo changed
    //     nothing. Pad mute was honoured, so the asymmetry was the bug.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 48000);
        sample->buffer.clear();

        for (int i = 0; i < 48000; ++i)
            sample->buffer.setSample (0, i,
                                      0.5f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / 48000.0f));

        engine->setSample (0, sample);
        engine->setSample (1, sample);

        juce::AudioBuffer<float> bus (2, 256);

        // Triggers are queued and drained by render(), so every case renders
        // one block before counting voices.
        const auto voicesAfter = [&engine, &bus] (std::initializer_list<int> pads)
        {
            engine->allNotesOff();
            bus.clear();
            engine->render (bus, 256);   // consumes the panic

            for (int pad : pads)
                engine->triggerPad (pad, 1.0f);

            bus.clear();
            engine->render (bus, 256);
            return engine->activeVoices();
        };

        auto program = engine->programCopy();
        program.pads[0].layer.active = true;
        program.pads[1].layer.active = true;
        engine->setProgram (program);

        check (voicesAfter ({ 0, 1 }) == 2, "both pads sound when nothing is muted or soloed");

        program = engine->programCopy();
        program.pads[0].mute = true;
        engine->setProgram (program);
        check (voicesAfter ({ 0 }) == 0, "a muted pad does not start a voice");
        check (voicesAfter ({ 1 }) == 1, "muting one pad leaves the others alone");

        program = engine->programCopy();
        program.pads[0].mute = false;
        program.pads[0].solo = true;
        engine->setProgram (program);
        check (voicesAfter ({ 0 }) == 1, "a soloed pad sounds");
        check (voicesAfter ({ 1 }) == 0, "an un-soloed pad is silenced while another pad is soloed");
        check (voicesAfter ({ 0, 1 }) == 1, "only the soloed pad sounds when both are hit");

        program = engine->programCopy();
        program.pads[1].solo = true;
        engine->setProgram (program);
        check (voicesAfter ({ 0, 1 }) == 2, "two soloed pads both sound");

        program = engine->programCopy();
        program.pads[0].solo = false;
        program.pads[1].solo = false;
        engine->setProgram (program);
        check (voicesAfter ({ 0, 1 }) == 2, "clearing solo restores every pad");

        // Mute wins over solo, as it does on the hardware.
        program = engine->programCopy();
        program.pads[0].mute = true;
        program.pads[0].solo = true;
        engine->setProgram (program);
        check (voicesAfter ({ 0 }) == 0, "mute takes precedence over solo on the same pad");
    }

    // 4. Malformed input degrades to an error, never a crash or a throw. The
    //    .xpm/.csk parsers are untrusted-input boundaries (Phase 1c); this is
    //    the corpus that proves it.
    {
        const auto dir = testTempDir()
                             .getChildFile ("chordstudio_malformed_input");
        dir.createDirectory();

        auto write = [&dir] (const char* name, const char* bytes, int numBytes)
        {
            auto f = dir.getChildFile (name);
            f.replaceWithData (bytes, (size_t) numBytes);
            return f;
        };

        cs::DrumProgramSettings prog;
        juce::String error;

        // 4a. Missing file.
        check (! cs::importXpm (dir.getChildFile ("does_not_exist.xpm"), prog, error) && error.isNotEmpty(),
               "missing .xpm rejected with error");

        // 4b. Empty file.
        auto empty = write ("empty.xpm", "", 0);
        check (! cs::importXpm (empty, prog, error) && error.isNotEmpty(),
               "empty .xpm rejected with error");

        // 4c. Binary garbage.
        const char garbage[] = "\x00\x01\x02 not xml at all \xff\xfe\x7f";
        auto g = write ("garbage.xpm", garbage, (int) sizeof (garbage) - 1);
        check (! cs::importXpm (g, prog, error) && error.isNotEmpty(),
               "garbage .xpm rejected with error");

        // 4d. Well-formed XML but the wrong root element.
        const char wrong[] = "<NotAProgram><x/></NotAProgram>";
        auto w = write ("wrong.xpm", wrong, (int) sizeof (wrong) - 1);
        check (! cs::importXpm (w, prog, error),
               "non-Program .xpm rejected");

        // 4e. Truncated XML (unclosed elements).
        const char trunc[] = "<Program><Instruments><Instrument><Volume>0.5";
        auto t = write ("trunc.xpm", trunc, (int) sizeof (trunc) - 1);
        check (! cs::importXpm (t, prog, error),
               "truncated .xpm rejected");

        // 4f. The same inputs against the .csk loader. DrumKitData is large, so
        //     it lives on the heap rather than the test's stack.
        auto kit = std::make_unique<cs::DrumKitData>();
        check (! cs::loadDrumKit (g, *kit, error) && error.isNotEmpty(),
               "garbage .csk rejected with error");
        check (! cs::loadDrumKit (w, *kit, error),
               "non-kit .csk rejected");
        check (! cs::loadDrumKit (empty, *kit, error),
               "empty .csk rejected");

        // 4g. Size cap: a file over the 32MB limit is refused without parsing,
        //     for both formats.
        {
            juce::MemoryBlock block (33 * 1024 * 1024);
            block.fillWith (0);

            const auto hugeCsk = dir.getChildFile ("huge.csk");
            hugeCsk.replaceWithData (block.getData(), block.getSize());
            check (! cs::loadDrumKit (hugeCsk, *kit, error) && error.isNotEmpty(),
                   "oversized .csk rejected with error");
            hugeCsk.deleteFile();

            const auto hugeXpm = dir.getChildFile ("huge.xpm");
            hugeXpm.replaceWithData (block.getData(), block.getSize());
            check (! cs::importXpm (hugeXpm, prog, error) && error.isNotEmpty(),
                   "oversized .xpm rejected with error");
            hugeXpm.deleteFile();
        }

        // 4h. Over-deep nesting is refused before JUCE's recursive XML parser
        //     can overflow the stack (the byte-size cap alone does not help).
        {
            const auto deep = juce::String::repeatedString ("<a>", 50000);
            const auto bytes = (int) deep.getNumBytesAsUTF8();
            const auto nested = write ("nested.xpm", deep.toRawUTF8(), bytes);
            check (! cs::importXpm (nested, prog, error) && error.isNotEmpty(),
                   "over-deep .xpm rejected without crashing");

            const auto nestedKit = write ("nested.csk", deep.toRawUTF8(), bytes);
            check (! cs::loadDrumKit (nestedKit, *kit, error) && error.isNotEmpty(),
                   "over-deep .csk rejected without crashing");

            // A ">" inside a single-quoted attribute must not be read as the tag
            // terminator: that would mark the element self-closing and hide
            // nesting from the depth guard.
            check (cs::safe::xmlDepthExceeds ("<a x='/>'><a x='/>'>", 1),
                   "single-quoted '>' does not hide nesting");
        }

        // 4g. Mutation sweep (checklist V5): deterministic mutants of a valid .xpm and .csk --
        //     truncated at every 1/41, doubled, 1 MB of junk, random byte edits, numeric extremes.
        //     Every call must return (no throw, no hang); every rejection carries a message;
        //     whatever is accepted must export/save and load again.
        {
            cs::test::AssertionCounter::HostileInputScope hostile;   // JUCE's XML parser jasserts on junk

            const auto readSeed = [] (const juce::File& f)
            {
                juce::MemoryBlock b;
                f.loadFileAsData (b);
                return std::string (static_cast<const char*> (b.getData()), b.getSize());
            };

            cs::DrumProgramSettings seedProgram;
            seedProgram.pads[0].volume = 0.8f;
            seedProgram.pads[0].pitch = 3;
            seedProgram.pads[1].pan = 0.25f;
            seedProgram.pads[1].polyphony = 4;
            const auto xpmSeedFile = dir.getChildFile ("matrix_seed.xpm");
            juce::String seedError;
            check (cs::exportXpm (seedProgram, xpmSeedFile, "Matrix", seedError), "matrix: .xpm seed exported");
            const auto xpmSeed = readSeed (xpmSeedFile);

            auto seedKit = std::make_unique<cs::DrumKitData>();
            seedKit->program = seedProgram;
            const auto cskSeedFile = dir.getChildFile ("matrix_seed.csk");
            check (cs::saveDrumKit (*seedKit, cskSeedFile, seedError), "matrix: .csk seed saved");
            const auto cskSeed = readSeed (cskSeedFile);

            struct Totals { int accepted = 0, rejected = 0, thrown = 0, silent = 0, unstable = 0, worstIndex = -1; double worstMs = 0.0; };
            const auto run = [&] (const std::string& seed, bool isKit)
            {
                Totals t;
                cs::test::MutantRng rng { isKit ? 0xBADC0DEu : 0xFEEDFACEu };
                const auto file = dir.getChildFile (isKit ? "matrix_mutant.csk" : "matrix_mutant.xpm");
                const auto again = dir.getChildFile (isKit ? "matrix_again.csk" : "matrix_again.xpm");
                auto kitOut = std::make_unique<cs::DrumKitData>();

                int index = -1;

                for (const auto& m : cs::test::mutantsOf (seed, rng, 150))
                {
                    ++index;
                    file.replaceWithData (m.data(), m.size());
                    juce::String e;
                    const auto started = std::chrono::steady_clock::now();

                    try
                    {
                        bool ok = false;
                        cs::DrumProgramSettings p;

                        if (isKit)
                            ok = cs::loadDrumKit (file, *kitOut, e);
                        else
                            ok = cs::importXpm (file, p, e);

                        if (ok)
                        {
                            ++t.accepted;
                            juce::String e2;
                            bool again2 = false;

                            if (isKit)
                            {
                                auto reloaded = std::make_unique<cs::DrumKitData>();
                                again2 = cs::saveDrumKit (*kitOut, again, e2) && cs::loadDrumKit (again, *reloaded, e2);
                            }
                            else
                            {
                                cs::DrumProgramSettings q;
                                again2 = cs::exportXpm (p, again, "Again", e2) && cs::importXpm (again, q, e2);
                            }

                            if (! again2)
                                ++t.unstable;
                        }
                        else
                        {
                            ++t.rejected;
                            if (e.isEmpty())
                                ++t.silent;
                        }
                    }
                    catch (...) { ++t.thrown; }

                    const auto took = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - started).count();

                    if (took > t.worstMs)
                    {
                        t.worstMs = took;
                        t.worstIndex = index;
                    }
                }

                file.deleteFile();
                again.deleteFile();
                return t;
            };

            for (const bool isKit : { false, true })
            {
                const std::string label = isKit ? ".csk" : ".xpm";
                const auto t0 = std::chrono::steady_clock::now();
                const auto sweep = run (isKit ? cskSeed : xpmSeed, isKit);
                const auto ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
                std::printf ("  (%s sweep: %d accepted, %d rejected, %.0f ms; worst mutant #%d took %.0f ms)\n",
                             label.c_str(), sweep.accepted, sweep.rejected, ms, sweep.worstIndex, sweep.worstMs);
                check (sweep.thrown == 0, (label + " sweep: no mutant throws").c_str());
                check (sweep.rejected > 0, (label + " sweep: hostile input is rejected").c_str());
                check (sweep.silent == 0, (label + " sweep: every rejection carries a message").c_str());
                check (sweep.unstable == 0, (label + " sweep: everything accepted saves and loads again").c_str());
                // A hang is one mutant that never returns, not a slow total: sanitizer
                // builds run this sweep ~100x slower than a plain build (worst single
                // mutant ~2.5 s under TSan), which tripped the old 120 s total cap.
                check (sweep.worstMs < 20000.0, (label + " sweep: no mutant makes the loader hang").c_str());
                (void) ms;
            }
        }

        dir.deleteRecursively();
    }

    // 5. .csk save -> load round-trip preserves the modelled fields.
    {
        auto kit = std::make_unique<cs::DrumKitData>();
        kit->program = cs::makeDefaultDrumProgram();
        kit->program.pads[2].layer.sampleName = "Kit Snare";
        kit->program.pads[2].padNote = 40;
        kit->program.pads[2].volume = 0.6f;
        kit->program.pads[2].altLayers[0].active = true;
        kit->program.pads[2].altLayers[0].sampleName = "Soft Snare";
        kit->program.pads[2].altLayers[0].velStart = 0;
        kit->program.pads[2].altLayers[0].velEnd = 60;
        kit->program.pads[2].altLayers[0].loop = true;
        kit->program.pads[2].altLayers[0].loopMode = 1;
        kit->program.pads[2].altLayers[0].loopCrossfadeSamples = 32;
        kit->program.pads[2].altLayers[0].attackMs = 3.0;
        kit->program.pads[2].altLayers[0].releaseMs = 90.0;
        kit->samplePaths[2][0] = "Kit_[KitData]/03_snare.wav";
        kit->samplePaths[2][1] = "Kit_[KitData]/03_L2_soft.wav";
        kit->samplePaths[3][0] = "C:/absolute/escape.wav";   // dropped on save
        kit->patterns[0].setLength (32);
        kit->patterns[0].setStep (2, 3, true, 0.8f);
        kit->chain = { 0, 1, 0 };
        kit->chainMode = true;

        const auto file = testTempDir()
                              .getChildFile ("chordstudio_roundtrip.csk");

        juce::String error;
        check (cs::saveDrumKit (*kit, file, error), "save .csk");

        auto restored = std::make_unique<cs::DrumKitData>();
        check (cs::loadDrumKit (file, *restored, error), "re-load .csk");
        check (restored->program.pads[2].layer.sampleName == "Kit Snare", "csk roundtrip sample name");
        check (restored->program.pads[2].altLayers[0].active
                   && restored->program.pads[2].altLayers[0].sampleName == "Soft Snare",
               "csk roundtrip alt layer name");
        check (restored->program.pads[2].altLayers[0].velStart == 0
                   && restored->program.pads[2].altLayers[0].velEnd == 60,
               "csk roundtrip alt layer velocity window");
        check (restored->program.pads[2].altLayers[0].loop
                   && restored->program.pads[2].altLayers[0].loopMode == 1
                   && restored->program.pads[2].altLayers[0].loopCrossfadeSamples == 32,
               "csk roundtrip alt layer loop mode + crossfade");
        check (restored->program.pads[2].altLayers[0].attackMs > 2.9
                   && restored->program.pads[2].altLayers[0].releaseMs > 89.0,
               "csk roundtrip alt layer amp envelope");
        check (restored->program.pads[2].padNote == 40, "csk roundtrip pad note");
        check (std::fabs (restored->program.pads[2].volume - 0.6f) < 0.01f, "csk roundtrip volume");
        check (restored->patterns[0].length() == 32, "csk roundtrip pattern length");
        check (restored->patterns[0].stepVelocity (2, 3) > 0.0f, "csk roundtrip step present");
        check (restored->chain == kit->chain, "csk roundtrip chain");
        check (restored->chainMode, "csk roundtrip chain mode");
        check (restored->samplePaths[2][0] == kit->samplePaths[2][0],
               "csk roundtrip primary layer sample path");
        check (restored->samplePaths[2][1] == kit->samplePaths[2][1],
               "csk roundtrip alt layer sample path");
        check (restored->samplePaths[3][0].empty(),
               "absolute sample path is not serialized into a kit");

        file.deleteFile();
    }

    // 7. FUNCTIONAL: the sampler's primary job is to play the sample it was
    //    given, at the right rate/offset/direction, and to pick a velocity
    //    layer. These assert the rendered AUDIO, not engine state.
    {
        constexpr int kLen = 4096;

        auto ramp = [] (int len)
        {
            auto s = std::make_shared<cs::Sample>();
            s->sampleRate = 48000.0;
            s->buffer.setSize (1, len);

            for (int i = 0; i < len; ++i)
                s->buffer.setSample (0, i, (float) i / (float) len - 0.5f);

            return s;
        };

        // A pad on a clean playback path: gain 1, pad and channel 0 panned hard
        // left, no pitch shift, instant attack.
        auto cleanProgram = []
        {
            auto program = cs::makeDefaultDrumProgram();
            auto& pad = program.pads[0];
            pad.layer.active = true;
            pad.layer.velStart = 0;
            pad.layer.velEnd = 127;
            pad.layer.attackMs = 0.0;
            pad.volume = 1.0f;
            pad.pan = 0.0f;
            program.channels[pad.outputChannel].volume = 1.0f;
            program.channels[pad.outputChannel].pan = 0.0f;
            return program;
        };

        auto makeEngine = [] (const cs::DrumProgramSettings& program)
        {
            auto engine = std::make_unique<cs::DrumEngine>();
            engine->prepare (48000.0, 256);
            engine->setProgram (program);
            return engine;
        };

        juce::AudioBuffer<float> bus (2, 256);

        // 7a. Forward playback is sample-accurate: out[i] == src[i].
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->triggerPad (0, 1.0f);
            bus.clear();
            engine->render (bus, 256);

            float maxErr = 0.0f;

            for (int i = 0; i < 256; ++i)
                maxErr = std::max (maxErr, std::fabs (bus.getSample (0, i)
                                                     - ((float) i / (float) kLen - 0.5f)));

            check (maxErr < 1e-4f, "plays the sample data sample-accurately (forward)");
        }

        // 7b. Trim: playback starts at SampleStart.
        {
            auto program = cleanProgram();
            program.pads[0].layer.sampleStart = 1000;
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->triggerPad (0, 1.0f);
            bus.clear();
            engine->render (bus, 256);

            float maxErr = 0.0f;

            for (int i = 0; i < 256; ++i)
                maxErr = std::max (maxErr, std::fabs (bus.getSample (0, i)
                                                     - ((float) (1000 + i) / (float) kLen - 0.5f)));

            check (maxErr < 1e-4f, "honours SampleStart trim when rendering");
        }

        // 7c. Reverse: playback starts at the last sample and runs backwards.
        {
            auto program = cleanProgram();
            program.pads[0].layer.direction = 1;
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->triggerPad (0, 1.0f);
            bus.clear();
            engine->render (bus, 256);

            float maxErr = 0.0f;

            for (int i = 0; i < 256; ++i)
                maxErr = std::max (maxErr, std::fabs (bus.getSample (0, i)
                                                     - ((float) (kLen - 1 - i) / (float) kLen - 0.5f)));

            check (maxErr < 1e-4f, "plays the sample reversed");
        }

        // 7d. Ping-pong loop reverses direction at the loop end.
        {
            auto program = cleanProgram();
            auto& pad = program.pads[0];
            pad.layer.loop = true;
            pad.layer.loopMode = 1;         // ping-pong
            pad.layer.loopStart = 0;
            pad.layer.loopEnd = 255;
            pad.layer.loopCrossfadeSamples = 0;
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->triggerPad (0, 1.0f);

            // One call spanning the turnaround: render() handles n > maxBlock
            // internally, so the whole 768 samples land in this buffer.
            juce::AudioBuffer<float> longBus (2, 768);
            longBus.clear();
            engine->render (longBus, 768);

            // Sample 200 is on the way up; sample 400 is after the turnaround.
            check (longBus.getSample (0, 200) > longBus.getSample (0, 0)
                       && longBus.getSample (0, 400) < longBus.getSample (0, 200),
                   "ping-pong loop reverses direction at the loop end");
        }

        // 7d2. A sustain loop with loopStart > start plays its head through
        //      once before looping (it used to wrap on the first sample).
        {
            auto program = cleanProgram();
            auto& pad = program.pads[0];
            pad.layer.loop = true;
            pad.layer.loopMode = 0;
            pad.layer.loopStart = 1000;
            pad.layer.loopEnd = 1500;
            pad.layer.loopCrossfadeSamples = 0;
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->triggerPad (0, 1.0f);

            juce::AudioBuffer<float> longBus (2, 2048);
            longBus.clear();
            engine->render (longBus, 2048);

            float headErr = 0.0f;
            for (int i = 0; i < 1000; ++i)
                headErr = std::max (headErr, std::fabs (longBus.getSample (0, i)
                                                       - ((float) i / (float) kLen - 0.5f)));
            check (headErr < 1e-4f, "loop: the head before loopStart plays once, sample-accurately");

            // After the head it stays inside [loopStart, loopEnd).
            bool inLoop = true;
            for (int i = 1600; i < 2048; ++i)
            {
                const float v = longBus.getSample (0, i);
                inLoop = inLoop && v >= (1000.0f / (float) kLen - 0.5f) - 1e-3f
                                && v <= (1500.0f / (float) kLen - 0.5f) + 1e-3f;
            }
            check (inLoop, "loop: after the head the voice cycles inside the loop region");
        }

        // 7d3. Loading new audio resets the layer region; editing remaps it.
        {
            auto program = cleanProgram();
            auto& l = program.pads[0].layer;
            l.sampleStart = 1000; l.sampleEnd = 2000; l.sliceStart = 1000; l.sliceEnd = 2000;
            l.sliceIndex = 3; l.loopStart = 1200; l.loopEnd = 1800; l.offset = 40;
            auto engine = makeEngine (program);

            engine->remapLayerRegion (0, 0, 500, 3000, 2.0, false, 5000);
            auto a = engine->programCopy().pads[0].layer;
            check (a.sampleStart == 1000 && a.sampleEnd == 3000 && a.sliceStart == 1000 && a.sliceEnd == 3000
                       && a.loopStart == 1400 && a.loopEnd == 2600 && a.offset == 80,
                   "edit remap: trim + 2x stretch moves region, loop and offset with the audio");

            engine->setProgram (program);
            engine->remapLayerRegion (0, 0, 0, 4000, 1.0, true, 4000);
            auto b = engine->programCopy().pads[0].layer;
            check (b.sampleStart == 2000 && b.sampleEnd == 3000 && b.loopStart == 2200 && b.loopEnd == 2800,
                   "edit remap: reverse mirrors region and loop");

            engine->setProgram (program);
            engine->remapLayerRegion (0, 0, 2500, 3000, 1.0, false, 500);
            auto c = engine->programCopy().pads[0].layer;
            check (c.sampleStart == 0 && c.sampleEnd == -1 && c.sliceIndex == 129 && c.loopEnd == -1,
                   "edit remap: a trim that removes the region resets it to the whole sample");

            engine->setProgram (program);
            engine->resetLayerRegion (0, 0);
            auto d = engine->programCopy().pads[0].layer;
            check (d.sampleStart == 0 && d.sampleEnd == -1 && d.sliceStart == 0 && d.sliceEnd == -1
                       && d.sliceIndex == 129 && d.loopStart == 0 && d.loopEnd == -1 && d.offset == 0,
                   "new sample on a pad: region, slice, loop and offset reset");
        }

        // 7d4. An edited sample no longer claims its source file (a kit save
        //      must write the edit out instead of referencing the original).
        {
            auto source = ramp (kLen);
            auto withPath = std::make_shared<cs::Sample> (*source);
            withPath->sourcePath = "C:/kits/Kit_[KitData]/05_Kick.wav";
            cs::SampleEditOptions ops;
            ops.normalize = true;
            auto edited = cs::applySampleEdit (*withPath, ops);
            check (edited != nullptr && edited->sourcePath.isEmpty(),
                   "edited sample drops the source file path");
        }

        // 7d5. Manual chop: >128 markers in any order still keep the head of
        //      the sample; a leading sliver merges forward instead of vanishing.
        {
            auto s = ramp (kLen);
            auto longRamp = ramp (48000);
            cs::ChopOptions many;
            many.mode = cs::ChopMode::Manual;
            many.snapToZero = false;
            for (int m = 200; m >= 1; --m)
                many.markers.push_back (m * 200);
            const auto slices = cs::chopSample (*longRamp, many);
            check (slices.size() == 128 && slices.front().start == 0 && slices.back().start == 127 * 200,
                   "manual chop with 200 unsorted markers keeps slice 1 at the sample start");

            cs::ChopOptions sliver;
            sliver.mode = cs::ChopMode::Manual;
            sliver.snapToZero = false;
            sliver.markers = { 10, kLen / 2 };
            const auto merged = cs::chopSample (*s, sliver);
            check (merged.size() == 2 && merged[0].start == 0 && merged[0].end == kLen / 2,
                   "a leading sliver shorter than the minimum merges into the next slice");
        }

        // 7d6. Triggers are handled in time order, not queue order: a later-
        //      queued hit due earlier must not choke one due later (it used
        //      to kill the not-yet-started voice).
        {
            auto program = cleanProgram();
            program.pads[0].muteGroup = 1;
            program.pads[1] = program.pads[0];
            program.pads[1].muteGroup = 1;
            auto engine = makeEngine (program);

            auto dc = [] (float value)
            {
                auto s = std::make_shared<cs::Sample>();
                s->sampleRate = 48000.0;
                s->buffer.setSize (1, 4800);
                for (int i = 0; i < 4800; ++i) s->buffer.setSample (0, i, value);
                return s;
            };

            engine->setSample (0, dc (0.5f));
            engine->setSample (1, dc (-0.5f));
            engine->triggerPadAt (0, 1.0f, 400);   // queued first, due later
            engine->triggerPadAt (1, 1.0f, 50);    // queued second, due earlier
            juce::AudioBuffer<float> out (2, 512);
            out.clear();
            engine->render (out, 512);
            check (out.getSample (0, 100) < -0.01f && out.getSample (0, 480) > 0.01f,
                   "hits run in time order: the later hit chokes the earlier one, not the reverse");
        }

        // 7d7. Live recording: placed where it was heard (output latency),
        //      one undo step per take, no double hit when quantized forward,
        //      Time Correct off keeps the timing as nudge.
        {
            // 120 BPM at 48 kHz: 0.04 ticks/sample, a 1/16 step is 240 ticks.
            auto setup = [&] (int blocks, int latency, int quantize)
            {
                auto program = cleanProgram();
                program.pads[1] = program.pads[0];
                auto engine = makeEngine (program);
                engine->setSample (0, ramp (kLen));
                engine->setSample (1, ramp (kLen));
                engine->setOutputLatencySamples (latency);
                engine->setRecordQuantize (quantize);
                engine->setStep (1, 8, true, 0.8f);          // an earlier explicit edit
                engine->setSequencerTempo (120.0);
                engine->setSequencerPlaying (true);
                engine->setSequencerRecording (true);
                juce::AudioBuffer<float> out (2, 512);

                for (int b = 0; b < blocks; ++b)
                {
                    out.clear();
                    engine->render (out, 512);
                }

                return engine;
            };

            {
                // Last block started at tick 225.3 (end 245.8). With 100 ms of
                // output latency the listener was at tick ~33: step 0, not 1.
                auto engine = setup (12, 4800, 1);
                engine->recordHit (0, 0.9f, juce::Time::getMillisecondCounterHiRes());
                check (engine->stepOn (0, 0) && ! engine->stepOn (0, 1),
                       "live record compensates output latency (lands on the heard step)");

                check (engine->undo() && ! engine->stepOn (0, 0) && engine->stepOn (1, 8),
                       "undo removes the take but keeps the edit before it");
            }

            {
                // Heard at tick ~204.8, render already at 225.3; nearest step is
                // 1 (tick 240), still ahead: it must not fire again this pass.
                auto engine = setup (11, 0, 1);
                engine->recordHit (0, 0.9f, juce::Time::getMillisecondCounterHiRes());
                const auto before = engine->handledTriggers();
                juce::AudioBuffer<float> out (2, 512);

                for (int b = 0; b < 3; ++b)
                {
                    out.clear();
                    engine->render (out, 512);
                }

                check (engine->stepOn (0, 1) && engine->handledTriggers() == before,
                       "a hit quantized forward is not played a second time on the same pass");

                // A full pattern later (16 steps = 3840 ticks = 96000 samples) it plays.
                for (int b = 0; b < 190; ++b)
                {
                    out.clear();
                    engine->render (out, 512);
                }

                check (engine->handledTriggers() > before, "the recorded step plays on the next pass");
            }

            {
                auto engine = setup (11, 0, 0);
                engine->recordHit (0, 0.9f, juce::Time::getMillisecondCounterHiRes());
                check (engine->stepOn (0, 1) && engine->stepNudge (0, 1) < -20 && engine->stepNudge (0, 1) > -50,
                       "Time Correct off records the exact timing as nudge");
            }
        }

        // 7d8. Picking a pattern while playing waits for the end of the current
        //      one; leaving chain mode hands playback back to the selection.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSequencerTempo (120.0);
            engine->setSequencerPlaying (true);
            juce::AudioBuffer<float> out (2, 512);

            for (int b = 0; b < 20; ++b) { out.clear(); engine->render (out, 512); }

            engine->selectPattern (1);
            out.clear();
            engine->render (out, 512);
            check (engine->playingPatternIndex() == 0, "pattern switch is queued, not immediate");

            // 16 steps = 96000 samples; play past the end.
            for (int b = 0; b < 190; ++b) { out.clear(); engine->render (out, 512); }
            check (engine->playingPatternIndex() == 1, "queued pattern starts at the end of the current one");

            engine->setSequencerPlaying (false);
            engine->setChain ({ 2, 3 });
            engine->setChainMode (true);
            engine->setSequencerPlaying (true);
            out.clear();
            engine->render (out, 512);
            const bool chained = engine->playingPatternIndex() == 2;
            engine->setSequencerPlaying (false);
            engine->setChainMode (false);
            check (chained && engine->playingPatternIndex() == engine->currentPatternIndex(),
                   "leaving chain mode plays the selected pattern again");
        }

        // 7d9. Whole-bar lengths; a Time Correct change keeps hit timing.
        {
            cs::StepSequencer seq;
            seq.setLength (20);
            check (seq.length() == 32, "pattern length rounds up to whole bars");
            seq.setLength (16);
            seq.setStep (0, 4, true, 0.9f);    // beat 2 (tick 960)
            seq.setStep (1, 1, true, 0.9f);    // tick 240
            seq.setStepsPerBeat (3);          // 1/8T: steps of 320 ticks
            check (seq.length() == 12, "grid change keeps one bar (12 steps at 1/8T)");
            check (seq.stepOn (0, 3) && seq.stepNudge (0, 3) == 0,
                   "grid change: a beat hit stays on the beat");
            check (seq.stepOn (1, 1) && seq.stepNudge (1, 1) == -80,
                   "grid change: an off-grid hit keeps its time as nudge");
        }

        // 7d10. 16 Levels locks are recorded and replayed; Gate pads get a
        //       note-off at the step's gate length.
        {
            auto sine = [] (double hz, int len)
            {
                auto s = std::make_shared<cs::Sample>();
                s->sampleRate = 48000.0;
                s->buffer.setSize (1, len);
                for (int i = 0; i < len; ++i)
                    s->buffer.setSample (0, i, 0.5f * (float) std::sin (2.0 * 3.141592653589793 * hz * i / 48000.0));
                return s;
            };

            auto crossings = [] (const juce::AudioBuffer<float>& b, int from, int to)
            {
                int c = 0;
                for (int i = from + 1; i < to; ++i)
                    if (b.getSample (0, i - 1) < 0.0f && b.getSample (0, i) >= 0.0f) ++c;
                return c;
            };

            // Record: a 16 Levels hit (Tune +12) stores the lock on its step.
            {
                auto program = cleanProgram();
                auto engine = makeEngine (program);
                engine->setSample (0, sine (1000.0, 48000));
                engine->setSequencerTempo (120.0);
                engine->setSequencerPlaying (true);
                engine->setSequencerRecording (true);
                juce::AudioBuffer<float> out (2, 512);
                out.clear();
                engine->render (out, 512);
                cs::DrumEngine::HitMods mods;
                mods.tuneSemis = 12.0f;
                engine->triggerPadWith (0, 0.9f, mods);
                const auto& pat = engine->patternSet()[0];
                bool locked = false;
                for (int s = 0; s < pat.length(); ++s)
                    locked = locked || (pat.stepOn (0, s) && std::abs (pat.stepMods (0, s).tuneSemis - 12.0f) < 0.5f);
                check (locked, "a 16 Levels hit records its tune lock on the step");
            }

            // Replay: step 0 with a +12 lock plays an octave up.
            {
                auto program = cleanProgram();
                auto engine = makeEngine (program);
                engine->setSample (0, sine (1000.0, 48000));
                cs::StepSequencer pat;
                pat.setStep (0, 0, true, 1.0f);
                cs::StepMods lock;
                lock.tuneSemis = 12.0f;
                pat.setStepMods (0, 0, lock);
                engine->setPattern (0, pat);
                engine->setSequencerTempo (120.0);
                engine->setSequencerPlaying (true);
                juce::AudioBuffer<float> out (2, 4800);
                out.clear();
                engine->render (out, 4800);
                const int c = crossings (out, 0, 4800);   // 1000 Hz -> ~100, 2000 Hz -> ~200
                check (c > 180 && c < 220, ("a tune-locked step plays at its lock (" + std::to_string (c) + " crossings)").c_str());
            }

            // Gate: the voice ends after the step's gate length.
            {
                auto program = cleanProgram();
                program.pads[0].triggerMode = cs::DrumTriggerMode::Gate;
                auto engine = makeEngine (program);
                auto dc = std::make_shared<cs::Sample>();
                dc->sampleRate = 48000.0;
                dc->buffer.setSize (1, 48000);
                for (int i = 0; i < 48000; ++i) dc->buffer.setSample (0, i, 0.5f);
                engine->setSample (0, dc);
                cs::StepSequencer pat;
                pat.setStep (0, 0, true, 1.0f);   // gate = one 1/16 step = 6000 samples at 120 BPM
                engine->setPattern (0, pat);
                engine->setSequencerTempo (120.0);
                engine->setSequencerPlaying (true);
                juce::AudioBuffer<float> out (2, 9000);
                out.clear();
                engine->render (out, 9000);
                check (std::abs (out.getSample (0, 3000)) > 0.01f && std::abs (out.getSample (0, 8500)) < 1e-4f,
                       "a Gate pad's step releases at its gate length");
            }
        }

        // 7d10b. Time signatures: the bar is beatsPerBar grid beats and the
        //        pattern re-rounds to whole bars in the new meter.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setPatternBeatsPerBar (3);   // 3/4
            check (engine->patternLength() == 12 && engine->patternBeatsPerBar() == 3,
                   "3/4 re-rounds a 1/16 bar to 12 steps");
            engine->setPatternLength (20);
            check (engine->patternLength() == 24, "3/4 length rounds up to whole 3/4 bars");

            engine->setPatternLength (12);       // back to one 3/4 bar
            engine->setSample (0, ramp (kLen));
            engine->setStep (0, 0, true, 0.8f);
            engine->setStep (0, 11, true, 0.8f);
            engine->setSequencerTempo (120.0);
            engine->setSequencerPlaying (true);
            const auto before = engine->handledTriggers();
            juce::AudioBuffer<float> out (2, 256);
            for (int b = 0; b < 281; ++b) { out.clear(); engine->render (out, 256); }   // < one 3/4 bar
            const auto hits = engine->handledTriggers() - before;
            check (hits == 2, ("a 3/4 bar fires both its steps in one bar (" + std::to_string (hits) + ")").c_str());
        }

        // 7d10c. Per-row mute: the row keeps its steps but the sequencer skips it.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->setStep (0, 0, true, 0.9f);
            engine->setSequencerTempo (120.0);
            engine->setRowMute (0, true);
            engine->setSequencerPlaying (true);
            const auto before = engine->handledTriggers();
            juce::AudioBuffer<float> out (2, 256);
            for (int b = 0; b < 380; ++b) { out.clear(); engine->render (out, 256); }   // > one bar
            check (engine->handledTriggers() == before, "a muted row does not fire");

            engine->setRowMute (0, false);
            const auto before2 = engine->handledTriggers();
            for (int b = 0; b < 380; ++b) { out.clear(); engine->render (out, 256); }
            check (engine->handledTriggers() > before2, "unmuting a row lets it fire again");
        }

        // 7d10d. MPC note length on a one-shot: a step length truncates the
        //        sample; a step with no length rings out to the sample end.
        {
            auto program = cleanProgram();   // pad 0 is a one-shot
            auto engine = makeEngine (program);
            auto dc = std::make_shared<cs::Sample>();
            dc->sampleRate = 48000.0;
            dc->buffer.setSize (1, 48000);
            for (int i = 0; i < 48000; ++i) dc->buffer.setSample (0, i, 0.5f);
            engine->setSample (0, dc);
            cs::StepSequencer pat;
            pat.setStep (0, 0, true, 1.0f);
            pat.setStepLength (0, 0, 120);   // 120 ticks = 3000 samples at 120 BPM
            engine->setPattern (0, pat);
            engine->setSequencerTempo (120.0);
            engine->setSequencerPlaying (true);
            juce::AudioBuffer<float> out (2, 9000);
            out.clear();
            engine->render (out, 9000);
            check (std::abs (out.getSample (0, 1500)) > 0.01f && std::abs (out.getSample (0, 8000)) < 1e-4f,
                   "a one-shot step note length truncates the sample");

            // Control: the same step with the default length rings out.
            auto engine2 = makeEngine (program);
            engine2->setSample (0, dc);
            cs::StepSequencer pat2;
            pat2.setStep (0, 0, true, 1.0f);
            engine2->setPattern (0, pat2);
            engine2->setSequencerTempo (120.0);
            engine2->setSequencerPlaying (true);
            juce::AudioBuffer<float> out2 (2, 9000);
            out2.clear();
            engine2->render (out2, 9000);
            check (std::abs (out2.getSample (0, 8000)) > 0.01f,
                   "a one-shot step with no note length rings out");
        }

        // 7d10e. Song mode: a chain entry replays its repeat count before the
        //        chain advances to the next entry.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSequencerTempo (120.0);
            engine->setChain ({ 0, 1 });
            engine->setChainRepeats ({ 2, 1 });
            engine->setChainMode (true);
            engine->setSequencerPlaying (true);
            juce::AudioBuffer<float> out (2, 256);
            // One bar = 96000 samples = 375 blocks of 256; use 380 to cross the wrap.
            for (int b = 0; b < 380; ++b) { out.clear(); engine->render (out, 256); }
            const bool first = engine->playingPatternIndex() == 0;
            for (int b = 0; b < 380; ++b) { out.clear(); engine->render (out, 256); }
            const bool second = engine->playingPatternIndex() == 1;
            check (first && second, ("a chain entry replays its repeat count before advancing ("
                                     + std::to_string (first) + "," + std::to_string (second) + ")").c_str());
        }

        // 7d10f. A transport locate re-phases the drum pattern onto the hit at
        //        the locate tick (so a locate keeps the drums in phase).
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            auto dc = std::make_shared<cs::Sample>();
            dc->sampleRate = 48000.0;
            dc->buffer.setSize (1, 4800);
            for (int i = 0; i < 4800; ++i) dc->buffer.setSample (0, i, 0.5f);
            engine->setSample (0, dc);
            cs::StepSequencer pat;
            pat.setStep (0, 4, true, 1.0f);   // step 4 = tick 960 at 1/16
            engine->setPattern (0, pat);
            engine->setSequencerTempo (120.0);
            engine->setSequencerPosition (960.0);   // locate onto the hit
            engine->setSequencerPlaying (true);
            juce::AudioBuffer<float> out (2, 256);
            out.clear();
            engine->render (out, 256);
            check (std::abs (out.getSample (0, 0)) > 0.01f,
                       "a transport locate re-phases the drum pattern onto the hit");
        }

        // 7d10g. Per-row length: a row half the pattern's length loops twice per
        //        pattern (polyrhythm), independent of the pattern wrap.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->setStep (0, 0, true, 0.9f);
            engine->setRowLength (0, 8);        // 8 steps of a 16-step pattern
            engine->setSequencerTempo (120.0);
            engine->setSequencerPlaying (true);
            const auto before = engine->handledTriggers();
            juce::AudioBuffer<float> out (2, 256);
            for (int b = 0; b < 375; ++b) { out.clear(); engine->render (out, 256); }   // one bar
            const auto hits = engine->handledTriggers() - before;
            check (hits == 2, ("a half-length row loops twice per pattern (" + std::to_string (hits) + " hits)").c_str());
        }


        // 7d11. Note repeat while recording writes its hits into the pattern;
        //       eraseStep removes a hit; pad notes map MIDI to pads.
        {
            auto program = cleanProgram();
            program.pads[5].padNote = 50;
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->setSequencerTempo (120.0);
            engine->setNoteRepeatRate (4);
            engine->setSequencerPlaying (true);
            engine->setSequencerRecording (true);
            engine->holdRepeatPad (0, 0.8f);
            juce::AudioBuffer<float> out (2, 512);

            for (int b = 0; b < 47; ++b) { out.clear(); engine->render (out, 512); }   // ~1 beat

            engine->commitRecordedRepeats();
            int on = 0;
            for (int s = 0; s < engine->patternLength(); ++s) on += engine->stepOn (0, s) ? 1 : 0;
            check (on >= 3, ("note repeat while recording is written to the pattern (" + std::to_string (on) + " steps)").c_str());

            const int firstOn = [&] { for (int s = 0; s < engine->patternLength(); ++s) if (engine->stepOn (0, s)) return s; return -1; }();
            engine->eraseStep (0, firstOn);
            check (firstOn >= 0 && ! engine->stepOn (0, firstOn), "eraseStep removes the hit under the playhead");

            check (engine->padForNote (50) == 5, "MIDI drum-channel notes resolve to pads by Pad note");
        }

        // 7d12. MIDI-thread hits are placed by arrival time inside the block.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            auto dc = std::make_shared<cs::Sample>();
            dc->sampleRate = 48000.0;
            dc->buffer.setSize (1, 4800);
            for (int i = 0; i < 4800; ++i) dc->buffer.setSample (0, i, 0.5f);
            engine->setSample (0, dc);
            juce::AudioBuffer<float> out (2, 1024);
            out.clear();
            engine->render (out, 1024);
            std::this_thread::sleep_for (std::chrono::milliseconds (5));   // ~240 samples
            engine->triggerPadFromMidi (0, 1.0f);
            out.clear();
            engine->render (out, 1024);
            int first = -1;
            for (int i = 0; i < 1024 && first < 0; ++i) if (std::abs (out.getSample (0, i)) > 1e-4f) first = i;
            check (first >= 150 && first < 1024, ("a MIDI hit lands at its arrival offset, not sample 0 (" + std::to_string (first) + ")").c_str());
        }

        // 7d12b. UI/console hits are placed by arrival time too; the message
        //        thread hop no longer leaves them all on the block's first sample.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            auto dc = std::make_shared<cs::Sample>();
            dc->sampleRate = 48000.0;
            dc->buffer.setSize (1, 4800);
            for (int i = 0; i < 4800; ++i) dc->buffer.setSample (0, i, 0.5f);
            engine->setSample (0, dc);
            juce::AudioBuffer<float> out (2, 1024);
            out.clear();
            engine->render (out, 1024);
            std::this_thread::sleep_for (std::chrono::milliseconds (5));   // ~240 samples
            engine->triggerPadLive (0, 1.0f);
            out.clear();
            engine->render (out, 1024);
            int first = -1;
            for (int i = 0; i < 1024 && first < 0; ++i) if (std::abs (out.getSample (0, i)) > 1e-4f) first = i;
            check (first >= 150 && first < 1024, ("a UI hit lands at its arrival offset, not sample 0 (" + std::to_string (first) + ")").c_str());
        }

        // 7d12c. Note repeat at a triplet grid stays locked to whole-bar patterns
        //        across the loop: exactly the grid hits, no drift, no duplicate.
        //        1/8T = 320 ticks = 12 per 4/4 bar; the press itself is skipped.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->setSequencerTempo (120.0);
            engine->setNoteRepeatRate (3);
            engine->setSequencerPlaying (true);
            engine->holdRepeatPad (0, 0.8f);
            const auto before = engine->handledTriggers();
            juce::AudioBuffer<float> out (2, 256);
            for (int b = 0; b < 749; ++b) { out.clear(); engine->render (out, 256); }   // ~1.996 bars
            const auto hits = engine->handledTriggers() - before;
            check (hits == 23, ("triplet note repeat keeps its grid across the loop (" + std::to_string (hits) + " hits)").c_str());
        }

        // 7d13. Locks, gate lengths and record quantize survive a .csk round trip.
        {
            auto kit = std::make_unique<cs::DrumKitData>();
            kit->program = cs::makeDefaultDrumProgram();
            kit->patterns[0].setStep (3, 2, true, 0.7f);
            cs::StepMods lock;
            lock.tuneSemis = 4.0f;
            lock.forcedLayer = 2;
            kit->patterns[0].setStepMods (3, 2, lock);
            kit->patterns[0].setStepLength (3, 2, 480);
            kit->patterns[0].setBeatsPerBar (3);
            kit->patterns[0].setRowMute (5, true);
            kit->chain = { 0, 1 };
            kit->chainRepeats = { 3, 1 };
            kit->recordQuantize = 0;
            const auto file = testTempDir().getChildFile ("locks.csk");
            juce::String error;
            const bool saved = cs::saveDrumKit (*kit, file, error);
            auto back = std::make_unique<cs::DrumKitData>();
            const bool loaded = cs::loadDrumKit (file, *back, error);
            const auto m = back->patterns[0].stepMods (3, 2);
            check (saved && loaded && std::abs (m.tuneSemis - 4.0f) < 0.5f && m.forcedLayer == 2
                       && back->patterns[0].stepLength (3, 2) == 480 && back->recordQuantize == 0
                       && back->patterns[0].beatsPerBar() == 3 && back->patterns[0].rowMute (5)
                       && back->chainRepeats.size() == 2 && back->chainRepeats[0] == 3,
                   ".csk keeps 16 Levels locks, gate lengths, time signature, row mute and song repeats");
        }

        // 7d14. Ratchet repeats a step across its own length; probability is
        //       rolled once per pass and repeats exactly on a second run.
        {
            auto runPasses = [&] (int passes, int ratchet, int percent)
            {
                auto program = cleanProgram();
                auto engine = makeEngine (program);
                engine->setSample (0, ramp (kLen));
                cs::StepSequencer pat;
                pat.setStep (0, 0, true, 0.9f);
                pat.setStepRatchet (0, 0, ratchet);
                pat.setStepProbability (0, 0, percent);
                engine->setPattern (0, pat);
                engine->setSequencerTempo (120.0);
                engine->setSequencerPlaying (true);
                const auto before = engine->handledTriggers();
                juce::AudioBuffer<float> out (2, 256);
                for (int b = 0; b < passes * 375; ++b) { out.clear(); engine->render (out, 256); }   // 375 x 256 = one 4/4 bar at 120 BPM
                return (int) (engine->handledTriggers() - before);
            };

            check (runPasses (3, 1, 100) == 3, "a plain step fires once per pass");
            check (runPasses (3, 4, 100) == 12, "ratchet 4 fires four hits per pass");
            check (runPasses (5, 1, 0) == 0, "probability 0 never fires");
            const int a = runPasses (100, 1, 50);
            const int b = runPasses (100, 1, 50);
            check (a == b, "the probability roll repeats exactly on a second run");
            check (a > 25 && a < 75, ("probability 50 fires about half the passes (" + std::to_string (a) + "/100)").c_str());
        }

        // 7d14b. A recorded hit replaces a step's probability/ratchet; both
        //        survive a .csk round trip.
        {
            auto kit = std::make_unique<cs::DrumKitData>();
            kit->program = cs::makeDefaultDrumProgram();
            kit->patterns[0].setStep (2, 4, true, 0.8f);
            kit->patterns[0].setStepProbability (2, 4, 35);
            kit->patterns[0].setStepRatchet (2, 4, 3);
            const auto file = testTempDir().getChildFile ("chance.csk");
            juce::String error;
            const bool saved = cs::saveDrumKit (*kit, file, error);
            auto back = std::make_unique<cs::DrumKitData>();
            const bool loaded = cs::loadDrumKit (file, *back, error);
            check (saved && loaded && back->patterns[0].stepProbability (2, 4) == 35
                       && back->patterns[0].stepRatchet (2, 4) == 3
                       && back->patterns[0].stepProbability (2, 5) == 100,
                   ".csk keeps step probability and ratchet");

            cs::StepSequencer pat;
            pat.setStep (0, 0, true, 0.8f);
            pat.setStepProbability (0, 0, 20);
            pat.toggleStep (0, 0);
            pat.toggleStep (0, 0);
            check (pat.stepProbability (0, 0) == 100 && pat.stepRatchet (0, 0) == 1,
                   "removing a step clears its probability and ratchet");
        }

        // 7d15. Drum clips on the song timeline drive the drum machine: the right
        //       pattern at the right song position, switching sample-exactly at
        //       a clip edge, looping a short pattern inside a long clip.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            cs::StepSequencer a, b;
            a.setStep (0, 0, true, 0.9f);     // pattern 0: downbeat
            b.setStep (0, 4, true, 0.9f);     // pattern 1: beat 2 (step 4 of a 1/16 grid)
            engine->setPattern (0, a);
            engine->setPattern (1, b);
            engine->setSequencerTempo (120.0);
            engine->setSequencerPlaying (true);

            auto runBeats = [&] (const std::vector<cs::DrumPlacement>& clips, int fromBlock, int toBlock)
            {
                const double spb = 24000.0;   // 120 BPM at 48 kHz
                juce::AudioBuffer<float> out (2, 256);

                for (int blk = fromBlock; blk < toBlock; ++blk)
                {
                    const double b0 = (double) blk * 256.0 / spb;
                    const double b1 = b0 + 256.0 / spb;
                    cs::DrumSegment found[8];
                    cs::DrumEngine::TimelineSeg segs[8];
                    const int n = cs::computeDrumSegments (clips, b0, b1, 0, 256, spb, found, 8);

                    for (int i = 0; i < n; ++i)
                        segs[i] = { found[i].pattern, found[i].startSample, found[i].endSample, found[i].beatsIntoClip * (double) cs::kDrumPpq };

                    engine->setTimelineBlock (segs, n, 120.0);
                    out.clear();
                    engine->render (out, 256);
                }

                engine->setTimelineBlock (nullptr, -1, 0.0);
            };

            // Pattern 1 for beats 0-4 (hit at beat 1), pattern 0 for beats 4-8 (hit at beat 4).
            const std::vector<cs::DrumPlacement> clips { { 1, 0.0, 4.0 }, { 0, 4.0, 4.0 } };
            const auto base = engine->handledTriggers();
            runBeats (clips, 0, 375);                                  // up to the last block before beat 4
            check (engine->handledTriggers() - base == 1, "timeline drums: pattern 1 plays its hit in its clip, once");
            runBeats (clips, 375, 376);                                // the block that starts on beat 4
            check (engine->handledTriggers() - base == 2, "timeline drums: pattern 0 starts on the clip edge, not a block later");
            runBeats (clips, 376, 751);                                // to beat 8
            check (engine->handledTriggers() - base == 2, "timeline drums: nothing extra after the first bar of each clip");

            // A one-bar pattern inside an 8-beat clip loops: hits at beat 0 and beat 4.
            auto engine2 = makeEngine (program);
            engine2->setSample (0, ramp (kLen));
            engine2->setPattern (0, a);
            engine2->setSequencerTempo (120.0);
            engine2->setSequencerPlaying (true);
            const std::vector<cs::DrumPlacement> loopClip { { 0, 0.0, 8.0 } };
            const auto base2 = engine2->handledTriggers();
            juce::AudioBuffer<float> out2 (2, 256);
            for (int blk = 0; blk < 750; ++blk)
            {
                const double b0 = (double) blk * 256.0 / 24000.0;
                cs::DrumSegment found[8];
                cs::DrumEngine::TimelineSeg segs[8];
                const int n = cs::computeDrumSegments (loopClip, b0, b0 + 256.0 / 24000.0, 0, 256, 24000.0, found, 8);
                for (int i = 0; i < n; ++i)
                    segs[i] = { found[i].pattern, found[i].startSample, found[i].endSample, found[i].beatsIntoClip * (double) cs::kDrumPpq };
                engine2->setTimelineBlock (segs, n, 120.0);
                out2.clear();
                engine2->render (out2, 256);
            }
            check (engine2->handledTriggers() - base2 == 2, "timeline drums: a short pattern loops inside a long clip");
        }

        // 7d14c. Aftertouch moves a held note-repeat's velocity; it does nothing
        //        for a pad that is not repeating.
        {
            auto program = cleanProgram();
            auto engine = makeEngine (program);
            engine->setSample (0, ramp (kLen));
            engine->holdRepeatPad (0, 0.9f);
            engine->setRepeatPressure (0, 0.3f);
            check (std::abs (engine->heldRepeatVelocity (0) - 0.3f) < 1e-4f, "pressure sets the held repeat velocity");
            engine->setRepeatPressure (-1, 0.6f);
            check (std::abs (engine->heldRepeatVelocity (0) - 0.6f) < 1e-4f, "channel pressure reaches every held repeat");
            engine->releaseRepeatPad (0);
            engine->setRepeatPressure (0, 0.8f);
            check (engine->heldRepeatVelocity (0) == 0.0f, "pressure on a pad that is not repeating is ignored");
        }

        // 7e. Velocity layers sound the ALT layer's audio: two distinct samples
        //     on the same pad, and a hit inside the alt window must render the
        //     alt waveform (not the primary's with alt settings).
        {
            auto program = cleanProgram();
            auto& pad = program.pads[0];
            pad.layer.velStart = 100;
            pad.layer.velEnd = 127;
            pad.altLayers[0].active = true;
            pad.altLayers[0].velStart = 0;
            pad.altLayers[0].velEnd = 99;
            pad.altLayers[0].attackMs = 0.0;

            constexpr float kVelocity = 20.0f / 127.0f;
            auto primaryRamp = ramp (kLen);
            auto altRamp = std::make_shared<cs::Sample>();
            altRamp->sampleRate = 48000.0;
            altRamp->buffer.setSize (1, kLen);

            for (int i = 0; i < kLen; ++i)
                altRamp->buffer.setSample (0, i, 0.9f - (float) i / (float) kLen);

            auto engine = makeEngine (program);
            engine->setSample (0, 0, primaryRamp);
            engine->setSample (0, 1, altRamp);
            engine->triggerPad (0, kVelocity);
            bus.clear();
            engine->render (bus, 256);

            float altErr = 0.0f;
            float primaryErr = 0.0f;

            for (int i = 0; i < 256; ++i)
            {
                const float out = bus.getSample (0, i);
                const float altTarget = (0.9f - (float) i / (float) kLen) * kVelocity;
                const float primaryTarget = ((float) i / (float) kLen - 0.5f) * kVelocity;

                altErr = std::max (altErr, std::fabs (out - altTarget));
                primaryErr = std::max (primaryErr, std::fabs (out - primaryTarget));
            }

            check (altErr < 1e-4f, "a low-velocity hit renders the alt layer's audio");
            check (primaryErr > 0.1f, "a low-velocity hit does not render the primary sample");
        }
    }

    // 8. Trigger delivery: one FIFO per producer (message thread / audio thread),
    //    drained exactly once. The old shared FIFO lost one of two simultaneous
    //    hits and delivered the other twice.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 4096);
        sample->buffer.clear();
        engine->setSample (0, 0, sample);

        juce::AudioBuffer<float> bus (2, 256);

        // Every message-thread hit is delivered exactly once.
        constexpr int kHits = 400;

        for (int i = 0; i < kHits; ++i)
            engine->triggerPad (0, 0.8f);

        bus.clear();
        engine->render (bus, 256);
        check (engine->handledTriggers() == kHits,
               "every message-thread trigger is delivered exactly once");

        // Over-capacity pushes are dropped cleanly, never duplicated: the batch
        // the audio thread sees cannot exceed the queue's capacity.
        const auto before = engine->handledTriggers();

        for (int i = 0; i < 600; ++i)
            engine->triggerPad (0, 0.8f);

        bus.clear();
        engine->render (bus, 256);

        const auto delta = engine->handledTriggers() - before;
        check (delta <= (std::uint64_t) cs::DrumEngine::kTriggerCapacity
                   && delta + 1 >= (std::uint64_t) cs::DrumEngine::kTriggerCapacity,
               "a full trigger queue drops excess pushes without duplicating");

        // Both producers at once: the sequencer fires from the audio thread while
        // another thread hits pads. Correctness under a race is what TSan is for;
        // this pass proves the path does not crash or corrupt under ASan.
        engine->toggleStep (0, 0);
        engine->toggleStep (0, 4);
        engine->setSequencerPlaying (true);

        std::atomic<bool> stop { false };
        std::thread hitThread ([&engine, &stop]
        {
            while (! stop.load (std::memory_order_relaxed))
                engine->triggerPad (1, 0.5f);
        });

        for (int i = 0; i < 2000; ++i)
        {
            bus.clear();
            engine->render (bus, 256);
        }

        stop = true;
        hitThread.join ();
        check (engine->handledTriggers() > kHits + 512,
               "sequencer + message-thread triggers are all delivered");
    }

    // 9. A crafted WAV header (huge declared data chunk, 44 real bytes) cannot
    //    drive a multi-GB allocation. Before the bound this was an unchecked
    //    lengthInSamples, so the allocation threw bad_alloc out of the loader.
    {
        juce::MemoryOutputStream wav;
        wav.write ("RIFF", 4);
        wav.writeInt (0x7FFFFFF0);        // chunk size (a lie)
        wav.write ("WAVE", 4);
        wav.write ("fmt ", 4);
        wav.writeInt (16);
        wav.writeShort (1);               // PCM
        wav.writeShort (2);               // channels
        wav.writeInt (44100);
        wav.writeInt (44100 * 2 * 2);     // byte rate
        wav.writeShort (4);               // block align
        wav.writeShort (16);              // bits per sample
        wav.write ("data", 4);
        wav.writeInt (0x7FFFFFF0);        // declares ~2 GiB that is not there

        cs::SamplePool pool;
        juce::String error;
        auto sample = pool.loadFromMemory (wav.getData(), wav.getDataSize(), "crafted.wav", error);

        check (sample == nullptr
                   || (sample->numSamples() <= 65536 && sample->numChannels() <= 2),
               "crafted WAV header is bounded, not a multi-GB allocation");
    }

    // 10. The real MPC program's sound-design + slice fields import, and the
    //     128-pad model keeps pads 65-128.
    {
       #if JUCE_WINDOWS
        const juce::File mpc ("C:/Users/User/Documents/MPC/patteer_[ProjectData]/Program 001.Drum.xpm");
       #else
        // Machine-local file on the Windows dev box; a drive path is not an
        // absolute path elsewhere (and trips a JUCE assertion in Debug).
        const juce::File mpc;
       #endif

        if (mpc.existsAsFile())
        {
            cs::DrumProgramSettings program;
            juce::String error;
            check (cs::importXpm (mpc, program, error), "import real MPC .xpm (sound design)");

            const auto& pad = program.pads[0];
            check (pad.filterType == 2, "real MPC pad 1 filter type is 2");
            check (std::fabs (pad.ampEnv.decayMs - 47.244) < 1.0, "real MPC amp decay is ~47.2 ms");
            check (std::fabs (pad.ampEnv.sustain - 1.0) < 0.001, "real MPC amp sustain is 1.0");
            // MPC one-shots store the playable region in the Slice fields.
            check (pad.layer.sliceStart == 0 && pad.layer.sliceEnd == 13162,
                   "real MPC slice region read");
            check (pad.layer.sampleStart == 0 && pad.layer.sampleEnd == 13162,
                   "slice fallback drives the playable region on the real file");
            check (program.pads[64].padNote == 19, "real MPC pad 65 imports (128-pad model)");
        }
    }

    // 11. The new MPC pad fields round-trip through .xpm: filter, amp envelope,
    //     warp, mute/simult targets, audio route, slice region.
    {
        auto program = cs::makeDefaultDrumProgram();
        auto& pad = program.pads[7];
        pad.audioRoute = 2;
        pad.filterType = 9;
        pad.filterCutoff01 = 0.55f;
        pad.filterResonance01 = 0.3f;
        pad.filterEnvAmount = 0.4f;
        pad.csFilterShape = 2;
        pad.ampEnv.attackMs = 12.0;
        pad.ampEnv.decayMs = 80.0;
        pad.ampEnv.sustain = 0.6;
        pad.ampEnv.releaseMs = 240.0;
        pad.ampEnv.holdMs = 50.0;
        pad.warpTempo = 94.0;
        pad.warpEnable = true;
        pad.bpmLock = false;
        pad.stretchPct = 87;
        pad.muteTargets = { 3, 4, 0, 0 };
        pad.simultTargets = { 12, 0, 0, 0 };
        pad.attackRandom = 0.2f;
        pad.decayRandom = 0.3f;
        pad.cutoffRandom = 0.4f;
        pad.resonanceRandom = 0.5f;
        pad.velocityToFilterAttack = 0.6f;
        pad.velocityToStart = 0.25f;
        pad.layer.active = true;
        pad.layer.sampleName = "SlicePad";
        pad.layer.sliceStart = 4000;
        pad.layer.sliceEnd = 8000;
        pad.layer.sliceIndex = 5;
        pad.layer.sliceLoop = 1;

        const auto temp = testTempDir()
                              .getChildFile ("chordstudio_sounddesign.xpm");
        juce::String error;
        check (cs::exportXpm (program, temp, "SoundDesign", error), "export sound-design .xpm");

        cs::DrumProgramSettings restored;
        check (cs::importXpm (temp, restored, error), "re-import sound-design .xpm");

        const auto& r = restored.pads[7];
        check (r.audioRoute == 2, "xpm audio route round-trips");
        check (r.filterType == 9, "xpm filter type round-trips");
        check (std::fabs (r.filterCutoff01 - 0.55f) < 0.001f, "xpm filter cutoff round-trips");
        check (std::fabs (r.filterResonance01 - 0.3f) < 0.001f, "xpm filter resonance round-trips");
        check (std::fabs (r.filterEnvAmount - 0.4f) < 0.001f, "xpm filter env amount round-trips");
        check (r.csFilterShape == 2, "xpm csFilterShape round-trips");
        check (std::fabs (r.ampEnv.attackMs - 12.0) < 0.1, "xpm amp attack round-trips");
        check (std::fabs (r.ampEnv.decayMs - 80.0) < 0.5, "xpm amp decay round-trips");
        check (std::fabs (r.ampEnv.sustain - 0.6) < 0.001, "xpm amp sustain round-trips");
        check (std::fabs (r.ampEnv.releaseMs - 240.0) < 0.5, "xpm amp release round-trips");
        check (std::fabs (r.ampEnv.holdMs - 50.0) < 0.5, "xpm amp hold round-trips");
        check (std::fabs (r.warpTempo - 94.0) < 0.5, "xpm warp tempo round-trips");
        check (r.warpEnable && ! r.bpmLock, "xpm warp flags round-trip");
        check (r.stretchPct == 87, "xpm stretch percent round-trips");
        check (r.muteTargets[0] == 3 && r.muteTargets[1] == 4, "xpm mute targets round-trip");
        check (r.simultTargets[0] == 12, "xpm simult targets round-trip");
        check (std::fabs (r.attackRandom - 0.2f) < 0.001f, "xpm attack random round-trips");
        check (std::fabs (r.decayRandom - 0.3f) < 0.001f, "xpm decay random round-trips");
        check (std::fabs (r.cutoffRandom - 0.4f) < 0.001f, "xpm cutoff random round-trips");
        check (std::fabs (r.resonanceRandom - 0.5f) < 0.001f, "xpm resonance random round-trips");
        check (std::fabs (r.velocityToFilterAttack - 0.6f) < 0.001f, "xpm velocityToFilterAttack round-trips");
        check (std::fabs (r.velocityToStart - 0.25f) < 0.001f, "xpm velocityToStart round-trips");
        check (r.layer.sliceStart == 4000 && r.layer.sliceEnd == 8000,
               "xpm slice region round-trips");
        check (r.layer.sliceIndex == 5 && r.layer.sliceLoop == 1, "xpm slice metadata round-trips");
        // Slice fallback: SampleStart/SampleEnd are exported as 0 (MPC
        // convention), so the playable region comes back from the slice fields.
        check (r.layer.sampleStart == 4000 && r.layer.sampleEnd == 8000,
               "slice extents drive the playable region on import");
        // Every instrument carries the MPC `number` attribute.
        {
            const auto doc = juce::XmlDocument::parse (temp);
            bool allNumbered = doc != nullptr;
            int instruments = 0;

            if (doc != nullptr)
            {
                if (const auto* prog = doc->getChildByName ("Program"))
                {
                    if (auto* list = prog->getChildByName ("Instruments"))
                    {
                        for (auto* inst : list->getChildIterator())
                        {
                            if (inst->hasTagName ("Instrument"))
                            {
                                ++instruments;
                                allNumbered = allNumbered && inst->hasAttribute ("number");
                            }
                        }
                    }
                }
            }

            check (instruments == 128, "export writes 128 instruments");
            check (allNumbered, "every instrument has a number attribute");
        }
        temp.deleteFile();
    }

    // 12. The per-pad filter (state-variable LP2) attenuates a tone below its
    //     cutoff and passes one above it.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 48000);

        for (int i = 0; i < 48000; ++i)
            sample->buffer.setSample (0, i,
                                      0.5f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / 48000.0f));

        auto program = cs::makeDefaultDrumProgram();
        program.pads[0].layer.active = true;
        program.pads[0].layer.sampleStart = 0;
        program.pads[0].layer.sampleEnd = 48000;
        program.pads[0].ampEnv.attackMs = 0.0;
        program.pads[0].ampEnv.decayMs = 0.0;
        program.pads[0].ampEnv.sustain = 1.0;
        program.pads[0].ampEnv.releaseMs = 6.0;
        program.pads[0].csFilterShape = 1;        // LP 2-pole
        program.pads[0].filterResonance01 = 0.0f;
        program.pads[0].filterEnvAmount = 0.0f;

        const auto rmsFor = [&engine, &sample, &program] (float cutoff) -> float
        {
            program.pads[0].filterCutoff01 = cutoff;
            engine->setProgram (program);
            engine->setSample (0, sample);
            engine->triggerPad (0, 1.0f);

            juce::AudioBuffer<float> bus (2, 256);
            float acc = 0.0f;

            for (int i = 0; i < 12; ++i)
            {
                bus.clear();
                engine->render (bus, 256);
                acc += bus.getMagnitude (0, 256);
            }

            engine->allNotesOff();
            return acc;
        };

        const float open = rmsFor (0.6f);     // ~1.3 kHz cutoff, above 220 Hz
        const float closed = rmsFor (0.02f);  // ~23 Hz cutoff, below 220 Hz
        check (open > closed * 2.0f, "LP2 below cutoff attenuates the tone (open > closed)");
        check (closed > 0.0f, "closed filter still passes a little");
    }

    // 13. The amp ADSR decays to its sustain level and holds while a one-shot
    //     is still playing (release only applies on an explicit note-off).
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 48000);

        for (int i = 0; i < 48000; ++i)
            sample->buffer.setSample (0, i, 0.5f);

        auto program = cs::makeDefaultDrumProgram();
        program.pads[0].layer.active = true;
        program.pads[0].layer.sampleStart = 0;
        program.pads[0].layer.sampleEnd = 48000;
        program.pads[0].ampEnv.attackMs = 0.0;
        program.pads[0].ampEnv.decayMs = 5.0;     // 1.0 -> 0.5 over 5 ms
        program.pads[0].ampEnv.sustain = 0.5;
        program.pads[0].ampEnv.releaseMs = 6.0;
        program.pads[0].csFilterShape = 0;        // no filter
        program.pads[0].volume = 1.0f;            // unity: levels below are absolute

        engine->setProgram (program);
        engine->setSample (0, sample);
        engine->triggerPad (0, 1.0f);

        juce::AudioBuffer<float> bus (2, 256);

        // Render past attack + decay (5 ms = 240 samples).
        for (int i = 0; i < 3; ++i)
        {
            bus.clear();
            engine->render (bus, 256);
        }

        // Expected: sample 0.5 * env 0.5 * center pan 0.707 = ~0.177 per channel.
        const float level = bus.getMagnitude (0, 256);
        check (level > 0.12f && level < 0.22f, "amp ADSR holds at the sustain level");
        check (engine->activeVoices() >= 1, "voice survives the decay (sustain holds)");
    }

    // 13b. V>START moves the playhead into the sample with harder hits.
    {
        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 48000);

        for (int i = 0; i < 48000; ++i)
            sample->buffer.setSample (0, i, (float) i / 48000.0f);   // ramp 0..1

        const auto firstSampleFor = [&sample] (float velocityToStart) -> float
        {
            auto engine = std::make_unique<cs::DrumEngine>();
            engine->prepare (48000.0, 256);

            auto program = cs::makeDefaultDrumProgram();
            program.pads[0].layer.active = true;
            program.pads[0].layer.sampleStart = 0;
            program.pads[0].layer.sampleEnd = 48000;
            program.pads[0].pan = 0.0f;           // full left, no pan attenuation
            program.pads[0].ampEnv.attackMs = 0.0;
            program.pads[0].ampEnv.decayMs = 0.0;
            program.pads[0].ampEnv.sustain = 1.0;
            program.pads[0].ampEnv.releaseMs = 6.0;
            program.pads[0].velocityToStart = velocityToStart;
            program.pads[0].volume = 1.0f;        // unity: levels below are absolute
            engine->setProgram (program);
            engine->setSample (0, sample);
            engine->triggerPad (0, 1.0f);

            juce::AudioBuffer<float> bus (2, 256);
            bus.clear();
            engine->render (bus, 256);
            return bus.getSample (0, 0);
        };

        const float atStart = firstSampleFor (0.0f);
        const float atEnd = firstSampleFor (1.0f);
        // The 0.5 pan of the default drum channel strip halves the left level
        // (cos(pi/4)); the ramp position is what we are proving, so compare the
        // two hits rather than absolute levels.
        check (atStart < 0.05f, "velocityToStart=0 starts at the sample head");
        check (atEnd > atStart + 0.5f, "velocityToStart=1 starts near the sample end");
    }

    // 14. Sample chopper: amplitude-threshold slicing + pad assignment.
    {
        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 8192);
        sample->buffer.clear();

        // Eight distinct bursts of ~128 samples, ~896 samples of silence apart.
        for (int b = 0; b < 8; ++b)
        {
            const int t = b * 1024;

            for (int i = 0; i < 128; ++i)
                sample->buffer.setSample (0, t + i,
                                          0.9f * std::sin (2.0f * 3.14159265f * 500.0f * (float) i / 48000.0f));
        }

        const auto slices = cs::detectSlices (*sample, 0.5f, 64);
        check (slices.size() == 8, "chopper finds 8 amplitude bursts");

        if (slices.size() == 8)
        {
            bool ordered = true;

            for (int i = 1; i < 8; ++i)
                ordered = ordered && slices[(size_t) i].start >= slices[(size_t) (i - 1)].end;

            // MPC chops tile: each slice ends where the next begins.
            check (ordered, "slices are ordered and non-overlapping");
            check (slices[0].start < 1024 && slices[7].end > 7168, "slices span the bursts");
        }

        // min-gap merging: two bursts closer than minGapSamples become one slice.
        auto close = std::make_shared<cs::Sample>();
        close->sampleRate = 48000.0;
        close->buffer.setSize (1, 4096);
        close->buffer.clear();

        for (int b = 0; b < 2; ++b)
        {
            const int t = b * 1024;

            for (int i = 0; i < 128; ++i)
                close->buffer.setSample (0, t + i, 0.9f);
        }

        check (cs::detectSlices (*close, 0.5f, 64).size() == 2, "distinct bursts stay separate");
        check (cs::detectSlices (*close, 0.5f, 1100).size() == 1, "min-length merge joins hits closer than it");

        // Silent / out-of-range inputs are empty.
        auto silent = std::make_shared<cs::Sample>();
        silent->sampleRate = 48000.0;
        silent->buffer.setSize (1, 4096);
        silent->buffer.clear();
        check (cs::detectSlices (*silent, 0.5f, 64).empty(), "silent sample yields no slices");
        check (cs::detectSlices (*sample, 0.0f, 64).empty(), "threshold 0 rejected");
        check (cs::detectSlices (*sample, 1.5f, 64).empty(), "threshold >1 rejected");

        // Pad assignment bounds.
        std::vector<cs::SliceRange> three = { { 0, 100 }, { 200, 300 }, { 400, 500 } };
        check (cs::assignSlicesToPads (three, 0, 3), "slices assign to exact pad count");
        check (! cs::assignSlicesToPads (three, 0, 2), "too many slices rejected");
        check (! cs::assignSlicesToPads (three, -1, 4), "negative first pad rejected");
        check (! cs::assignSlicesToPads (three, 2, 3), "overflow beyond pad count rejected");
        check (! cs::assignSlicesToPads ({}, 0, 4), "empty slices rejected");
    }

    // 15. An imported MPC filter must be audible. MPC's FilterType is opaque and
    //     a genuine file has no ChordStudioFilterShape, so a pad carrying filter
    //     data defaults to a rendered LP4 instead of silently bypassing.
    {
        const juce::File temp = testTempDir()
                                    .getChildFile ("chordstudio_filterimport.xpm");
        temp.replaceWithText (R"(<?xml version="1.0" encoding="UTF-8"?>
<MPCVObject><Version><File_Version>2.1</File_Version><Application>MPC-V</Application><Application_Version>2.10.0.82</Application_Version><Platform>Windows</Platform></Version>
<Program type="Drum"><ProgramName>FilterKick</ProgramName>
<Instruments><Instrument number="1">
<FilterType>5</FilterType><Cutoff>0.400000</Cutoff><Resonance>0.300000</Resonance><FilterEnvAmt>0.000000</FilterEnvAmt>
<Volume>1.000000</Volume><Pan>0.500000</Pan>
<Layers><Layer number="1"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan><VelStart>0</VelStart><VelEnd>127</VelEnd><SampleName>Kick</SampleName><SliceStart>0</SliceStart><SliceEnd>0</SliceEnd></Layer></Layers>
</Instrument></Instruments></Program></MPCVObject>)");

        cs::DrumProgramSettings program;
        juce::String error;
        check (cs::importXpm (temp, program, error), "import filter-bearing .xpm");
        check (program.pads[0].filterType == 5, "raw MPC FilterType preserved");
        check (std::fabs (program.pads[0].filterCutoff01 - 0.4f) < 0.001f, "cutoff imported");
        check (std::fabs (program.pads[0].filterResonance01 - 0.3f) < 0.001f, "resonance imported");
        check (program.pads[0].csFilterShape == 2,
               "active MPC filter defaults to rendered LP4, not bypass");
        temp.deleteFile();
    }

    // 16. A .csk v2 kit round-trips the full MPC pad surface, not just the
    //     filter/amp/slice subset: warp, pitch env, LFO, mute/simult targets,
    //     velocity-to-* and per-pad/layer randomization all survive a save/load.
    {
        cs::DrumKitData kit;
        kit.program = cs::makeDefaultDrumProgram();
        auto& p = kit.program.pads[0];
        p.audioRoute = 2;
        p.warpTempo = 94.0;
        p.warpEnable = true;
        p.bpmLock = false;
        p.stretchPct = 87;
        p.muteTargets = { 1, 2, 3, 4 };
        p.simultTargets = { 5, 0, 0, 0 };
        p.pitchEnv.decayMs = 120.0;
        p.pitchEnvAmount = 0.6f;
        p.lfoType = 3;
        p.lfoRate = 0.75;
        p.lfoSync = 2;
        p.lfoReset = true;
        p.lfoCutoff = 0.2;
        p.velocityToStart = 0.5f;
        p.velocitySensitivity = 0.8f;
        p.attackRandom = 0.3f;
        p.ampEnv.holdMs = 25.0;
        p.filterEnv.decayMs = 90.0;
        p.layer.active = true;
        p.layer.pitchRandom = 0.4f;
        p.layer.sliceStart = 700;
        p.layer.sliceEnd = 5000;
        kit.program.pads[1].altLayers[1].active = true;
        kit.program.pads[1].altLayers[1].volumeRandom = 0.2f;
        kit.program.pads[1].altLayers[1].sliceStart = 6000;

        const auto temp = testTempDir()
                              .getChildFile ("chordstudio_full_v2.csk");
        juce::String error;
        check (cs::saveDrumKit (kit, temp, error), "save full v2 .csk");

        cs::DrumKitData restored;
        check (cs::loadDrumKit (temp, restored, error), "load full v2 .csk");

        const auto& r = restored.program.pads[0];
        check (r.audioRoute == 2, "csk v2 audio route round-trips");
        check (std::fabs (r.warpTempo - 94.0) < 0.001, "csk v2 warp tempo round-trips");
        check (r.warpEnable && ! r.bpmLock, "csk v2 warp flags round-trip");
        check (r.stretchPct == 87, "csk v2 stretch percent round-trips");
        check (r.muteTargets[0] == 1 && r.muteTargets[3] == 4, "csk v2 mute targets round-trip");
        check (r.simultTargets[0] == 5, "csk v2 simult targets round-trip");
        check (std::fabs (r.pitchEnv.decayMs - 120.0) < 0.01, "csk v2 pitch env round-trips");
        check (std::fabs (r.pitchEnvAmount - 0.6f) < 0.001f, "csk v2 pitch env amount round-trips");
        check (r.lfoType == 3 && std::fabs (r.lfoRate - 0.75) < 0.001, "csk v2 LFO type/rate round-trip");
        check (r.lfoSync == 2 && r.lfoReset && std::fabs (r.lfoCutoff - 0.2) < 0.001,
               "csk v2 LFO sync/reset/cutoff round-trip");
        check (std::fabs (r.velocityToStart - 0.5f) < 0.001f, "csk v2 velocityToStart round-trips");
        check (std::fabs (r.velocitySensitivity - 0.8f) < 0.001f, "csk v2 velocity sensitivity round-trips");
        check (std::fabs (r.attackRandom - 0.3f) < 0.001f, "csk v2 attack random round-trips");
        check (std::fabs (r.ampEnv.holdMs - 25.0) < 0.01, "csk v2 amp hold round-trips");
        check (std::fabs (r.filterEnv.decayMs - 90.0) < 0.01, "csk v2 filter env decay round-trips");
        check (std::fabs (r.layer.pitchRandom - 0.4f) < 0.001f, "csk v2 layer randomization round-trips");
        check (r.layer.sliceStart == 700 && r.layer.sliceEnd == 5000, "csk v2 slice region round-trips");
        check (std::fabs (restored.program.pads[1].altLayers[1].volumeRandom - 0.2f) < 0.001f,
               "csk v2 alt-layer randomization round-trips");
        check (restored.program.pads[1].altLayers[1].sliceStart == 6000,
               "csk v2 alt-layer slice region round-trips");
        temp.deleteFile();
    }

    // 17. Chopper slices land on the actual transient onset, not on the 512-
    //     sample detection grid: a burst starting mid-window chops at the burst.
    {
        auto sample = std::make_shared<cs::Sample>();
        sample->sampleRate = 48000.0;
        sample->buffer.setSize (1, 4096);
        sample->buffer.clear();

        // Silence, then a 500 Hz burst starting at sample 700 (mid-window 1).
        for (int i = 700; i < 900; ++i)
            sample->buffer.setSample (0, i,
                                      0.9f * std::sin (2.0f * 3.14159265f * 500.0f * (float) (i - 700) / 48000.0f));

        const auto slices = cs::detectSlices (*sample, 0.5f, 64);
        check (slices.size() == 1, "single mid-window burst yields one slice");

        if (! slices.empty())
        {
            check (slices[0].start >= 690 && slices[0].start <= 710,
                   "slice start refined to the transient onset, not the window edge");
            check (slices[0].end > 900, "slice extends past the burst");
        }
    }

    // 18. Sampler voice release path: a gated voice reports releasing, a
    //     double release is a no-op, and out-of-range voices are ignored.
    {
        cs::Sampler sampler;
        sampler.prepare (48000.0);

        check (! sampler.isActive (0), "idle voice is inactive");
        check (! sampler.isReleasing (0), "idle voice is not releasing");

        auto sample = makeSineSample();
        cs::DrumPad pad;
        cs::DrumLayer layer;
        sampler.startVoice (0, 0, pad, layer, sample, 1.0f, 48000.0);

        check (sampler.isActive (0), "started voice is active");
        check (! sampler.isReleasing (0), "sounding voice is not releasing");

        sampler.releaseVoice (0);
        check (sampler.isReleasing (0), "released voice reports releasing");
        sampler.releaseVoice (0);
        check (sampler.isReleasing (0), "double release is a no-op");

        sampler.releaseVoice (-1);
        sampler.releaseVoice (cs::Sampler::kMaxVoices);
        check (sampler.isReleasing (0), "out-of-range release touches nothing");

        sampler.reset();
        check (! sampler.isActive (0), "reset clears the voice");
    }

    // 19. SamplePool::load from a real file, plus the missing/garbage paths.
    {
        const auto dir = testTempDir();
        const auto wav = writeTestWav (dir.getChildFile ("chordstudio_pool_test.wav"));
        check (wav.existsAsFile(), "helper wav written");

        cs::SamplePool pool;
        juce::String error;

        auto sample = pool.load (wav, error);
        check (sample != nullptr && error.isEmpty(), "pool loads a written wav");

        if (sample != nullptr)
        {
            check (sample->numSamples() == 4410, "decoded length matches");
            check (std::fabs (sample->sampleRate - 44100.0) < 1.0, "decoded rate matches");
            check (sample->name == "chordstudio_pool_test", "sample name comes from the file");
            check (sample->buffer.getMagnitude (0, sample->numSamples()) > 0.1f,
                   "decoded audio is non-silent");
        }

        auto missing = pool.load (dir.getChildFile ("chordstudio_pool_missing.wav"), error);
        check (missing == nullptr && error.isNotEmpty(), "missing file is an error, not a crash");

        const auto txt = dir.getChildFile ("chordstudio_pool_not_audio.txt");
        txt.replaceWithText ("this is not audio");
        auto bad = pool.load (txt, error);
        check (bad == nullptr && error.isNotEmpty(), "non-audio file rejected");

        wav.deleteFile();
        txt.deleteFile();
    }

    // 20. SampleLibrary folder index end to end. The library persists to the
    //     real app-data dir, so the pre-existing settings file (if any) is
    //     backed up and restored around the test.
    {
        const auto settings = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                  .getChildFile ("ChordStudio")
                                  .getChildFile ("sample-folders.txt");
        juce::MemoryBlock backup;
        const bool hadBackup = settings.existsAsFile();

        if (hadBackup)
            settings.loadFileAsData (backup);
        else
            settings.deleteFile();

        const auto root = testTempDir()
                              .getChildFile ("chordstudio_libtest");
        root.deleteRecursively();
        const auto drums = root.getChildFile ("drums");
        drums.createDirectory();

        const auto kick = writeTestWav (drums.getChildFile ("kick.wav"));
        const auto note = drums.getChildFile ("readme.txt");
        note.replaceWithText ("not audio");

        cs::SampleLibrary lib;
        check (lib.numFolders() == 0, "fresh library is empty");
        check (cs::SampleLibrary::isAudioFile (kick), "wav counts as audio");
        check (cs::SampleLibrary::isAudioFile (drums.getChildFile ("LOUD.MP3")),
               "audio extension match is case-insensitive");
        check (! cs::SampleLibrary::isAudioFile (note), "txt is not audio");

        lib.addFolder (note);
        check (lib.numFolders() == 0, "a non-directory is not added");
        lib.addFolder (drums);
        check (lib.numFolders() == 1, "folder added");
        lib.addFolder (drums);
        check (lib.numFolders() == 1, "duplicate folder ignored");
        check (lib.folderPath (0) == drums.getFullPathName(), "folder path round-trips");
        check (lib.folderPath (-1).isEmpty() && lib.folderPath (9).isEmpty(),
               "bad folder index is empty");

        const auto found = lib.listAudioFiles (0);
        check (found.size() == 1 && found[0].getFileName() == "kick.wav",
               "listing finds the wav and skips the txt");
        check (lib.listAudioFiles (-1).empty() && lib.listAudioFiles (4).empty(),
               "bad listing index is empty");

        check (lib.resolveByName ("kick").getFileName() == "kick.wav",
               "resolve by base name");
        check (lib.resolveByName ("KICK.WAV").existsAsFile(), "resolve is case-insensitive");
        check (! lib.resolveByName ("snare").existsAsFile(), "missing name resolves nowhere");
        check (! lib.resolveByName ("").existsAsFile(), "empty name resolves nowhere");

        lib.save();

        cs::SampleLibrary reloaded;
        reloaded.load();
        check (reloaded.numFolders() == 1
                   && reloaded.folderPath (0) == drums.getFullPathName(),
               "library persists across instances");

        reloaded.removeFolder (7);
        check (reloaded.numFolders() == 1, "out-of-range remove is a no-op");
        reloaded.removeFolder (0);
        check (reloaded.numFolders() == 0, "folder removed");

        if (hadBackup)
            settings.replaceWithData (backup.getData(), backup.getSize());
        else
            settings.deleteFile();

        root.deleteRecursively();
    }

    // 21. applySampleEdit: trim/reverse/normalize/gain/fades/DC removal, and
    //     the empty-source null.
    {
        cs::Sample empty;
        check (cs::applySampleEdit (empty, cs::SampleEditOptions {}) == nullptr,
               "empty source edits to null");

        cs::Sample src;
        src.sampleRate = 44100.0;
        src.name = "src";
        src.sourcePath = "path";
        src.rootNote = 62;
        src.buffer.setSize (1, 100);

        for (int i = 0; i < 100; ++i)
            src.buffer.setSample (0, i, (float) i / 100.0f);

        cs::SampleEditOptions trim;
        trim.startSample = 10;
        trim.endSample = 20;
        auto t = cs::applySampleEdit (src, trim);
        check (t != nullptr && t->numSamples() == 10, "trim selects the region");

        if (t != nullptr)
        {
            check (t->name == "src" && t->rootNote == 62
                       && std::fabs (t->sampleRate - 44100.0) < 1.0,
                   "edit carries the metadata over");
            check (std::fabs (t->buffer.getSample (0, 0) - 0.10f) < 1.0e-6f
                       && std::fabs (t->buffer.getSample (0, 9) - 0.19f) < 1.0e-6f,
                   "trim starts at the offset");
        }

        cs::SampleEditOptions rev;
        rev.reverse = true;
        auto r = cs::applySampleEdit (src, rev);

        if (r != nullptr)
            check (std::fabs (r->buffer.getSample (0, 0) - 0.99f) < 1.0e-6f
                       && std::fabs (r->buffer.getSample (0, 99)) < 1.0e-6f,
                   "reverse flips the buffer");

        cs::Sample quiet;
        quiet.sampleRate = 44100.0;
        quiet.buffer.setSize (1, 64);

        for (int i = 0; i < 64; ++i)
            quiet.buffer.setSample (0, i, 0.25f);

        cs::SampleEditOptions norm;
        norm.normalize = true;
        auto n = cs::applySampleEdit (quiet, norm);

        if (n != nullptr)
            check (std::fabs (n->buffer.getMagnitude (0, n->numSamples()) - 0.99f) < 0.01f,
                   "normalize lifts the peak to 0.99");

        cs::SampleEditOptions gain;
        gain.gainDb = 6.0206;
        auto g = cs::applySampleEdit (quiet, gain);

        if (g != nullptr)
            check (std::fabs (g->buffer.getSample (0, 0) - 0.5f) < 0.01f,
                   "+6 dB doubles the amplitude");

        cs::SampleEditOptions fades;
        fades.fadeInMs = 10.0;
        fades.fadeOutMs = 10.0;
        auto f = cs::applySampleEdit (quiet, fades);

        if (f != nullptr)
            check (std::fabs (f->buffer.getSample (0, 0)) < 1.0e-6f
                       && std::fabs (f->buffer.getSample (0, f->numSamples() - 1)) < 0.05f,
                   "fades pin both ends toward zero");

        cs::Sample dc;
        dc.sampleRate = 44100.0;
        dc.buffer.setSize (1, 64);

        for (int i = 0; i < 64; ++i)
            dc.buffer.setSample (0, i, 0.5f + 0.1f * std::sin ((float) i));

        cs::SampleEditOptions dedc;
        dedc.removeDc = true;
        auto d = cs::applySampleEdit (dc, dedc);

        if (d != nullptr)
        {
            double mean = 0.0;

            for (int i = 0; i < d->numSamples(); ++i)
                mean += d->buffer.getSample (0, i);

            mean /= (double) juce::jmax (1, d->numSamples());
            check (std::fabs (mean) < 0.01, "DC removal centres the buffer");
        }
    }

    // 22. DrumEngine undo, sample slots and peaks.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        check (! engine->canUndo(), "fresh engine has nothing to undo");
        check (! engine->undo(), "undo with an empty stack fails");

        check (engine->sampleFor (0) == nullptr, "empty pad has no sample");
        check (engine->sampleFor (-1) == nullptr && engine->sampleFor (999, 9) == nullptr,
               "out-of-range slot reads null");

        auto sample = makeSineSample();
        engine->setSample (0, sample);
        check (engine->sampleFor (0) == sample, "2-arg setSample stores");
        check (engine->canUndo(), "setSample pushes an undo step");

        engine->setSample (-1, sample);
        engine->setSample (0, 9, sample);
        check (engine->sampleFor (0) == sample, "out-of-range setSample is ignored");

        engine->setSample (6, 1, sample);
        check (engine->sampleFor (6, 1) == sample, "layered setSample stores");

        check (engine->undo(), "undo succeeds");
        check (engine->sampleFor (6, 1) == nullptr, "undo restores the earlier slot state");

        // Grouped edits collapse into a single undo step (e.g. kit load).
        engine->beginUndoGroup();
        engine->setStep (0, 0, true);
        engine->setStep (0, 1, true);
        engine->endUndoGroup();
        check (engine->canUndo(), "group pushed one step");
        check (engine->undo(), "grouped undo succeeds");
        check (! engine->stepOn (0, 0) && ! engine->stepOn (0, 1),
               "grouped edits undo together");
        // The stack still holds the earlier setSample step: an unbalanced
        // end-group must not pop it.
        engine->endUndoGroup();
        check (engine->canUndo(), "unbalanced end-group pops nothing");

        check (engine->samplePeaks (7, 8).empty(), "pad without a sample has no peaks");
        check (engine->samplePeaks (-1, 8).empty() && engine->samplePeaks (0, 0).empty(),
               "bad peak args are empty");

        engine->setSample (1, sample);
        const auto peaks = engine->samplePeaks (1, 8);
        check (peaks.size() == 8, "peaks come back bucketed");

        if (peaks.size() == 8)
            check (*std::max_element (peaks.begin(), peaks.end()) > 0.4f,
                   "sine peak shows in the buckets");

        check (engine->samplePeaks (1, 2, 4).empty(), "empty velocity layer has no peaks");

        // Sample file slots, through the 3-arg and 4-arg wrappers.
        const auto dir = testTempDir();
        const auto wav = writeTestWav (dir.getChildFile ("chordstudio_engine_test.wav"));
        juce::String error;

        check (! engine->loadSample (-1, wav, error) && error.isNotEmpty(),
               "loadSample rejects a bad pad");
        check (! engine->loadSample (0, dir.getChildFile ("chordstudio_engine_missing.wav"), error)
                   && error.isNotEmpty(),
               "loadSample rejects a missing file");
        check (engine->loadSample (2, wav, error), "wav loads onto a pad");
        check (engine->sampleFor (2) != nullptr, "loaded sample is stored");
        check (engine->loadSample (3, 1, wav, error), "layered loadSample works");
        check (engine->sampleFor (3, 1) != nullptr, "layered load is stored");

        juce::MemoryBlock bytes;
        wav.loadFileAsData (bytes);
        check (! engine->loadSampleFromMemory (-1, bytes.getData(), bytes.getSize(),
                                               "x", error) && error.isNotEmpty(),
               "memory load rejects a bad pad");
        check (! engine->loadSampleFromMemory (0, nullptr, 0, "x", error) && error.isNotEmpty(),
               "memory load rejects empty data");

        const juce::String garbage ("not audio data");
        check (! engine->loadSampleFromMemory (0, garbage.toRawUTF8(),
                                               garbage.getNumBytesAsUTF8(), "bad", error)
                   && error.isNotEmpty(),
               "memory load rejects garbage");

        check (engine->loadSampleFromMemory (4, bytes.getData(), bytes.getSize(), "mem", error),
               "memory load works");
        check (engine->sampleFor (4) != nullptr, "memory-loaded sample is stored");
        check (engine->loadSampleFromMemory (5, 2, bytes.getData(), bytes.getSize(), "mem2", error),
               "layered memory load works");

        wav.deleteFile();
        engine->release();
    }

    // 23. DrumEngine sequencer setters, pattern bank/chain, record and
    //     offset-trigger paths.
    {
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (48000.0, 256);

        engine->setSequencerTempo (200.0);
        engine->setSequencerTempo (5.0);
        engine->setSequencerTempo (9999.0);

        check (! engine->isSequencerPlaying(), "sequencer starts stopped");
        check (! engine->isSequencerRecording(), "recording starts off");

        engine->setSequencerRecording (true);
        check (engine->isSequencerRecording(), "recording flag set");
        engine->setSequencerRecording (false);
        check (! engine->isSequencerRecording(), "recording flag cleared");

        engine->setPatternLength (32);
        check (engine->patternLength() == 32, "pattern length set");
        engine->setPatternLength (4);
        check (engine->patternLength() == 16, "pattern length clamps to a bar");
        engine->setPatternSwing (0.3);
        check (std::fabs (engine->patternSwing() - 0.3) < 1.0e-9, "swing set");

        engine->setStep (1, 2, true, 0.7f);
        check (engine->stepOn (1, 2), "step set");
        check (std::fabs (engine->stepVelocity (1, 2) - 0.7f) < 1.0e-6f, "step velocity set");
        engine->clearPadSteps (1);
        check (! engine->stepOn (1, 2), "pad steps cleared");
        engine->setStep (1, 2, true);
        engine->clearPattern();
        check (! engine->stepOn (1, 2), "pattern cleared");

        engine->selectPattern (3);
        check (engine->currentPatternIndex() == 3, "pattern selected");
        check (engine->playingPatternIndex() == 3, "playing index follows selection");
        engine->selectPattern (99);
        check (engine->currentPatternIndex() == cs::kDrumPatternCount - 1,
               "pattern index clamped");

        engine->setChain ({ 0, 2, 99 });
        const auto chain = engine->chain();
        check (chain.size() == 3 && chain[0] == 0 && chain[1] == 2
                   && chain[2] == cs::kDrumPatternCount - 1,
               "chain set with clamping");
        engine->setChainMode (true);
        check (engine->chainMode(), "chain mode on");
        engine->setChainMode (false);
        check (! engine->chainMode(), "chain mode off");

        auto set = engine->patternSet();
        set[0].setStep (0, 0, true);
        engine->setPatternSet (set);
        engine->selectPattern (0);
        check (engine->stepOn (0, 0), "pattern set applied");

        cs::StepSequencer single;
        single.setStep (2, 2, true);
        engine->setPattern (1, single);
        engine->selectPattern (1);
        check (engine->stepOn (2, 2), "single pattern applied");
        engine->setPattern (-1, single);
        engine->setPattern (99, single);

        engine->setRecordQuantize (2);
        check (engine->recordQuantize() == 2, "record quantize set");
        engine->setRecordQuantize (99);
        check (engine->recordQuantize() == 4, "record quantize clamped");

        // Live record path: playing + recording, so a pad hit lands on a step.
        auto sample = makeSineSample();
        engine->setSample (0, sample);
        engine->setSample (2, sample);
        engine->selectPattern (0);
        engine->setSequencerPlaying (true);
        check (engine->isSequencerPlaying(), "sequencer playing");

        juce::AudioBuffer<float> bus (2, 256);
        bus.clear();
        engine->render (bus, 256);

        engine->setSequencerRecording (true);
        engine->triggerPad (0, 1.0f);
        engine->render (bus, 256);
        check (engine->handledTriggers() >= 1, "pad trigger handled while playing");
        engine->setSequencerRecording (false);

        engine->triggerPadAt (2, 0.9f, 64);
        engine->triggerPadAt (-1, 1.0f, 0);
        engine->releasePad (2);
        engine->releasePad (-1);
        engine->render (bus, 256);
        check (engine->handledTriggers() >= 3, "offset trigger and release handled");
        check (engine->currentStep() >= 0, "current step readable");

        engine->setSequencerPlaying (false);
        check (! engine->isSequencerPlaying(), "sequencer stopped");
        engine->collectRetiredSnapshots();
    }

    // Sampler input: threshold start with pre-roll, stop, resample, monitor,
    // full buffer, and a take surviving a device restart.
    {
        cs::InputSampler in;
        in.prepare (1000.0, 1.0);   // 1000 samples of capacity
        juce::AudioBuffer<float> mix (2, 100);
        std::vector<float> left (100, 0.0f), right (100, 0.0f);
        const float* chans[2] = { left.data(), right.data() };

        check (in.state() == cs::InputSampler::State::Idle, "input: idle after prepare");
        in.setThresholdDb (-20.0f);   // 0.1
        check (in.arm (true), "input: arm accepted");
        mix.clear();
        in.process (chans, 2, mix, 100);
        check (in.state() == cs::InputSampler::State::Armed, "input: armed below threshold");

        for (int i = 0; i < 100; ++i) left[(size_t) i] = i >= 40 ? 0.5f : 0.01f * (float) (i % 3);
        mix.clear();
        in.process (chans, 2, mix, 100);
        check (in.state() == cs::InputSampler::State::Recording, "input: threshold crossing starts the take");
        // 100 armed samples + 40 of this block sat in the pre-roll (all < 512);
        // the take holds them plus the 60 samples from the crossing on.
        check (in.recordedSamples() == 200, "input: pre-roll kept before the crossing");

        in.stop();
        mix.clear();
        in.process (chans, 2, mix, 100);
        check (in.state() == cs::InputSampler::State::Idle && in.hasTake(), "input: stop finishes the take");
        check (! in.arm (true), "input: no re-arm while a take waits");
        juce::AudioBuffer<float> take;
        check (in.takeRecording (take) && take.getNumSamples() == 200, "input: take length");
        check (take.getSample (0, 199) == 0.5f && take.getSample (1, 199) == 0.0f, "input: stereo pair kept per side");
        check (! in.takeRecording (take), "input: a take is handed over once");

        // Mono input (one channel open) records on both sides.
        in.setThresholdDb (-60.0f);   // start immediately
        in.arm (true);
        in.process (chans, 1, mix, 100);
        check (in.state() == cs::InputSampler::State::Recording, "input: -60 dB starts on arm");
        in.stop();
        in.process (chans, 1, mix, 100);
        in.takeRecording (take);
        check (take.getSample (1, 99) == take.getSample (0, 99) && take.getSample (0, 99) == 0.5f, "input: mono input fills both sides");

        // Resample captures the engine's mix; monitor never feeds it back.
        in.setSource (cs::InputSampler::kResample);
        in.setMonitor (true);
        in.arm (true);
        for (int i = 0; i < 100; ++i) { mix.setSample (0, i, 0.25f); mix.setSample (1, i, -0.25f); }
        in.process (chans, 2, mix, 100);
        check (mix.getSample (0, 50) == 0.25f, "input: resample is not monitored back into the mix");
        in.stop();
        in.process (chans, 2, mix, 100);
        in.takeRecording (take);
        check (take.getNumSamples() == 100 && take.getSample (1, 10) == -0.25f, "input: resample records the mix");

        // Monitoring an input adds it to the output.
        in.setSource (0);
        mix.clear();
        in.process (chans, 2, mix, 100);
        check (mix.getSample (0, 60) == 0.5f, "input: monitor adds the input to the output");
        in.setMonitor (false);

        // A full buffer ends the take by itself.
        in.arm (true);
        for (int b = 0; b < 12; ++b) { mix.clear(); in.process (chans, 2, mix, 100); }
        check (in.hasTake(), "input: full buffer finishes the take");
        in.takeRecording (take);
        check (take.getNumSamples() == 1000, "input: take capped at capacity");

        // A device restart mid-take keeps what was recorded, at the old rate.
        in.arm (true);
        in.process (chans, 2, mix, 100);
        in.prepare (2000.0, 1.0);
        check (in.hasTake() && in.takeSampleRate() == 1000.0, "input: restart keeps the take at its rate");
        in.takeRecording (take);
        check (take.getNumSamples() == 100 && in.sampleRate() == 2000.0 && in.capacitySamples() == 2000,
               "input: new rate applies after the take is collected");

        const auto peaks = in.readPeaks();
        check (peaks.first >= 0.5f, "input: peak meter follows the source");
        check (in.readPeaks().first == 0.0f, "input: peaks reset on read");
    }

    // A reloaded pad points at the file it plays now (.xpm export reads samplePath).
    {
        auto dir = testTempDir();
        const auto a = writeTestWav (dir.getChildFile ("chordstudio_path_a.wav"));
        const auto b = writeTestWav (dir.getChildFile ("chordstudio_path_b.wav"));
        cs::DrumEngine engine;
        engine.prepare (44100.0, 256);
        juce::String error;
        engine.loadSample (5, 0, a, error);
        engine.loadSample (5, 0, b, error);
        check (juce::String (engine.programCopy().pads[5].layer.samplePath) == b.getFullPathName(),
               "reloaded pad samplePath follows the new file");
        juce::MemoryBlock bytes;
        b.loadFileAsData (bytes);
        engine.loadSampleFromMemory (5, 0, bytes.getData(), bytes.getSize(), "drop", error);
        check (engine.programCopy().pads[5].layer.samplePath.empty(), "memory load clears samplePath");
        a.deleteFile();
        b.deleteFile();
    }

    // 7d16. Timeline audio clips render at the right song position: start
    // edge, file offset, loop-wrap spans, fades, resampling, file end, warp,
    // streaming (underrun, then loaded) and transport ramps.
    {
        cs::RenderClock clock;   // not rendering: retired chunks free at once
        cs::ClipStreamer streamer (clock, 16);

        auto makeRamp = [&] (double rate, int frames = 1000)
        {
            auto b = std::make_shared<juce::AudioBuffer<float>> (2, frames);

            for (int i = 0; i < frames; ++i)
            {
                b->setSample (0, i, (float) i / 1000.0f);
                b->setSample (1, i, -(float) i / 1000.0f);
            }

            auto f = streamer.openMemory (b, rate);
            streamer.prefetchSync (*f, 0, frames);
            return f;
        };

        std::array<juce::AudioBuffer<float>, 4> out;
        bool touched[4] = {};
        auto reset = [&]
        {
            for (auto& b : out) { b.setSize (2, 400); b.clear(); }
            for (auto& t : touched) t = false;
        };

        cs::AudioClipSet set;
        cs::AudioClipVoice v;
        v.channel = 2;
        v.startBeat = 1.0;
        v.lengthBeats = 4.0;
        v.file = makeRamp (48000.0);
        set.clips.push_back (v);

        // 100 samples per beat at 48 kHz: the clip starts at sample 100.
        const cs::BeatSpan whole[] = { { 0, 400, 0.0, 0, 0 } };
        reset();
        cs::renderAudioClips (set, whole, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (touched[2] && ! touched[0] && out[0].getMagnitude (0, 400) == 0.0f
                   && out[2].getMagnitude (0, 0, 100) == 0.0f
                   && std::abs (out[2].getSample (0, 250) - 0.150f) < 1e-6f
                   && std::abs (out[2].getSample (1, 250) + 0.150f) < 1e-6f,
               "7d16 an audio clip is silent before its start and plays the file from it, on its channel only");
        check (std::abs (out[2].getSample (0, 101)) < 0.002f * 0.5f,
               "7d16 the clip's first samples are declicked");

        set.clips[0].offsetSeconds = 0.001;
        reset();
        cs::renderAudioClips (set, whole, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (std::abs (out[2].getSample (0, 250) - 0.198f) < 1e-6f, "7d16 the file offset is honoured");
        set.clips[0].offsetSeconds = 0.0;

        const cs::BeatSpan wrapped[] = { { 0, 200, 0.0, 0, 0 }, { 200, 400, 1.0, 0, 0 } };
        reset();
        cs::renderAudioClips (set, wrapped, 2, 100.0, 48000.0, out.data(), touched, 4);
        check (std::abs (out[2].getSample (0, 350) - 0.150f) < 1e-6f
                   && std::abs (out[2].getSample (0, 180) - 0.080f) < 1e-6f,
               "7d16 a loop wrap restarts the clip at the loop start inside the block");

        set.clips[0].fadeInBeats = 2.0;
        set.clips[0].gain = 0.5f;
        reset();
        cs::renderAudioClips (set, whole, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (std::abs (out[2].getSample (0, 250) - 0.150f * 0.75f * 0.5f) < 1e-6f, "7d16 fade-in and gain apply");
        set.clips[0].fadeInBeats = 0.0;
        set.clips[0].gain = 1.0f;

        // Transport ramps: a stop fades the span out to zero at its end; a
        // start fades it in from its first sample.
        const cs::BeatSpan stopping[] = { { 0, 400, 0.0, 0, 100 } };
        reset();
        cs::renderAudioClips (set, stopping, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (out[2].getSample (0, 399) == 0.0f && std::abs (out[2].getSample (0, 250) - 0.150f) < 1e-6f
                   && std::abs (out[2].getSample (0, 350) - 0.250f * 49.0f / 100.0f) < 1e-6f,
               "7d16 a stop ramps clip audio down to silence instead of cutting it");
        const cs::BeatSpan starting[] = { { 0, 400, 1.5, 100, 0 } };   // clip already 50 samples in
        reset();
        cs::renderAudioClips (set, starting, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (out[2].getSample (0, 0) < 0.05f * 0.02f && std::abs (out[2].getSample (0, 200) - 0.250f) < 1e-6f,
               "7d16 starting mid-clip ramps in");

        // A 24 kHz file plays at its own speed: half a file sample per output sample.
        set.clips[0].file = makeRamp (24000.0);
        reset();
        cs::renderAudioClips (set, whole, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (std::abs (out[2].getSample (0, 250) - 0.075f) < 2e-3f, "7d16 a file at another rate is resampled, not sped up");

        // Warped: beats are source-tempo beats. Source 0.5 s/beat into a song
        // at 100 samples/beat @ 48 kHz -> 24000 file frames per beat.
        set.clips[0].file = makeRamp (48000.0, 60000);
        set.clips[0].srcSecondsPerBeat = 0.5;
        reset();
        cs::renderAudioClips (set, whole, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (std::abs (out[2].getSample (0, 250) - 0.150f * 240.0f) < 0.5f,
               "7d16 a repitched clip reads the file at the song-to-source tempo ratio");
        check (std::abs (cs::clipFileSeconds (set.clips[0], 3.0, 0.1) - 1.0) < 1e-9,
               "7d16 warped clips map beats through the source tempo");
        set.clips[0].fileScale = 2.0;
        check (std::abs (cs::clipFileSeconds (set.clips[0], 3.0, 0.1) - 2.0) < 1e-9,
               "7d16 a stretched file maps through its length factor");
        set.clips[0].fileScale = 1.0;
        set.clips[0].srcSecondsPerBeat = 0.0;

        // Past the end of the file the clip is silent even inside its length.
        cs::AudioClipSet longClip;
        v.file = makeRamp (48000.0);
        v.startBeat = 0.0;
        v.lengthBeats = 40.0;
        longClip.clips.push_back (v);
        const cs::BeatSpan late[] = { { 0, 400, 9.0, 0, 0 } };
        reset();
        cs::renderAudioClips (longClip, late, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (out[2].getMagnitude (0, 150, 250) == 0.0f && out[2].getSample (0, 50) > 0.9f,
               "7d16 the clip stops at the end of its file");

        // Streaming: a chunk that is not loaded plays silence and is reported;
        // once the streamer loads it the same render has audio.
        auto big = std::make_shared<juce::AudioBuffer<float>> (1, 100000);
        for (int i = 0; i < 100000; ++i) big->setSample (0, i, 0.5f);
        auto bigFile = streamer.openMemory (big, 48000.0);
        cs::AudioClipSet streamSet;
        cs::AudioClipVoice sv;
        sv.channel = 1;
        sv.startBeat = 0.0;
        sv.lengthBeats = 900.0;
        sv.file = bigFile;
        streamSet.clips.push_back (sv);
        const cs::BeatSpan far[] = { { 0, 400, 700.0, 0, 0 } };   // file frame 70000: chunk 2
        reset();
        const int missed = cs::renderAudioClips (streamSet, far, 1, 100.0, 48000.0, out.data(), touched, 4);
        check (missed == 400 && out[1].getMagnitude (0, 400) == 0.0f, "7d16 an unloaded chunk underruns to silence");
        streamer.setWantProvider ([&] (std::vector<cs::StreamWant>& w) { w.push_back ({ bigFile.get(), 69000, 71000 }); });
        streamer.serviceOnce();
        reset();
        check (cs::renderAudioClips (streamSet, far, 1, 100.0, 48000.0, out.data(), touched, 4) == 0
                   && std::abs (out[1].getSample (0, 200) - 0.5f) < 1e-6f && std::abs (out[1].getSample (1, 200) - 0.5f) < 1e-6f,
               "7d16 the streamer loads wanted chunks (mono plays on both sides)");

        // The pool is bounded: wanting more than it holds evicts what is no
        // longer wanted and never exceeds it.
        auto huge = std::make_shared<juce::AudioBuffer<float>> (1, cs::StreamFile::kChunkFrames * 40);
        huge->clear();
        auto hugeFile = streamer.openMemory (huge, 48000.0);
        streamer.setWantProvider ([&] (std::vector<cs::StreamWant>& w) { w.push_back ({ hugeFile.get(), 0, (juce::int64) cs::StreamFile::kChunkFrames * 40 }); });
        streamer.serviceOnce();
        int loaded = 0;
        for (int i = 0; i < hugeFile->numChunks(); ++i) loaded += hugeFile->isChunkLoaded (i) ? 1 : 0;
        check (loaded > 0 && loaded <= streamer.poolSize() && streamer.freeChunks() == 0,
               "7d16 the chunk pool never grows past its size");
        streamer.setWantProvider ({});

        // Stretch render: 1 s of 440 Hz made 1.5x longer keeps its pitch.
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("cs-stretch-test");
        dir.createDirectory();
        const auto src = dir.getChildFile ("sine.wav");
        const auto dst = dir.getChildFile ("sine-x1.5.wav");
        {
            juce::AudioBuffer<float> sine (1, 48000);
            for (int i = 0; i < 48000; ++i) sine.setSample (0, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * i / 48000.0));
            std::unique_ptr<juce::OutputStream> os (src.createOutputStream().release());
            juce::WavAudioFormat wav;
            auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
            w->writeFromAudioSampleBuffer (sine, 0, 48000);
        }
        juce::String err;
        const bool rendered = cs::StretchCache::render (src, dst, 1.5, {}, err);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rr (fm.createReaderFor (dst));
        int crossings = 0;
        if (rr != nullptr)
        {
            juce::AudioBuffer<float> got (1, (int) rr->lengthInSamples);
            rr->read (&got, 0, (int) rr->lengthInSamples, 0, true, false);
            for (int i = 24001; i < 48000; ++i)   // middle second-half: 0.5 s of output
                if ((got.getSample (0, i - 1) < 0.0f) != (got.getSample (0, i) < 0.0f))
                    ++crossings;
        }
        check (rendered && rr != nullptr && rr->lengthInSamples == 72000 && std::abs (crossings - 440) <= 6,
               "7d16 the stretch render is 1.5x as long at the same pitch");
        dir.deleteRecursively();
    }

    runMpcParityTests (&check);

    check (assertions.count() == 0, "no JUCE assertion fired during the suite");

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

// The suite keeps dozens of ~100 KB DrumProgramSettings locals live in one
// function. Optimised builds overlap those slots; ASan gives every scoped local
// its own redzoned slot and needs ~7.6 MB, i.e. the whole default 8 MB Linux
// stack (MSVC's default is 1 MB). Run on a thread with a stack sized for the
// test rather than depend on the compiler's slot sharing.
namespace
{
    struct BigStackRunner : juce::Thread
    {
        BigStackRunner() : juce::Thread ("drum-tests", 64u * 1024u * 1024u) {}
        void run() override { result = drumTestsBody(); }
        int result = 1;
    };
}

int main()
{
    BigStackRunner runner;
    runner.startThread();
    runner.waitForThreadToExit (-1);
    return runner.result;
}
