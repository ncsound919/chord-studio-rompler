// MPC-parity acceptance tests for the drum engine: sample-exact sequencing
// (grid, swing, triplets, nudge, chains), note repeat on the audio clock,
// chokes at the hit's sample, the pad engine (pitch envelope, velocity
// modulation, simult/mute targets, mono glide, sends, 16 Levels), the pan law
// and band-limited resampling. Every assertion here failed on the engine
// before the MPC-parity pass (see reports/2026-09-23-deep-audit.md).
#include <JuceHeader.h>

#include "audio/BandLimited.h"
#include "audio/DrumEngine.h"
#include "audio/SampleChopper.h"
#include "audio/SampleEdit.h"
#include "audio/Sample.h"
#include "audio/Sampler.h"
#include "drums/DrumKitFile.h"
#include "drums/DrumProgram.h"
#include "drums/StepSequencer.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using CheckFn = void (*) (bool, const char*);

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

    constexpr double kPi = 3.14159265358979323846;

    cs::SamplePtr makeImpulse (double sampleRate)
    {
        auto s = std::make_shared<cs::Sample>();
        s->sampleRate = sampleRate;
        s->buffer.setSize (1, 1);
        s->buffer.setSample (0, 0, 1.0f);
        return s;
    }

    cs::SamplePtr makeSine (double sampleRate, double hz, int length, float amp = 0.5f, bool mips = false)
    {
        auto s = std::make_shared<cs::Sample>();
        s->sampleRate = sampleRate;
        s->buffer.setSize (1, length);

        for (int i = 0; i < length; ++i)
            s->buffer.setSample (0, i, amp * (float) std::sin (2.0 * kPi * hz * (double) i / sampleRate));

        if (mips)
            cs::bandlimited::buildMipLevels (*s);

        return s;
    }

    cs::SamplePtr makeDc (double sampleRate, int length, float value = 0.5f)
    {
        auto s = std::make_shared<cs::Sample>();
        s->sampleRate = sampleRate;
        s->buffer.setSize (1, length);

        for (int i = 0; i < length; ++i)
            s->buffer.setSample (0, i, value);

        return s;
    }

    // Instant attack so the first output sample carries the hit.
    cs::DrumProgramSettings instantProgram()
    {
        auto program = cs::makeDefaultDrumProgram();

        for (auto& pad : program.pads)
        {
            pad.layer.active = true;
            pad.volume = 1.0f;   // unity: these tests measure absolute levels
            pad.ampEnv.attackMs = 0.0;
            pad.ampEnv.releaseMs = 1.0;
            pad.layer.attackMs = 0.0;
        }

        return program;
    }

    std::vector<float> renderLeft (cs::DrumEngine& engine, int totalSamples, int block)
    {
        std::vector<float> out;
        out.reserve ((size_t) totalSamples);
        juce::AudioBuffer<float> bus (2, block);

        for (int done = 0; done < totalSamples; done += block)
        {
            const int n = std::min (block, totalSamples - done);
            bus.clear();
            engine.render (bus, n);

            for (int i = 0; i < n; ++i)
                out.push_back (bus.getSample (0, i));
        }

        return out;
    }

    std::vector<int> onsets (const std::vector<float>& x)
    {
        std::vector<int> result;

        for (int i = 0; i < (int) x.size(); ++i)
            if (std::abs (x[(size_t) i]) > 1.0e-6f && (i == 0 || std::abs (x[(size_t) (i - 1)]) <= 1.0e-6f))
                result.push_back (i);

        return result;
    }

    // Residual (everything but a sinusoid at `hz`) relative to that sinusoid, in dB.
    double sineResidualDb (const std::vector<float>& x, double hz, double sampleRate)
    {
        double ss = 0, sc = 0, cc = 0, xs = 0, xc = 0, total = 0;

        for (int i = 0; i < (int) x.size(); ++i)
        {
            const double s = std::sin (2.0 * kPi * hz * i / sampleRate);
            const double c = std::cos (2.0 * kPi * hz * i / sampleRate);
            ss += s * s; cc += c * c; sc += s * c;
            xs += x[(size_t) i] * s; xc += x[(size_t) i] * c;
            total += (double) x[(size_t) i] * x[(size_t) i];
        }

        const double det = ss * cc - sc * sc;
        const double a = (xs * cc - xc * sc) / det;
        const double b = (xc * ss - xs * sc) / det;
        double fit = 0.0;

        for (int i = 0; i < (int) x.size(); ++i)
        {
            const double y = a * std::sin (2.0 * kPi * hz * i / sampleRate) + b * std::cos (2.0 * kPi * hz * i / sampleRate);
            fit += y * y;
        }

        return 10.0 * std::log10 (std::max (1.0e-30, total - fit) / std::max (1.0e-30, fit));
    }

    double zeroCrossingHz (const std::vector<float>& x, int from, int to, double sampleRate)
    {
        int crossings = 0;

        for (int i = from + 1; i < to; ++i)
            if ((x[(size_t) (i - 1)] <= 0.0f) != (x[(size_t) i] <= 0.0f))
                ++crossings;

        return 0.5 * crossings * sampleRate / (double) (to - from);
    }

    double peak (const std::vector<float>& x, int from, int to)
    {
        double p = 0.0;

        for (int i = from; i < to && i < (int) x.size(); ++i)
            p = std::max (p, (double) std::abs (x[(size_t) i]));

        return p;
    }
}

void runMpcParityTests (CheckFn check)
{
    // 1. Sample-exact step sequencing across rates, buffer sizes and tempi.
    //    The old step countdown dropped every step that landed on a block
    //    edge (all but the first hit at 48k/100 BPM/480) and played every
    //    step one buffer late.
    {
        int configs = 0, exact = 0;

        for (double sr : { 44100.0, 48000.0, 96000.0 })
            for (int block : { 64, 128, 256, 441, 480, 512, 1024 })
                for (double bpm : { 90.0, 100.0, 120.0, 125.0, 140.0 })
                {
                    auto engine = std::make_unique<cs::DrumEngine>();
                    engine->prepare (sr, block);
                    engine->setProgram (instantProgram());
                    engine->setSample (0, makeImpulse (sr));
                    engine->setSequencerTempo (bpm);

                    for (int step = 0; step < 16; ++step)
                        engine->setStep (0, step, true, 1.0f);

                    engine->setSequencerPlaying (true);
                    const double sps = sr * 60.0 / bpm / 4.0;
                    // Three whole bars, so two pattern wraps are crossed; a
                    // hit due at fractional sample x sounds on ceil(x). Each
                    // hit must carry one voice's level: a wrap used to fire
                    // the downbeat twice (flam) or one sample early.
                    const int total = (int) std::ceil (sps * 48.0 - 1.0e-6);
                    const auto left = renderLeft (*engine, total, block);
                    const auto hits = onsets (left);

                    bool ok = hits.size() == 48;

                    for (size_t k = 0; ok && k < hits.size(); ++k)
                        ok = hits[k] == (int) std::ceil ((double) k * sps - 1.0e-6)
                             && std::abs (left[(size_t) hits[k]] - left[(size_t) hits[0]]) < 1.0e-6f;

                    ++configs;
                    exact += ok ? 1 : 0;
                }

        check (exact == configs, "every step fires exactly once, on its sample, across pattern wraps, at every rate/block/tempo");
    }

    // 2. MPC swing (75%) delays the off-16th; 1/16T and 1/32 grids; nudge.
    {
        const double sr = 48000.0, bpm = 120.0;
        const double sps = sr * 60.0 / bpm / 4.0;   // 6000 samples per 16th

        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 480);
        engine->setProgram (instantProgram());
        engine->setSample (0, makeImpulse (sr));
        engine->setSequencerTempo (bpm);
        engine->setPatternSwing (0.5);             // MPC 75%
        engine->setStep (0, 0, true, 1.0f);
        engine->setStep (0, 1, true, 1.0f);
        engine->setStep (0, 2, true, 1.0f);
        engine->setSequencerPlaying (true);
        auto hits = onsets (renderLeft (*engine, (int) (sps * 3.5), 480));
        check (hits.size() == 3 && std::abs (hits[1] - 1.5 * sps) <= 1.0 && std::abs (hits[2] - 2.0 * sps) <= 1.0,
               "75% swing puts the off-16th at 1.5 steps and keeps the on-beat");

        auto triplets = std::make_unique<cs::DrumEngine>();
        triplets->prepare (sr, 480);
        triplets->setProgram (instantProgram());
        triplets->setSample (0, makeImpulse (sr));
        triplets->setSequencerTempo (bpm);
        triplets->setPatternStepsPerBeat (6);      // 1/16T
        check (triplets->patternLength() == 24, "1/16T pattern is one bar of 24 steps");

        for (int step = 0; step < 24; ++step)
            triplets->setStep (0, step, true, 1.0f);

        triplets->setSequencerPlaying (true);
        const double tps = sr * 60.0 / bpm / 6.0;
        hits = onsets (renderLeft (*triplets, (int) (tps * 24) - 2, 480));
        bool ok = hits.size() == 24;

        for (size_t k = 0; ok && k < hits.size(); ++k)
            ok = std::abs ((double) hits[k] - (double) k * tps) <= 1.0;

        check (ok, "1/16T steps land on the triplet grid");

        auto thirtySeconds = std::make_unique<cs::DrumEngine>();
        thirtySeconds->prepare (sr, 256);
        thirtySeconds->setProgram (instantProgram());
        thirtySeconds->setSample (0, makeImpulse (sr));
        thirtySeconds->setSequencerTempo (bpm);
        thirtySeconds->setPatternStepsPerBeat (8);   // 1/32
        thirtySeconds->setStep (0, 1, true, 1.0f);
        thirtySeconds->setStep (0, 4, true, 1.0f);
        thirtySeconds->setStepNudge (0, 4, 60);      // late by 60 ticks = half a 1/32
        thirtySeconds->setSequencerPlaying (true);
        const double s32 = sr * 60.0 / bpm / 8.0;
        hits = onsets (renderLeft (*thirtySeconds, (int) (s32 * 6), 256));
        check (hits.size() == 2 && std::abs (hits[0] - s32) <= 1.0
                   && std::abs (hits[1] - (4.0 * s32 + 0.5 * s32)) <= 1.0,
               "1/32 grid and per-step Shift Timing (nudge) are sample-exact");

        thirtySeconds->setStepNudge (0, 4, 10000);
        check (thirtySeconds->stepNudge (0, 4) == 60, "nudge is clamped to half a step");
    }

    // 3. A chain crosses pattern boundaries without losing time.
    {
        const double sr = 44100.0, bpm = 93.0;
        const double sps = sr * 60.0 / bpm / 4.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 441);
        engine->setProgram (instantProgram());
        engine->setSample (0, makeImpulse (sr));
        engine->setSample (1, makeImpulse (sr));
        engine->setSequencerTempo (bpm);

        for (int p = 0; p < 2; ++p)
        {
            engine->selectPattern (p);

            for (int step = 0; step < 16; step += 4)
                engine->setStep (0, step, true, 1.0f);
        }

        engine->selectPattern (0);
        engine->setChain ({ 0, 1, 0, 1 });
        engine->setChainMode (true);
        engine->setSequencerPlaying (true);
        const auto hits = onsets (renderLeft (*engine, (int) (sps * 64) - 2, 441));
        bool ok = hits.size() == 16;

        for (size_t k = 0; ok && k < hits.size(); ++k)
            ok = std::abs ((double) hits[k] - (double) k * 4.0 * sps) <= 1.0;

        check (ok, "chained patterns stay on the grid across every boundary");
    }

    // 4. Fractional tempo: 87.35 BPM holds the grid over 8 bars.
    {
        const double sr = 48000.0, bpm = 87.35;
        const double sps = sr * 60.0 / bpm / 4.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        engine->setProgram (instantProgram());
        engine->setSample (0, makeImpulse (sr));
        engine->setSequencerTempo (bpm);
        engine->setStep (0, 0, true, 1.0f);
        engine->setSequencerPlaying (true);
        const auto hits = onsets (renderLeft (*engine, (int) (sps * 16 * 8) - 2, 512));
        check (hits.size() == 8 && std::abs ((double) hits.back() - 7.0 * 16.0 * sps) <= 1.0,
               "a fractional tempo keeps bar 8 on its sample");
    }

    // 5. Note repeat is locked to the audio clock (was a 100 Hz UI timer that
    //    ran 4-15% slow and drifted off the grid).
    {
        const double sr = 48000.0, bpm = 92.0;

        for (int rate : { 4, 8, 6, 12 })
        {
            auto engine = std::make_unique<cs::DrumEngine>();
            engine->prepare (sr, 256);
            engine->setProgram (instantProgram());
            engine->setSample (3, makeImpulse (sr));
            engine->setSequencerTempo (bpm);
            engine->setNoteRepeatRate (rate);
            engine->setSequencerPlaying (true);   // repeat locks to the sequence grid
            engine->holdRepeatPad (3, 0.9f);
            const double grid = sr * 60.0 / bpm / (double) rate;
            const auto hits = onsets (renderLeft (*engine, (int) (grid * 32) - 2, 256));
            bool ok = hits.size() >= 30;

            for (size_t k = 0; ok && k < hits.size(); ++k)
                ok = std::fmod ((double) hits[k] + 1.0, grid) <= 2.0;   // on a grid point (+-1)

            for (size_t k = 1; ok && k < hits.size(); ++k)
                ok = std::abs ((double) (hits[k] - hits[k - 1]) - grid) <= 1.0;

            char label[96];
            std::snprintf (label, sizeof (label), "note repeat at %d per beat is on the grid with no drift", rate);
            check (ok, label);
        }

        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 256);
        engine->setProgram (instantProgram());
        engine->setSample (3, makeImpulse (sr));
        engine->holdRepeatPad (3, 0.9f);
        renderLeft (*engine, 48000, 256);
        engine->releaseRepeatPad (3);
        const auto after = onsets (renderLeft (*engine, 48000, 256));
        check (after.empty(), "releasing the pad stops the repeat");
    }

    // 6. A choke lands on the new hit's sample, not at the top of the block.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].muteGroup = 1;
        program.pads[1].muteGroup = 1;
        program.pads[1].outputChannel = 5;
        program.pads[1].volume = 0.0f;           // the choking hit itself is silent
        engine->setProgram (program);
        engine->setSample (0, makeDc (sr, 48000));
        engine->setSample (1, makeDc (sr, 48000));
        engine->triggerPad (0, 1.0f);
        renderLeft (*engine, 512, 512);
        engine->triggerPadAt (1, 1.0f, 300);
        const auto x = renderLeft (*engine, 1024, 512);
        const double before = peak (x, 290, 300);
        const double faded = peak (x, 300 + (int) (0.0065 * sr), 1024);
        check (before > 0.2 && faded < 1.0e-6, "mute group choke starts at the hit's sample and fades within 6 ms");
    }

    // 7. Pitch envelope: an 808-style drop starts high and settles.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].pitchEnvAmount = 0.75f;      // +12 st at level 1
        program.pads[0].pitchEnv.attackMs = 0.0;
        program.pads[0].pitchEnv.decayMs = 40.0;
        program.pads[0].pitchEnv.sustain = 0.0;
        engine->setProgram (program);
        engine->setSample (0, makeSine (sr, 100.0, 48000 * 4, 0.5f, true));
        engine->triggerPad (0, 1.0f);
        const auto x = renderLeft (*engine, 24000, 512);
        const double early = zeroCrossingHz (x, 0, 1920, sr);   // first 40 ms averages ~+6 st
        const double late = zeroCrossingHz (x, 12000, 24000, sr);
        check (early > 125.0 && std::abs (late - 100.0) < 5.0, "pitch envelope drops from ~+12 st to the root");
    }

    // 8. Velocity sensitivity and velocity->pitch.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].velocitySensitivity = 0.0f;
        engine->setProgram (program);
        engine->setSample (0, makeDc (sr, 256));
        engine->triggerPad (0, 0.2f);
        const double soft = peak (renderLeft (*engine, 512, 512), 0, 512);
        engine->triggerPad (0, 1.0f);
        const double hard = peak (renderLeft (*engine, 512, 512), 0, 512);
        check (soft > 0.0 && std::abs (soft - hard) < 1.0e-4, "velocity sensitivity 0 plays every hit at full level");

        program.pads[0].velocitySensitivity = 1.0f;
        program.pads[0].velocityToPitch = 1.0f;      // +12 st at full velocity
        engine->setProgram (program);
        engine->setSample (0, makeSine (sr, 200.0, 48000, 0.5f, true));
        engine->triggerPad (0, 1.0f);
        const auto x = renderLeft (*engine, 9600, 512);
        check (std::abs (zeroCrossingHz (x, 480, 9600, sr) - 400.0) < 8.0, "velocity->pitch raises a full-velocity hit an octave");
    }

    // 9. Simult targets fire together; mute targets choke one way.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].simultTargets[0] = 3;        // pad index 2
        program.pads[4].muteTargets[0] = 6;          // pad 4 chokes pad 5
        engine->setProgram (program);

        for (int p : { 0, 2, 4, 5 })
            engine->setSample (p, makeDc (sr, 48000));

        engine->triggerPad (0, 1.0f);
        renderLeft (*engine, 512, 512);
        check (engine->activeVoices() == 2, "a simult target fires with its pad");

        engine->allNotesOff();
        renderLeft (*engine, 512, 512);
        engine->triggerPad (5, 1.0f);
        renderLeft (*engine, 512, 512);
        engine->triggerPad (4, 1.0f);
        renderLeft (*engine, 2048, 512);
        check (engine->activeVoices() == 1, "a mute target is choked by its pad");
        engine->triggerPad (5, 1.0f);
        renderLeft (*engine, 2048, 512);
        check (engine->activeVoices() == 2, "mute targets are one-way");
    }

    // 10. Mono legato glide (808 slide) and keytrack.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].mono = true;
        program.pads[0].glideMs = 30.0;
        program.pads[0].layer.keyTrack = true;
        program.pads[0].layer.rootNote = 60;
        engine->setProgram (program);
        engine->setSample (0, makeSine (sr, 100.0, 48000 * 4, 0.5f, true));

        cs::DrumEngine::HitMods c3;
        c3.note = 60;
        engine->triggerPadWith (0, 1.0f, c3);
        const auto a = renderLeft (*engine, 9600, 512);

        cs::DrumEngine::HitMods g3;
        g3.note = 67;
        engine->triggerPadWith (0, 1.0f, g3);
        const auto b = renderLeft (*engine, 19200, 512);
        check (engine->activeVoices() == 1, "a mono glide pad slides one voice");
        check (std::abs (zeroCrossingHz (a, 480, 9600, sr) - 100.0) < 3.0
                   && std::abs (zeroCrossingHz (b, 4800, 19200, sr) - 149.8) < 4.0,
               "keytrack + glide lands a fifth up");
        check (peak (b, 0, 480) > 0.2, "a legato slide does not retrigger the envelope");
    }

    // 11. One pan law: a centred and a hard-panned mono pad carry equal power
    //     (the stacked laws put the centre 3 dB under the side).
    {
        const double sr = 48000.0;
        auto measure = [sr] (float pan)
        {
            auto engine = std::make_unique<cs::DrumEngine>();
            engine->prepare (sr, 512);
            auto program = instantProgram();
            program.pads[0].pan = pan;
            engine->setProgram (program);
            engine->setSample (0, makeDc (sr, 2048));
            engine->triggerPad (0, 1.0f);
            juce::AudioBuffer<float> bus (2, 512);
            bus.clear();
            engine->render (bus, 512);
            const double l = bus.getSample (0, 100), r = bus.getSample (1, 100);
            return l * l + r * r;
        };

        const double centre = measure (0.5f), left = measure (0.0f);
        check (centre > 0.0 && std::abs (10.0 * std::log10 (centre / left)) < 0.5,
               "centred and hard-panned pads are equal power");
    }

    // 12. Pad sends feed the send buses.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        auto program = instantProgram();
        program.pads[0].send1 = 0.5f;
        engine->setProgram (program);
        engine->setSample (0, makeDc (sr, 2048));
        engine->triggerPad (0, 1.0f);
        juce::AudioBuffer<float> bus (2, 512);
        std::array<juce::AudioBuffer<float>, 2> sends { juce::AudioBuffer<float> (2, 512), juce::AudioBuffer<float> (2, 512) };
        bus.clear();
        sends[0].clear();
        sends[1].clear();
        engine->render (bus, 512, &sends);
        check (std::abs (sends[0].getSample (0, 100) - 0.5f * bus.getSample (0, 100)) < 1.0e-5f
                   && sends[1].getMagnitude (0, 512) == 0.0f,
               "Send 1 carries half the pad's output; Send 2 stays silent");
    }

    // 13. 16 Levels.
    {
        float velocity = 1.0f;
        auto mods = cs::DrumEngine::sixteenLevelsMods (cs::DrumEngine::SixteenLevels::Velocity, 0, velocity);
        check (std::abs (velocity * 127.0f - 8.0f) < 0.5f, "16 Levels velocity: pad 1 plays velocity 8");
        velocity = 1.0f;
        cs::DrumEngine::sixteenLevelsMods (cs::DrumEngine::SixteenLevels::Velocity, 15, velocity);
        check (std::abs (velocity - 1.0f) < 1.0e-6f, "16 Levels velocity: pad 16 plays velocity 127");
        mods = cs::DrumEngine::sixteenLevelsMods (cs::DrumEngine::SixteenLevels::Tune, 15, velocity);
        check (std::abs (mods.tuneSemis - 7.0f) < 1.0e-6f, "16 Levels tune: pad 16 is +7 st");
        mods = cs::DrumEngine::sixteenLevelsMods (cs::DrumEngine::SixteenLevels::Layer, 13, velocity);
        check (mods.forcedLayer == 3, "16 Levels layer: pads 13-16 force layer 4");
    }

    // 14. Band-limited resampling: 44.1 kHz material at 48 kHz, and pitched
    //     up an octave and a twelfth, keeps images under -60 dB (linear
    //     interpolation imaged at -16 dB for 12 kHz).
    {
        struct Case { double hz; double semis; const char* label; };
        const Case cases[] = {
            { 12000.0, 0.0,  "44.1k -> 48k, 12 kHz: images under -60 dB" },
            { 16000.0, 0.0,  "44.1k -> 48k, 16 kHz: images under -60 dB" },
            { 5000.0, 12.0,  "+12 st, 5 kHz: images under -60 dB" },
            { 2000.0, 19.0,  "+19 st (mip level), 2 kHz: images under -60 dB" },
        };

        for (const auto& c : cases)
        {
            auto engine = std::make_unique<cs::DrumEngine>();
            engine->prepare (48000.0, 512);
            auto program = instantProgram();
            program.pads[0].pitch = (int) c.semis;
            engine->setProgram (program);
            engine->setSample (0, makeSine (44100.0, c.hz, 44100 * 6, 0.5f, true));
            engine->triggerPad (0, 1.0f);
            auto x = renderLeft (*engine, 4096 + 16384, 512);
            x.erase (x.begin(), x.begin() + 4096);
            const double out = c.hz * std::pow (2.0, c.semis / 12.0) * 44100.0 / 44100.0;
            check (sineResidualDb (x, out, 48000.0) < -60.0, c.label);
        }
    }

    // 15. Unity-rate playback is still bit-exact.
    {
        cs::Sample s;
        s.sampleRate = 48000.0;
        s.buffer.setSize (1, 64);

        for (int i = 0; i < 64; ++i)
            s.buffer.setSample (0, i, (float) i / 64.0f);

        bool exact = true;

        for (int i = 0; i < 64; ++i)
            exact = exact && cs::bandlimited::read (s, 0, (double) i, 1.0) == s.buffer.getSample (0, i);

        check (exact, "unity-rate reads are exact copies");

        // One-pass stereo read equals two single-channel reads, bit for bit,
        // across rates that use the base level, a mip, and fractional positions.
        cs::Sample st;
        st.sampleRate = 48000.0;
        st.buffer.setSize (2, 4096);
        juce::Random rng (7);

        for (int i = 0; i < 4096; ++i)
        {
            st.buffer.setSample (0, i, rng.nextFloat() * 2.0f - 1.0f);
            st.buffer.setSample (1, i, rng.nextFloat() * 2.0f - 1.0f);
        }

        cs::bandlimited::buildMipLevels (st);
        bool same = true;

        for (double rate : { 1.0, 0.5, 1.37, 2.0, 3.3, 7.9 })
            for (double pos = -3.0; pos < 4100.0; pos += 17.123)
            {
                float l = 0.0f, r = 0.0f;
                cs::bandlimited::readFrame (st, pos, rate, l, r);
                same = same && l == cs::bandlimited::read (st, 0, pos, rate) && r == cs::bandlimited::read (st, 1, pos, rate);
            }

        check (same, "readFrame matches per-channel reads exactly");
    }

    // 16. Offline bounce drives the pattern from its first tick.
    {
        const double sr = 48000.0;
        auto engine = std::make_unique<cs::DrumEngine>();
        engine->prepare (sr, 512);
        engine->setProgram (instantProgram());
        engine->setSample (0, makeImpulse (sr));
        engine->setStep (0, 0, true, 1.0f);
        engine->setStep (0, 8, true, 1.0f);
        check (engine->hasPatternContent(), "pattern content is detected");
        const auto previous = engine->beginBounce (100.0, true);
        const auto hits = onsets (renderLeft (*engine, (int) (sr * 60.0 / 100.0 * 4.0) - 2, 512));
        engine->endBounce (previous);
        check (hits.size() == 2 && hits[0] == 0 && std::abs (hits[1] - sr * 60.0 / 100.0 * 2.0) <= 1.0,
               "a bounce starts the pattern on sample 0 at the song tempo");
        check (! engine->isSequencerPlaying(), "the bounce restores the stopped transport");
    }

    // 17. The .csk round-trips the grid, swing grid, nudges and glide.
    {
        auto kit = std::make_unique<cs::DrumKitData>();
        kit->program = cs::makeDefaultDrumProgram();
        kit->program.pads[3].glideMs = 45.0;
        kit->patterns[2].setStepsPerBeat (12);
        kit->patterns[2].setLength (48);
        kit->patterns[2].setSwingDivision (8);
        kit->patterns[2].setSwing (0.25);
        kit->patterns[2].setStep (7, 5, true, 1.0f);
        kit->patterns[2].setStepNudge (7, 5, -20);

        const auto file = testTempDir()
                              .getChildFile ("chordstudio_mpc_parity.csk");
        juce::String error;
        auto loaded = std::make_unique<cs::DrumKitData>();
        const bool ok = cs::saveDrumKit (*kit, file, error) && cs::loadDrumKit (file, *loaded, error);
        file.deleteFile();

        const auto& p = loaded->patterns[2];
        check (ok && p.stepsPerBeat() == 12 && p.length() == 48 && p.swingDivision() == 8
                   && std::abs (p.swing() - 0.25) < 1.0e-9 && p.stepOn (7, 5) && p.stepNudge (7, 5) == -20
                   && std::abs (loaded->program.pads[3].glideMs - 45.0) < 1.0e-9,
               ".csk round-trips 1/32T grid, 1/8 swing grid, nudge and glide");
    }

    // 17b. Saved patterns come back exactly: only the steps that were on,
    //      with their velocities. The writer used to append each digit's
    //      character code ("48" per empty step), so every reloaded pattern had
    //      all 128 pads on every step; files written that way still decode.
    {
        auto kit = std::make_unique<cs::DrumKitData>();
        kit->program = cs::makeDefaultDrumProgram();
        kit->patterns[0].setLength (16);
        kit->patterns[0].setStep (0, 0, true, 0.85f);
        kit->patterns[0].setStep (0, 10, true, 0.3f);
        kit->patterns[0].setStep (5, 4, true, 1.0f);

        const auto file = testTempDir()
                              .getChildFile ("chordstudio_pattern_exact.csk");
        juce::String error;
        auto loaded = std::make_unique<cs::DrumKitData>();
        const bool ok = cs::saveDrumKit (*kit, file, error) && cs::loadDrumKit (file, *loaded, error);

        int onSteps = 0;
        for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
            for (int step = 0; step < 16; ++step)
                onSteps += loaded->patterns[0].stepOn (pad, step) ? 1 : 0;

        const auto& p = loaded->patterns[0];
        check (ok && onSteps == 3 && p.stepVelocity (0, 0) == 0.85f && p.stepVelocity (0, 10) == 0.3f
                   && p.stepVelocity (5, 4) == 1.0f,
               ".csk pattern round-trip: exactly the saved steps, exact velocities");

        // A kit from the broken writer: pad0 "57484848484848484848334848484848"
        // is 9 on step 0 and 3 (hex '3' = 51) ... decoded as digits.
        auto doc = juce::parseXML (file);
        bool legacyOk = false;

        if (doc != nullptr)
            if (auto* patterns = doc->getChildByName ("Patterns"))
                if (auto* pe = patterns->getChildByName ("Pattern"))
                {
                    for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
                    {
                        pe->removeAttribute ("vel" + juce::String (pad));
                        pe->removeAttribute ("pad" + juce::String (pad));
                    }

                    pe->setAttribute ("pad2", "57484848484848484848514848484848");
                    doc->writeTo (file);
                    auto legacy = std::make_unique<cs::DrumKitData>();

                    if (cs::loadDrumKit (file, *legacy, error))
                    {
                        int on = 0;
                        for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
                            for (int step = 0; step < 16; ++step)
                                on += legacy->patterns[0].stepOn (pad, step) ? 1 : 0;

                        legacyOk = on == 2 && legacy->patterns[0].stepOn (2, 0) && legacy->patterns[0].stepOn (2, 10)
                                   && std::abs (legacy->patterns[0].stepVelocity (2, 10) - 3.0f / 9.0f) < 1.0e-6f;
                    }
                }

        file.deleteFile();
        check (legacyOk, ".csk rows from the broken writer decode to the steps that were saved");
    }

    // 18. Threshold chop finds every hit of a break -- dry, and over a
    //     sustained chord -- starts each slice on its attack, and tiles.
    {
        const double sr = 44100.0;
        const int n = (int) (sr * 4.0);
        std::vector<int> truth;

        for (int k = 0; k < 8; ++k)
            truth.push_back ((int) (sr * 0.5 * k) + 137);

        juce::Random rng (7);

        for (int variant = 0; variant < 2; ++variant)
        {
            auto s = std::make_shared<cs::Sample>();
            s->sampleRate = sr;
            s->buffer.setSize (1, n);
            s->buffer.clear();

            for (int k = 0; k < 8; ++k)
            {
                const double freq = (k % 2 == 0) ? 60.0 : 200.0;

                for (int i = 0; i < (int) (sr * 0.4) && truth[(size_t) k] + i < n; ++i)
                {
                    const double e = std::exp (-(double) i / (0.08 * sr));
                    const double v = e * (std::sin (2.0 * kPi * freq * i / sr) + 0.3 * (rng.nextFloat() * 2.0 - 1.0));
                    s->buffer.addSample (0, truth[(size_t) k] + i, (float) (0.9 * v));
                }
            }

            if (variant == 1)
                for (int i = 0; i < n; ++i)
                    s->buffer.addSample (0, i, (float) (0.2 * std::sin (2.0 * kPi * 220.0 * i / sr)
                                                        * (1.0 + 0.3 * std::sin (2.0 * kPi * 0.5 * i / sr))));

            const auto slices = cs::detectSlices (*s, 0.5f, 64);
            bool found = true;

            for (int t : truth)
            {
                bool hit = false;

                for (const auto& slice : slices)
                    hit = hit || (slice.start >= t - 64 && slice.start <= t + 16);

                found = found && hit;
            }

            bool tiled = ! slices.empty() && slices.back().end == n;

            for (size_t i = 1; i < slices.size(); ++i)
                tiled = tiled && slices[i].start == slices[i - 1].end;

            check (found && (variant == 1 || slices.size() == 8),
                   variant == 0 ? "threshold chop: every hit of a dry break, on its attack"
                                : "threshold chop: every hit over a sustained chord, on its attack");
            check (tiled, variant == 0 ? "threshold chop tiles the dry break" : "threshold chop tiles over the chord");
        }
    }

    // 19. Regions, BPM and Manual chop modes.
    {
        auto s = makeSine (48000.0, 441.0, 48000 * 2);
        cs::ChopOptions regions;
        regions.mode = cs::ChopMode::Regions;
        regions.regions = 16;
        auto slices = cs::chopSample (*s, regions);
        check (slices.size() == 16 && slices.front().start == 0 && slices.back().end == 96000
                   && std::abs (slices[8].start - 48000) <= 32,
               "Regions: 16 equal slices, cuts snapped near the grid");

        cs::ChopOptions bpm;
        bpm.mode = cs::ChopMode::Bpm;
        bpm.bpm = 120.0;
        bpm.sliceBeats = 0.5;              // eighth notes
        slices = cs::chopSample (*s, bpm);
        check (slices.size() == 8 && std::abs (slices[1].start - 12000) <= 32, "BPM: eighth-note slices at 120 BPM");

        cs::ChopOptions manual;
        manual.mode = cs::ChopMode::Manual;
        manual.markers = { 30000, 10000, 10000, 70000 };
        manual.snapToZero = false;
        slices = cs::chopSample (*s, manual);
        check (slices.size() == 4 && slices[0].start == 0 && slices[1].start == 10000 && slices[3].end == 96000,
               "Manual: sorted, de-duplicated markers tile from 0");
    }

    // 20. Time-stretch keeps the attack where it belongs (process() put it
    //     100-160 ms late).
    {
        const double sr = 44100.0;
        auto kick = std::make_shared<cs::Sample>();
        kick->sampleRate = sr;
        kick->buffer.setSize (1, (int) sr);
        kick->buffer.clear();
        const int onset = 2000;

        for (int i = 0; i < 8000; ++i)
            kick->buffer.setSample (0, onset + i, (float) (std::exp (-i / 1500.0) * std::sin (2.0 * kPi * 80.0 * i / sr)));

        bool aligned = true;

        for (double ratio : { 0.8, 1.25, 2.0 })
        {
            cs::SampleEditOptions options;
            options.stretchRatio = ratio;
            const auto out = cs::applySampleEdit (*kick, options);
            int first = -1;
            const float pk = out->buffer.getMagnitude (0, 0, out->numSamples());

            for (int i = 0; i < out->numSamples() && first < 0; ++i)
                if (std::abs (out->buffer.getSample (0, i)) > 0.1f * pk)
                    first = i;

            const double errorMs = ((double) first - onset * ratio) * 1000.0 / sr;
            aligned = aligned && out->numSamples() == (int) std::lround (sr * ratio) && std::abs (errorMs) < 20.0;
        }

        check (aligned, "stretched audio keeps its onset (within 20 ms) and exact length at 0.8x/1.25x/2x");
    }
}
