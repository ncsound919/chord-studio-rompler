// Headless DSP tests for Overlay Modulator / Delay / Lo-Fi (Retro Color).
//
// Two kinds of check:
//   CHECK  - regression: must pass, failure => exit code 1.
//   GAP    - documents a known shortfall vs the reference product (see
//            claude/overlay-fx-spec-plan.md). Reported, never fails the run.
//            When a phase fixes the gap, the GAP is promoted to a CHECK.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>

#include "../../plugins/overlay_modulator/Source/PluginProcessor.h"
#include "../../plugins/overlay_delay/Source/PluginProcessor.h"
#include "../../plugins/overlay_lo-fi/Source/PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>
#include <set>
#include "fx/Curve.h"

// PluginEditor.cpp (WebView) is not part of the headless build.
juce::AudioProcessorEditor* overlay::modulator::ModulatorProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::delay::DelayProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::retrocolor::RetroColorProcessor::createEditor() { return nullptr; }

namespace
{
    int checks = 0, failures = 0, gapsOpen = 0, gapsClosed = 0;

    void check (bool ok, const juce::String& what)
    {
        ++checks;
        if (! ok) ++failures;
        std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    }

    // gapPresent == true means the shortfall still exists.
    void gap (bool gapPresent, const juce::String& what)
    {
        (gapPresent ? gapsOpen : gapsClosed)++;
        std::printf ("  [%s] %s\n", gapPresent ? "GAP " : "GAP-CLOSED", what.toRawUTF8());
    }

    constexpr double kSr = 48000.0;

    struct Stereo { std::vector<float> l, r; };

    template <class P>
    void setParam (P& p, const char* id, float real)
    {
        auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id));
        if (prm == nullptr) { std::printf ("  [FAIL] unknown param %s\n", id); ++failures; return; }
        prm->setValueNotifyingHost (prm->convertTo0to1 (real));
    }

    template <class P>
    Stereo render (P& p, const Stereo& in, int block, const std::function<void (int)>& atBlock = {})
    {
        p.setPlayConfigDetails (2, 2, kSr, block);
        p.prepareToPlay (kSr, block);

        const int total = (int) in.l.size();
        Stereo out { std::vector<float> ((size_t) total), std::vector<float> ((size_t) total) };
        juce::MidiBuffer midi;
        int blockIndex = 0;

        for (int pos = 0; pos < total; pos += block, ++blockIndex)
        {
            const int n = std::min (block, total - pos);
            juce::AudioBuffer<float> buf (2, n);
            std::copy (in.l.begin() + pos, in.l.begin() + pos + n, buf.getWritePointer (0));
            std::copy (in.r.begin() + pos, in.r.begin() + pos + n, buf.getWritePointer (1));
            if (atBlock) atBlock (blockIndex);
            p.processBlock (buf, midi);
            std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
            std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, out.r.begin() + pos);
        }

        return out;
    }

    Stereo sine (int n, float fl, float fr, float amp)
    {
        Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
        for (int i = 0; i < n; ++i)
        {
            s.l[(size_t) i] = amp * std::sin (2.0f * juce::MathConstants<float>::pi * fl * (float) i / (float) kSr);
            s.r[(size_t) i] = amp * std::sin (2.0f * juce::MathConstants<float>::pi * fr * (float) i / (float) kSr);
        }
        return s;
    }

    Stereo constant (int n, float v) { return { std::vector<float> ((size_t) n, v), std::vector<float> ((size_t) n, v) }; }
    Stereo silence (int n) { return constant (n, 0.0f); }

    Stereo impulse (int n, int at = 0)
    {
        auto s = silence (n);
        s.l[(size_t) at] = s.r[(size_t) at] = 1.0f;
        return s;
    }

    float maxDiff (const Stereo& a, const Stereo& b)
    {
        float d = 0.0f;
        for (size_t i = 0; i < a.l.size(); ++i)
            d = std::max ({ d, std::abs (a.l[i] - b.l[i]), std::abs (a.r[i] - b.r[i]) });
        return d;
    }

    bool allFinite (const Stereo& s, float bound)
    {
        for (size_t i = 0; i < s.l.size(); ++i)
            if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i]) || std::abs (s.l[i]) > bound || std::abs (s.r[i]) > bound)
                return false;
        return true;
    }

    float peak (const Stereo& s)
    {
        float m = 0.0f;
        for (size_t i = 0; i < s.l.size(); ++i) m = std::max ({ m, std::abs (s.l[i]), std::abs (s.r[i]) });
        return m;
    }

    int firstAbove (const std::vector<float>& v, float thr)
    {
        for (size_t i = 0; i < v.size(); ++i) if (std::abs (v[i]) > thr) return (int) i;
        return -1;
    }

    // ---- configurations -----------------------------------------------------------------------
    using Mod = overlay::modulator::ModulatorProcessor;
    using Dly = overlay::delay::DelayProcessor;
    using Ret = overlay::retrocolor::RetroColorProcessor;

    void allModulationOn (Mod& p)
    {
        for (auto id : { "fmodOn", "chorusOn", "flangerOn", "phaserOn", "tremOn", "panOn", "rotaryOn" })
            setParam (p, id, 1.0f);
        setParam (p, "tremDepth", 0.8f);
        setParam (p, "tremStereo", 90.0f);
    }

    // Deterministic modules only: Hum noise (no RNG), wobble, distort, digital, space, magnetic.
    void retroDeterministic (Ret& p)
    {
        setParam (p, "noiseOn", 1.0f);  setParam (p, "noiseType", 2.0f);  setParam (p, "noiseLevel", 0.3f);
        setParam (p, "wobbleOn", 1.0f); setParam (p, "wobbleRate", 0.7f); setParam (p, "wobbleDepth", 0.6f);
        setParam (p, "wobbleStereo", 0.8f);
        setParam (p, "distortOn", 1.0f);
        setParam (p, "digitalOn", 1.0f);
        setParam (p, "spaceOn", 1.0f);
        setParam (p, "magneticOn", 1.0f); setParam (p, "magneticFlutter", 0.8f);
    }

    void delayDeterministic (Dly& p)
    {
        setParam (p, "mode", 1.0f);  // Tape (BBD uses an RNG seeded from the clock)
        setParam (p, "sync", 0.0f);  setParam (p, "timeMs", 120.0f);
        setParam (p, "feedback", 0.5f); setParam (p, "age", 0.5f); setParam (p, "modDepth", 0.5f);
        setParam (p, "diffusion", 0.3f); setParam (p, "duck", 0.3f); setParam (p, "mix", 0.6f);
    }

    template <class P, class Cfg>
    void blockSizeIndependence (const char* name, Cfg cfg, float tol)
    {
        std::printf ("%s: output must not depend on host block size\n", name);
        const auto in = sine (2 * (int) kSr, 220.0f, 330.0f, 0.5f);
        Stereo ref;
        bool first = true;
        float worst = 0.0f;

        for (int block : { 64, 512, 4096 })
        {
            P p;
            cfg (p);
            const auto out = render (p, in, block);
            if (first) { ref = out; first = false; }
            else worst = std::max (worst, maxDiff (ref, out));
        }

        check (worst <= tol, juce::String (name) + " max diff across block sizes 64/512/4096 = " + juce::String (worst, 6)
                                 + " (tol " + juce::String (tol, 6) + ")");
    }

    int countUpCrossings (const std::vector<float>& v, size_t from, float level)
    {
        int c = 0;
        for (size_t i = from + 1; i < v.size(); ++i)
            if (v[i - 1] < level && v[i] >= level) ++c;
        return c;
    }

    // Every RNG-driven Lo-Fi path at once: vinyl noise, flux on every module, clock
    // jitter, dropouts. All randomness is per instance, so this must still be
    // block-size independent.
    void retroRandom (Ret& p)
    {
        setParam (p, "noiseOn", 1.0f);  setParam (p, "noiseType", 0.0f);  setParam (p, "noiseLevel", 0.4f);
        setParam (p, "noiseFollow", 0.3f); setParam (p, "noiseDuck", 0.2f);
        setParam (p, "wobbleOn", 1.0f); setParam (p, "wobbleMix", 0.7f);
        setParam (p, "distortOn", 1.0f); setParam (p, "distortMode", 4.0f);
        setParam (p, "digitalOn", 1.0f); setParam (p, "digitalRate", 0.8f); setParam (p, "digitalBalance", 0.2f);
        setParam (p, "magneticOn", 1.0f); setParam (p, "magneticDropouts", 1.0f); setParam (p, "magneticStereo", 1.0f);
        setParam (p, "spaceOn", 1.0f);
        setParam (p, "flux", 1.0f);
        setParam (p, "lowCut", 80.0f); setParam (p, "highCut", 9000.0f); setParam (p, "cutSlope", 1.0f);
    }

    float rmsDb (const std::vector<float>& v, size_t from = 0)
    {
        double acc = 0.0;
        for (size_t i = from; i < v.size(); ++i) acc += (double) v[i] * v[i];
        return (float) juce::Decibels::gainToDecibels (std::sqrt (acc / (double) juce::jmax ((size_t) 1, v.size() - from)), -200.0);
    }

    float maxStep (const std::vector<float>& v, size_t from)
    {
        float m = 0.0f;
        for (size_t i = from + 1; i < v.size(); ++i) m = std::max (m, std::abs (v[i] - v[i - 1]));
        return m;
    }

    int zeroUpCrossings (const std::vector<float>& v, size_t from) { return countUpCrossings (v, from, 0.0f); }

    juce::File writeSineWav (double fileRate, float hz, int channels)
    {
        auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("overlay_lofi_test_noise.wav");
        f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), fileRate, (unsigned) channels, 24, {}, 0));
        if (w == nullptr) return {};
        os.release();
        juce::AudioBuffer<float> b (channels, (int) fileRate);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (c, i, 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * hz * (float) i / (float) fileRate));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    }

    // ---- Delay phase 2 --------------------------------------------------------------------
    void delayClean (Dly& p)
    {
        setParam (p, "mode", 0.0f); setParam (p, "age", 0.0f); setParam (p, "sync", 0.0f);
        setParam (p, "feedback", 0.0f); setParam (p, "mix", 1.0f); setParam (p, "drive", 0.0f);
        setParam (p, "lowCut", 20.0f); setParam (p, "highCut", 20000.0f); setParam (p, "modDepth", 0.0f);
        setParam (p, "diffusion", 0.0f); setParam (p, "duck", 0.0f);
    }

    // Arrival time (ms) of the loudest peak inside [fromMs, toMs).
    double peakMs (const std::vector<float>& v, double fromMs, double toMs, float* level = nullptr)
    {
        const auto a = (size_t) juce::jmax (0.0, fromMs * kSr / 1000.0), b = (size_t) juce::jmin ((double) v.size(), toMs * kSr / 1000.0);
        size_t best = a; float m = 0.0f;
        for (size_t i = a; i < b; ++i) if (std::abs (v[i]) > m) { m = std::abs (v[i]); best = i; }
        if (level) *level = m;
        return (double) best * 1000.0 / kSr;
    }

    float peakIn (const std::vector<float>& v, double fromMs, double toMs) { float l = 0.0f; peakMs (v, fromMs, toMs, &l); return l; }

    void delayDeterministic2 (Dly& p)
    {
        setParam (p, "mode", 2.0f);   // BBD: now per-instance RNG, so deterministic
        setParam (p, "style", 2.0f); setParam (p, "ratio", 7.0f);
        setParam (p, "sync", 1.0f); setParam (p, "noteDiv", 9.0f);
        setParam (p, "feedback", 0.7f); setParam (p, "groove", 30.0f); setParam (p, "feel", -12.0f); setParam (p, "accent", 60.0f);
        setParam (p, "diffusion", 0.4f); setParam (p, "duck", 0.4f); setParam (p, "duckThreshold", -30.0f); setParam (p, "mix", 0.6f);
    }

    void delayPhase2()
    {
        blockSizeIndependence<Dly> ("Delay (BBD, ping-pong, groove/feel/accent, duck)", delayDeterministic2, 1.0e-4f);

        for (int mode : { 0, 1, 5 })
        {   // Informational CPU cost (not a check). Ghost = two 127-tap Hilbert FIRs per stage and side.
            Dly p; delayDeterministic2 (p); setParam (p, "style", 1.0f); setParam (p, "mode", (float) mode);
            const auto in = sine (10 * (int) kSr, 220.0f, 330.0f, 0.5f);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            render (p, in, 512);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            std::printf ("    CPU mode %d (Dual, diffusion, duck, groove): 10 s stereo in %.0f ms (%.1f%% of real time, one core)\n", mode, ms, ms / 100.0);
        }

        {   // Time changes never jump: Digital crossfades, Tape glides (was a GAP).
            for (int mode : { 0, 1 })
            {
                auto in = sine ((int) kSr, 1000.0f, 1000.0f, 0.5f);
                Dly p; delayClean (p); setParam (p, "mode", (float) mode); setParam (p, "timeMs", 100.0f);
                const int jumpBlock = 40;
                const auto out = render (p, in, 512, [&] (int b) { if (b == jumpBlock) setParam (p, "timeMs", 400.0f); });
                float base = 0.0f, atJump = 0.0f;
                for (size_t i = 6000; i < (size_t) (jumpBlock * 512 - 1); ++i) base = std::max (base, std::abs (out.l[i] - out.l[i - 1]));
                for (size_t i = (size_t) (jumpBlock * 512 - 1); i < out.l.size(); ++i) atJump = std::max (atJump, std::abs (out.l[i] - out.l[i - 1]));
                check (atJump < 1.5f * base + 1.0e-4f, juce::String (mode == 0 ? "Digital crossfade" : "Tape glide") + ": time 100 -> 400 ms, max step "
                                                          + juce::String (atJump, 3) + " vs steady " + juce::String (base, 3));
            }
        }

        {   // Note values incl. dotted and triplet (120 BPM when the host has no tempo).
            auto first = [] (int note)
            {
                Dly p; delayClean (p); setParam (p, "sync", 1.0f); setParam (p, "noteDiv", (float) note);
                return peakMs (render (p, impulse (48000), 512).l, 1.0, 1000.0);
            };
            const auto dotted8 = first (9), trip4 = first (10), note64 = first (0);
            check (std::abs (dotted8 - 375.0) < 0.1, "1/8D at 120 BPM = " + juce::String (dotted8, 2) + " ms (want 375)");
            check (std::abs (trip4 - 333.33) < 0.1, "1/4T at 120 BPM = " + juce::String (trip4, 2) + " ms (want 333.33)");
            check (std::abs (note64 - 31.25) < 0.1, "1/64 at 120 BPM = " + juce::String (note64, 2) + " ms (want 31.25)");
        }

        {   // Groove: +50% swing -> echoes at 1.5d, 2d, 3.5d, 4d (odd repeats late).
            Dly p; delayClean (p); setParam (p, "timeMs", 100.0f); setParam (p, "feedback", 0.9f); setParam (p, "groove", 50.0f);
            const auto out = render (p, impulse (48000), 512);
            const auto e1 = peakMs (out.l, 1, 175), e2 = peakMs (out.l, 175, 275), e3 = peakMs (out.l, 275, 375), e4 = peakMs (out.l, 375, 450);
            check (std::abs (e1 - 150) < 0.2 && std::abs (e2 - 200) < 0.2 && std::abs (e3 - 350) < 0.2 && std::abs (e4 - 400) < 0.2,
                   "swing +50%: echoes at " + juce::String (e1, 1) + ", " + juce::String (e2, 1) + ", " + juce::String (e3, 1) + ", " + juce::String (e4, 1) + " ms (want 150, 200, 350, 400)");
        }

        {   // Feel: drag/rush shift the whole train, spacing unchanged.
            auto echoes = [] (float feelMs)
            {
                Dly p; delayClean (p); setParam (p, "timeMs", 100.0f); setParam (p, "feedback", 0.8f); setParam (p, "feel", feelMs);
                const auto out = render (p, impulse (48000), 512);
                return std::make_pair (peakMs (out.l, 1, 150), peakMs (out.l, 150, 250));
            };
            const auto drag = echoes (20.0f), rush = echoes (-20.0f);
            check (std::abs (drag.first - 120) < 0.2 && std::abs (drag.second - 220) < 0.2 && std::abs (rush.first - 80) < 0.2 && std::abs (rush.second - 180) < 0.2,
                   "feel +20 ms: " + juce::String (drag.first, 1) + "/" + juce::String (drag.second, 1) + " ms, -20 ms: " + juce::String (rush.first, 1) + "/" + juce::String (rush.second, 1) + " ms");
        }

        {   // Accent +100%: odd repeats +6 dB, even -6 dB, relative to accent 0 (so loop filtering cancels).
            auto oddOverEven = [] (float acc)
            {
                Dly p; delayClean (p); setParam (p, "timeMs", 100.0f); setParam (p, "feedback", 1.0f); setParam (p, "accent", acc);
                auto in = impulse (48000); in.l[0] = in.r[0] = 0.1f;
                const auto out = render (p, in, 512);
                return juce::Decibels::gainToDecibels (peakIn (out.l, 50, 150) / peakIn (out.l, 150, 250));
            };
            const auto db = oddOverEven (100.0f) - oddOverEven (0.0f);
            check (std::abs (db - 12.0f) < 0.3f, "accent +100%: repeat 1 vs 2 moves by " + juce::String (db, 2) + " dB (want +12)");
        }

        {   // Echo level: a unit impulse comes back at unity through a clean loop, at any
            // fractional time (the ring read used to lose it just above integer delays).
            float worst = 1.0f;
            for (float ms : { 100.0f, 100.00001f, 100.0001f, 100.3f, 1234.5f })
            {
                Dly p; delayClean (p); setParam (p, "timeMs", ms); setParam (p, "highCut", 20000.0f);
                auto in = impulse (2 * (int) kSr); in.l[0] = in.r[0] = 0.25f;
                const auto out = render (p, in, 512);
                // energy of the echo = energy of the input through the (near-flat) loop filters
                double e = 0.0; for (auto v : out.l) e += (double) v * v;
                worst = std::min (worst, (float) std::sqrt (e) / 0.25f);
            }
            check (worst > 0.65f, "impulse echo energy at fractional times, worst " + juce::String (worst, 3) + " of the input (was ~0.002 just above an integer delay)");
        }

        {   // Ping-pong: a centred source bounces L, R, L... (was cross-feed only: no bounce on mono sources).
            Dly p; delayClean (p); setParam (p, "style", 2.0f); setParam (p, "timeMs", 100.0f); setParam (p, "feedback", 0.8f);
            const auto out = render (p, impulse (48000), 512);
            const auto l1 = peakIn (out.l, 50, 150), r1 = peakIn (out.r, 50, 150), l2 = peakIn (out.l, 150, 250), r2 = peakIn (out.r, 150, 250);
            check (l1 > 0.1f && r1 < 1.0e-4f && r2 > 0.1f && l2 < 1.0e-4f,
                   "ping-pong: echo 1 L " + juce::String (l1, 3) + " / R " + juce::String (r1, 5) + ", echo 2 L " + juce::String (l2, 5) + " / R " + juce::String (r2, 3));
        }

        {   // User L:R ratio (Dual): 1:2 puts the right echo at twice the left time.
            Dly p; delayClean (p); setParam (p, "style", 1.0f); setParam (p, "ratio", 0.0f); setParam (p, "timeMs", 100.0f);
            const auto out = render (p, impulse (48000), 512);
            const auto l = peakMs (out.l, 1, 400), r = peakMs (out.r, 1, 400);
            check (std::abs (l - 100) < 0.2 && std::abs (r - 200) < 0.2, "dual 1:2: L " + juce::String (l, 1) + " ms, R " + juce::String (r, 1) + " ms");
        }

        {   // Input gain scales the echo, not the dry.
            auto echo = [] (float db)
            {
                Dly p; delayClean (p); setParam (p, "timeMs", 50.0f); setParam (p, "inputGain", db);
                auto in = impulse (24000); in.l[0] = in.r[0] = 0.05f;
                return peakIn (render (p, in, 512).l, 10, 100);
            };
            const auto ratioDb = juce::Decibels::gainToDecibels (echo (6.0f) / echo (0.0f));
            check (std::abs (ratioDb - 6.0f) < 0.1f, "input +6 dB -> echo +" + juce::String (ratioDb, 2) + " dB");
        }

        {   // Feedback above 100% is soft-limited: bounded near 2, not a +/-6..8 hard clip.
            Dly p; delayClean (p); setParam (p, "timeMs", 20.0f); setParam (p, "feedback", 1.1f); setParam (p, "drive", 0.0f);
            const auto out = render (p, sine (4 * (int) kSr, 300.0f, 300.0f, 0.9f), 512);
            check (allFinite (out, 2.05f), "feedback 110% runaway peak " + juce::String (peak (out), 3) + " (want <= 2)");
        }

        {   // Freeze holds the loop and blocks new input; Clear empties it.
            Dly p; delayClean (p); setParam (p, "timeMs", 200.0f); setParam (p, "feedback", 0.3f);
            auto in = silence (5 * (int) kSr);
            for (int i = 0; i < 9600; ++i) in.l[(size_t) i] = in.r[(size_t) i] = 0.4f * std::sin (2.0f * 3.14159265f * 440.0f * (float) i / 48000.0f);
            for (size_t i = 48000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0.4f * std::sin (2.0f * 3.14159265f * 3000.0f * (float) i / 48000.0f);
            bool cleared = false;
            const auto out = render (p, in, 512, [&] (int b)
            {
                if (b == 20) setParam (p, "freeze", 1.0f);          // ~0.21 s: loop full of the 440 Hz burst
                if (b == 400 && ! cleared) { p.clearEchoes(); cleared = true; }
            });
            auto rmsWin = [&] (double a, double b) { return rmsDb (std::vector<float> (out.l.begin() + (int) (a * kSr), out.l.begin() + (int) (b * kSr))); };
            const auto early = rmsWin (1.0, 1.5), late = rmsWin (3.0, 3.5), afterClear = rmsWin (4.4, 5.0);
            check (early > -30.0f && std::abs (early - late) < 1.0f, "freeze holds: " + juce::String (early, 1) + " dB at 1 s, " + juce::String (late, 1) + " dB at 3 s");
            check (afterClear < -100.0f, "clear empties the loop: " + juce::String (afterClear, 1) + " dB after Clear");
        }

        {   // Duck threshold and release.
            auto wet = [] (float thr, float release, bool stopInput, double fromS, double toS)
            {
                Dly p; delayClean (p); setParam (p, "timeMs", 30.0f); setParam (p, "feedback", 0.95f);
                setParam (p, "duck", 1.0f); setParam (p, "duckThreshold", thr); setParam (p, "duckRelease", release);
                auto in = sine (3 * (int) kSr, 500.0f, 500.0f, 0.1f);     // -20 dBFS
                if (stopInput) for (size_t i = (size_t) kSr; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0.0f;
                p.setPlayConfigDetails (2, 2, kSr, 512);
                const auto out = render (p, in, 512);
                return rmsDb (std::vector<float> (out.l.begin() + (int) (fromS * kSr), out.l.begin() + (int) (toS * kSr)));
            };
            const auto above = wet (-10.0f, 100.0f, false, 0.5, 1.0), below = wet (-40.0f, 100.0f, false, 0.5, 1.0);
            check (above > below + 20.0f, "threshold: -20 dBFS input under a -10 dB threshold is not ducked (" + juce::String (above, 1)
                                              + " dB) vs over -40 dB (" + juce::String (below, 1) + " dB)");
            const auto fast = wet (-40.0f, 50.0f, true, 1.1, 1.3), slow = wet (-40.0f, 2000.0f, true, 1.1, 1.3);
            check (fast > slow + 6.0f, "release: echoes return sooner with 50 ms (" + juce::String (fast, 1) + " dB) than 2 s (" + juce::String (slow, 1) + " dB)");
        }

        {   // Tap tempo, halve, double.
            Dly p; setParam (p, "sync", 1.0f); setParam (p, "noteDiv", 8.0f);
            p.halveTime();  const auto h = (int) p.paramValue ("noteDiv");
            setParam (p, "noteDiv", 9.0f); p.doubleTime(); const auto d = (int) p.paramValue ("noteDiv");
            check (h == 5 && d == 12, "halve 1/8 -> " + Dly::noteNames()[h] + ", double 1/8D -> " + Dly::noteNames()[d]);

            // Measure the interval the plugin's own way, from its own clock.
            // juce::Thread::sleep guarantees *at least* the requested delay, so
            // asserting a window around 250 ms measures the OS scheduler, not
            // tap tempo: on a loaded 1-core host the overrun was 16-80 ms and
            // the check failed 6 times in 10 runs while the DSP was correct.
            const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
            const auto s0 = now(); p.tapTempo();
            juce::Thread::sleep (250);
            const auto s1 = now(); p.tapTempo();
            juce::Thread::sleep (250);
            const auto s2 = now(); p.tapTempo();
            const auto measured = (s2 - s0) / 2.0;   // the plugin's (last-first)/(n-1)
            const auto t = p.paramValue ("timeMs");
            // Loose bound on the environment: the taps really were ~tap-length.
            check (measured > 200.0 && measured < 400.0, "tap intervals are ~250 ms (got " + juce::String (measured, 1) + " ms)");
            // Tight bound on the behaviour: the derived tempo is the measured one.
            check (! p.boolParam ("sync") && std::abs (t - (float) measured) < 5.0f,
                   "tap tempo derives the measured interval " + juce::String (measured, 1)
                   + " ms (param reports " + juce::String (t, 1) + " ms)");
        }

        {   // Old sessions: Dual (x1.25) / Ratio (x1.5) spacing and the old note value carry over.
            auto recall = [] (float styleIdx, float legacyDivision)
            {
                Dly a; setParam (a, "style", styleIdx); setParam (a, "division", legacyDivision);
                auto xml = a.apvts.copyState().createXml();
                for (auto* e : xml->getChildIterator())
                    if (e->getStringAttribute ("id") == "noteDiv" || e->getStringAttribute ("id") == "ratio") e->setAttribute ("id", "gone");
                juce::MemoryBlock mb; juce::AudioProcessor::copyXmlToBinary (*xml, mb);
                Dly b; b.setStateInformation (mb.getData(), (int) mb.getSize());
                return std::make_pair ((int) b.paramValue ("noteDiv"), (int) b.paramValue ("ratio"));
            };
            const auto dual = recall (1.0f, 6.0f), rat = recall (3.0f, 4.0f), single = recall (0.0f, 0.0f);
            check (dual.first == 11 && dual.second == 3 && rat.first == 8 && rat.second == 1 && single.first == 2 && single.second == 4,
                   "legacy recall: Dual 1/4 -> " + Dly::noteNames()[dual.first] + " ratio idx " + juce::String (dual.second)
                       + "; Ratio 1/8 -> " + Dly::noteNames()[rat.first] + " ratio idx " + juce::String (rat.second)
                       + "; Single 1/32 -> " + Dly::noteNames()[single.first]);
        }

        {   // Saturation type is real (Tube differs from Tape on a hot echo).
            auto render1 = [] (float type)
            {
                Dly p; delayClean (p); setParam (p, "timeMs", 50.0f); setParam (p, "drive", 18.0f); setParam (p, "satType", type);
                return render (p, sine ((int) kSr / 2, 200.0f, 200.0f, 0.8f), 512);
            };
            check (maxDiff (render1 (0.0f), render1 (1.0f)) > 0.01f, "saturation type changes the echo (tape vs tube)");
        }
    }

    void delayRhythmCfg (Dly& p)
    {
        setParam (p, "style", 4.0f); setParam (p, "mode", 1.0f); setParam (p, "sync", 1.0f);
        setParam (p, "rhythmTaps", 5.0f); setParam (p, "rhythmShape", 3.0f); setParam (p, "rhythmPan", 1.0f);
        setParam (p, "feedback", 0.6f); setParam (p, "feel", 8.0f); setParam (p, "accent", 40.0f); setParam (p, "mix", 0.7f);
    }

    void delayRhythm()
    {
        std::printf ("\n== Delay Rhythm Echo (8 taps) ==\n");
        blockSizeIndependence<Dly> ("Delay Rhythm (tape, 6 taps, swell, alternate pan, feedback)", delayRhythmCfg, 1.0e-4f);

        auto base = [] (Dly& p)
        {
            delayClean (p); setParam (p, "style", 4.0f); setParam (p, "sync", 1.0f);   // 120 BPM: 1 beat = 500 ms
            setParam (p, "rhythmLength", 1.0f);                                         // 2 beats = 1000 ms
        };

        {   // Default pattern: two taps at 3/8 and 6/8 of the pattern; the One is silent without feedback.
            Dly p; base (p);
            auto in = impulse (2 * (int) kSr); in.l[0] = in.r[0] = 0.05f;   // small: the loop saturator stays linear
            const auto out = render (p, in, 512);
            float a = 0.0f, b = 0.0f;
            const auto t1 = peakMs (out.l, 1, 500, &a), t2 = peakMs (out.l, 500, 900, &b);
            const auto one = peakIn (out.l, 950, 1100);
            check (std::abs (t1 - 375) < 0.2 && std::abs (t2 - 750) < 0.2 && one < 1.0e-5f,
                   "taps at " + juce::String (t1, 1) + " / " + juce::String (t2, 1) + " ms (want 375 / 750), One without feedback " + juce::String (one, 5));
            check (std::abs (b / a - 0.7f) < 0.02f, "tap levels follow the pattern: tap 2 / tap 1 = " + juce::String (b / a, 3) + " (want 0.70)");
        }

        {   // Feedback repeats the whole pattern; the One sounds at the pattern length.
            Dly p; base (p); setParam (p, "feedback", 0.5f);
            const auto out = render (p, impulse (3 * (int) kSr), 512);
            float first = 0.0f, one = 0.0f, rep = 0.0f;
            peakMs (out.l, 1, 500, &first);
            const auto tOne = peakMs (out.l, 950, 1100, &one), tRep = peakMs (out.l, 1300, 1450, &rep);
            check (std::abs (tOne - 1000) < 0.2 && std::abs (tRep - 1375) < 0.2 && std::abs (rep / first - 0.5f) < 0.05f,
                   "feedback 50%: One at " + juce::String (tOne, 1) + " ms, pattern repeats at " + juce::String (tRep, 1) + " ms at " + juce::String (rep / first, 2) + "x");
        }

        {   // Taps count, and Decay shape: later taps quieter.
            Dly p; base (p); setParam (p, "rhythmTaps", 3.0f); setParam (p, "rhythmShape", 1.0f);   // 4 taps: 1/8, 3/8, 2/4, 6/8
            for (int k = 1; k <= 8; ++k) setParam (p, ("rhythmLvl" + juce::String (k)).toRawUTF8(), 1.0f);
            const auto out = render (p, impulse (2 * (int) kSr), 512);
            const float l1 = peakIn (out.l, 100, 150), l2 = peakIn (out.l, 350, 400), l3 = peakIn (out.l, 480, 530), l4 = peakIn (out.l, 730, 780);
            check (l1 > l2 && l2 > l3 && l3 > l4 && l4 > 0.1f * l1,
                   "4 taps with Decay shape: " + juce::String (l1, 3) + " > " + juce::String (l2, 3) + " > " + juce::String (l3, 3) + " > " + juce::String (l4, 3));
        }

        {   // Alternate pan: first tap leans left, second right.
            Dly p; base (p); setParam (p, "rhythmPan", 1.0f);
            const auto out = render (p, impulse (2 * (int) kSr), 512);
            const float l1 = peakIn (out.l, 300, 450), r1 = peakIn (out.r, 300, 450), l2 = peakIn (out.l, 700, 800), r2 = peakIn (out.r, 700, 800);
            check (l1 > 2.0f * r1 && r2 > 2.0f * l2, "alternate pan: tap 1 L/R " + juce::String (l1, 3) + "/" + juce::String (r1, 3) + ", tap 2 L/R " + juce::String (l2, 3) + "/" + juce::String (r2, 3));
        }

        {   // Moving a tap moves the echo, without a click (heads crossfade).
            auto in = sine (2 * (int) kSr, 1000.0f, 1000.0f, 0.5f);
            Dly p; base (p); setParam (p, "rhythmTaps", 0.0f);
            const auto out = render (p, in, 512, [&] (int b) { if (b == 60) setParam (p, "rhythmPos1", 0.5f); });
            float steady = 0.0f, atMove = 0.0f;
            for (size_t i = 25000; i < 30000; ++i) steady = std::max (steady, std::abs (out.l[i] - out.l[i - 1]));
            for (size_t i = 60 * 512; i < 60 * 512 + 4096; ++i) atMove = std::max (atMove, std::abs (out.l[i] - out.l[i - 1]));
            check (atMove < 1.5f * steady + 1.0e-4f, "moving a tap: max step " + juce::String (atMove, 3) + " vs steady " + juce::String (steady, 3));
        }
    }

    // ---- Modulator shapers (Phase 3) -------------------------------------------------------
    struct FakePlayHead : juce::AudioPlayHead
    {
        double bpm { 120.0 }, ppq { 0.0 };
        bool playing { true };
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo i;
            i.setBpm (bpm);
            i.setIsPlaying (playing);
            i.setPpqPosition (ppq);
            return i;
        }
    };

    // Renders with a host transport that advances with the audio (optionally
    // starting at `startPpq`), and optional MIDI note-ons at given samples.
    Stereo renderHost (Mod& p, const Stereo& in, int block, FakePlayHead& ph, double startPpq = 0.0, std::vector<int> noteOns = {},
                       const std::function<void (int)>& atBlock = {})
    {
        p.setPlayHead (&ph);
        p.setPlayConfigDetails (2, 2, kSr, block);
        p.prepareToPlay (kSr, block);
        const int total = (int) in.l.size();
        Stereo out { std::vector<float> ((size_t) total), std::vector<float> ((size_t) total) };
        int blockIndex = 0;
        for (int pos = 0; pos < total; pos += block, ++blockIndex)
        {
            const int n = std::min (block, total - pos);
            juce::AudioBuffer<float> buf (2, n);
            std::copy (in.l.begin() + pos, in.l.begin() + pos + n, buf.getWritePointer (0));
            std::copy (in.r.begin() + pos, in.r.begin() + pos + n, buf.getWritePointer (1));
            juce::MidiBuffer midi;
            for (int t : noteOns) if (t >= pos && t < pos + n) midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), t - pos);
            ph.ppq = startPpq + (double) pos / kSr * ph.bpm / 60.0;
            if (atBlock) atBlock (blockIndex);
            p.processBlock (buf, midi);
            std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
            std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, out.r.begin() + pos);
        }
        p.setPlayHead (nullptr);
        return out;
    }

    // Volume shaper as a probe: DC 1.0 in -> the output IS the shaper's gain.
    void volumeProbe (Mod& p, const char* curve, float rateIndex = 8.0f)
    {
        setParam (p, "shVolOn", 1.0f); setParam (p, "shVolRate", rateIndex); setParam (p, "shVolDepth", 1.0f); setParam (p, "smooth", 0.0f);
        setParam (p, "chorusOn", 0.0f);
        p.setCurveText (0, curve, false);
    }

    constexpr const char* kRamp = "CV1|2|0,0,0|0.999,1,0";   // linear 0 -> 1 over the cycle

    void modulatorShapers()
    {
        std::printf ("\n== Modulator shapers (Phase 3) ==\n");

        {   // Host sync: phase = host PPQ / cycle, sample-accurate. 120 BPM, 1/4 = 0.5 s cycle.
            Mod p; volumeProbe (p, kRamp);
            FakePlayHead ph;
            const auto out = renderHost (p, constant ((int) kSr, 1.0f), 512, ph);
            const float at0 = out.l[0], atQ = out.l[6000], atH = out.l[12000], at3Q = out.l[18000], wrap = out.l[24000];
            check (std::abs (at0) < 2e-3f && std::abs (atQ - 0.25f) < 2e-3f && std::abs (atH - 0.5f) < 2e-3f && std::abs (at3Q - 0.75f) < 2e-3f && std::abs (wrap) < 2e-3f,
                   "1/4 ramp at 120 BPM: gain at 0/125/250/375/500 ms = " + juce::String (at0, 3) + " " + juce::String (atQ, 3) + " "
                       + juce::String (atH, 3) + " " + juce::String (at3Q, 3) + " " + juce::String (wrap, 3) + " (want 0 .25 .5 .75 0)");
        }

        {   // The phase follows the host position, not the plugin start: start at beat 0.5.
            Mod p; volumeProbe (p, kRamp);
            FakePlayHead ph;
            const auto out = renderHost (p, constant (4800, 1.0f), 512, ph, 0.5);
            check (std::abs (out.l[0] - 0.5f) < 2e-3f, "host at beat 0.5 -> shaper starts mid-cycle: " + juce::String (out.l[0], 3));
        }

        for (int block : { 64, 480, 4096 })
        {   // Block-size independence with a moving transport (all six shapers on).
            static Stereo ref;
            Mod p;
            for (auto pre : { "shVol", "shFlt", "shPan", "shWid", "shCrs", "shDrv" })
            {
                setParam (p, (juce::String (pre) + "On").toRawUTF8(), 1.0f);
                setParam (p, (juce::String (pre) + "Env").toRawUTF8(), 0.3f);
            }
            setParam (p, "shFltRate", 12.0f); setParam (p, "shCrsRate", 14.0f);
            FakePlayHead ph;
            const auto out = renderHost (p, sine ((int) kSr, 220.0f, 330.0f, 0.5f), block, ph);
            if (block == 64) ref = out;
            else check (maxDiff (ref, out) < 1.0e-5f, "all shapers, host sync: block " + juce::String (block) + " vs 64 diff " + juce::String (maxDiff (ref, out), 7));
        }

        {   // Dotted and triplet rates: 1/8D = 0.75 beat = 375 ms at 120 BPM.
            Mod p; volumeProbe (p, kRamp, 10.0f);
            FakePlayHead ph;
            const auto out = renderHost (p, constant ((int) kSr, 1.0f), 512, ph);
            check (std::abs (out.l[9000] - 0.5f) < 2e-3f && std::abs (out.l[18000]) < 2e-3f,
                   "1/8D: half-way at 187.5 ms (" + juce::String (out.l[9000], 3) + "), wraps at 375 ms (" + juce::String (out.l[18000], 3) + ")");
        }

        {   // Transport stopped: free-runs at the host tempo from where it was.
            Mod p; volumeProbe (p, kRamp);
            FakePlayHead ph; ph.playing = false;
            const auto out = renderHost (p, constant ((int) kSr, 1.0f), 512, ph);
            check (std::abs (out.l[6000] - 0.25f) < 2e-3f, "stopped transport free-runs: gain at 125 ms = " + juce::String (out.l[6000], 3));
        }

        {   // MIDI retrigger: a note-on restarts the cycle at its exact sample.
            Mod p; volumeProbe (p, kRamp); setParam (p, "trigMode", 1.0f);
            FakePlayHead ph;
            const auto out = renderHost (p, constant ((int) kSr, 1.0f), 512, ph, 0.0, { 10000 });
            check (out.l[9999] > 0.3f && std::abs (out.l[10000]) < 2e-3f && std::abs (out.l[16000] - 0.25f) < 2e-3f,
                   "MIDI note at sample 10000: gain " + juce::String (out.l[9999], 3) + " -> " + juce::String (out.l[10000], 3) + ", 125 ms later " + juce::String (out.l[16000], 3));
        }

        {   // Audio retrigger: a transient restarts the cycle.
            Mod p; volumeProbe (p, kRamp); setParam (p, "trigMode", 2.0f); setParam (p, "trigThreshold", -30.0f);
            auto in = constant ((int) kSr, 0.0f);
            for (size_t i = 20000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0.5f;
            FakePlayHead ph;
            const auto out = renderHost (p, in, 512, ph);
            // gain = out / 0.5 just after the onset should be near the start of the ramp
            const float g = out.l[20100] / 0.5f;
            check (g < 0.02f, "audio transient at 20000 restarts the cycle: gain 2 ms later " + juce::String (g, 3));
        }

        {   // Filter: curve 0 -> cutoff at Low (200 Hz); curve 1 -> High (20 kHz).
            auto level = [] (const char* curve)
            {
                Mod p; setParam (p, "shFltOn", 1.0f); setParam (p, "shFltDepth", 1.0f); setParam (p, "fltLo", 200.0f); setParam (p, "fltHi", 20000.0f);
                setParam (p, "chorusOn", 0.0f);
                p.setCurveText (1, curve, false);
                FakePlayHead ph;
                return rmsDb (renderHost (p, sine ((int) kSr / 2, 3000.0f, 3000.0f, 0.5f), 512, ph).l, 4800);
            };
            const auto closed = level ("CV1|2|0,0,0|0.5,0,0"), open = level ("CV1|2|0,1,0|0.5,1,0");
            check (open > -10.0f && closed < open - 25.0f, "filter: 3 kHz at curve 0 (200 Hz LP) " + juce::String (closed, 1) + " dB vs curve 1 " + juce::String (open, 1) + " dB");
        }

        {   // Pan hard left silences the right; Width at curve 0 is mono.
            Mod p; setParam (p, "shPanOn", 1.0f); setParam (p, "shPanDepth", 1.0f); p.setCurveText (2, "CV1|2|0,0,0|0.5,0,0", false);
            FakePlayHead ph;
            const auto out = renderHost (p, sine (24000, 300.0f, 300.0f, 0.5f), 512, ph);
            check (peak ({ out.r, out.r }) < 1.0e-6f && peak ({ out.l, out.l }) > 0.49f, "pan curve 0, depth 100%: right " + juce::String (peak ({ out.r, out.r }), 6) + ", left " + juce::String (peak ({ out.l, out.l }), 3));
            Mod q; setParam (q, "shWidOn", 1.0f); setParam (q, "shWidDepth", 1.0f); q.setCurveText (3, "CV1|2|0,0,0|0.5,0,0", false);
            setParam (q, "chorusOn", 0.0f);
            const auto o2 = renderHost (q, sine (24000, 300.0f, 450.0f, 0.5f), 512, ph);
            check (maxDiff ({ o2.l, o2.l }, { o2.r, o2.r }) < 1.0e-6f, "width curve 0: mono (L == R)");
        }

        {   // Crush at curve 1: few levels; Drive at curve 1: adds harmonics, stays bounded.
            Mod p; setParam (p, "shCrsOn", 1.0f); setParam (p, "shCrsDepth", 1.0f); setParam (p, "crsBits", 3.0f); setParam (p, "crsDown", 1.0f);
            setParam (p, "chorusOn", 0.0f);
            p.setCurveText (4, "CV1|2|0,1,0|0.5,1,0", false);
            FakePlayHead ph;
            const auto out = renderHost (p, sine (24000, 100.0f, 100.0f, 0.9f), 512, ph);
            std::set<float> levels (out.l.begin() + 2000, out.l.end());
            check (levels.size() <= 9, "crush 3 bits: " + juce::String ((int) levels.size()) + " distinct levels (want <= 9)");
            Mod d; setParam (d, "shDrvOn", 1.0f); setParam (d, "shDrvDepth", 1.0f); setParam (d, "drvMax", 24.0f);
            d.setCurveText (5, "CV1|2|0,1,0|0.5,1,0", false);
            const auto in = sine (24000, 200.0f, 200.0f, 0.5f);
            const auto od = renderHost (d, in, 512, ph);
            check (allFinite (od, 1.5f) && maxDiff (od, in) > 0.1f, "drive 24 dB: output changed by " + juce::String (maxDiff (od, in), 3) + ", peak " + juce::String (peak (od), 3));
        }

        {   // Envelope follower: flat curve 0 with Env 100% -> volume follows the input level.
            Mod p; setParam (p, "shVolOn", 1.0f); setParam (p, "shVolDepth", 1.0f); setParam (p, "shVolEnv", 1.0f); setParam (p, "smooth", 0.0f);
            setParam (p, "envAttack", 1.0f); setParam (p, "envRelease", 20.0f);
            p.setCurveText (0, "CV1|2|0,0,0|0.5,0,0", false);
            auto in = constant ((int) kSr, 0.0f);
            for (size_t i = 0; i < 12000; ++i) in.l[i] = in.r[i] = 0.9f;
            for (size_t i = 24000; i < in.l.size(); ++i) in.l[i] = in.r[i] = 0.05f;
            FakePlayHead ph;
            const auto out = renderHost (p, in, 512, ph);
            const float loudGain = out.l[11000] / 0.9f, quietGain = out.l[40000] / 0.05f;
            check (loudGain > 0.85f && quietGain < 0.1f, "envelope drives volume: gain " + juce::String (loudGain, 2) + " when loud, " + juce::String (quietGain, 3) + " when quiet");
        }

        {   // A curve edited mid-playback takes effect at the next block; no click-free claim, just correctness.
            Mod p; volumeProbe (p, "CV1|2|0,1,0|0.5,1,0");
            FakePlayHead ph;
            const auto out = renderHost (p, constant ((int) kSr, 1.0f), 512, ph, 0.0, {}, [&] (int b) { if (b == 20) p.setCurveText (0, "CV1|2|0,0.25,0|0.5,0.25,0", false); });
            check (std::abs (out.l[20 * 512 - 1] - 1.0f) < 1e-4f && std::abs (out.l[20 * 512] - 0.25f) < 1e-4f,
                   "curve hand-off: " + juce::String (out.l[20 * 512 - 1], 3) + " -> " + juce::String (out.l[20 * 512], 3) + " at the block edge");
        }

        {   // Smoothing turns a hard square into ramps.
            auto maxJump = [] (float ms)
            {
                Mod p; volumeProbe (p, "CV1|4|0,0,0|0.4999,0,0|0.5,1,0|0.9999,1,0"); setParam (p, "smooth", ms);
                FakePlayHead ph;
                return maxStep (renderHost (p, constant ((int) kSr, 1.0f), 512, ph).l, 1);
            };
            const auto hard = maxJump (0.0f), soft = maxJump (5.0f);
            check (hard > 0.3f && soft < 0.01f, "smoothing: square step (edge is 2.4 samples wide) " + juce::String (hard, 3) + " at 0 ms, " + juce::String (soft, 4) + " at 5 ms");
        }

        {   // Curves are saved with the session, undoable, and old sessions get defaults.
            Mod a; a.setCurveText (2, "CV1|3|0,0.1,1|0.3,0.9,2|0.6,0.4,0");
            juce::MemoryBlock mb; a.getStateInformation (mb);
            Mod b; b.setStateInformation (mb.getData(), (int) mb.getSize());
            check (b.curveText (2) == a.curveText (2), "session recall keeps the drawn curve: " + b.curveText (2));

            Mod u; const auto before = u.curveText (0);
            u.setCurveText (0, "CV1|2|0,0.3,0|0.5,0.7,0");
            u.undoManager.undo();
            check (u.curveText (0) == before, "undo restores the previous curve");

            auto xml = a.apvts.copyState().createXml();
            if (auto* c = xml->getChildByName ("CURVES")) xml->removeChildElement (c, true);
            juce::MemoryBlock old; juce::AudioProcessor::copyXmlToBinary (*xml, old);
            Mod o; o.setCurveText (2, "CV1|2|0,1,0|0.5,1,0", false);
            o.setStateInformation (old.getData(), (int) old.getSize());
            check (o.curveText (2) == fx::Curve::deserialize (overlay::modulator::shaper::defaultCurveText (2)).serialize(),
                   "session without curves loads the default curves");
        }

        {   // Presets carry curves; Init resets shapers and curves.
            Mod p;
            int gate = -1, init = 0;
            for (int i = 0; i < p.getNumPrograms(); ++i) if (p.getProgramName (i) == "Tape Gate 1/8") gate = i;
            p.setCurrentProgram (gate);
            const bool gateOk = p.boolParam ("shVolOn") && p.curveText (0) == fx::Curve::deserialize ("CV1|4|0,1,0|0.45,1,0|0.5,0,0|0.95,0,0").serialize();
            p.setCurrentProgram (init);
            const bool initOk = ! p.boolParam ("shVolOn") && p.curveText (0) == fx::Curve::deserialize (overlay::modulator::shaper::defaultCurveText (0)).serialize();
            check (gate >= 0 && gateOk && initOk, "preset 'Tape Gate 1/8' sets its curve; 'Init' resets shapers and curves");
        }

        {   // Editor display data: input level per phase over the last cycle, and peak meters.
            // Input loud (0.8) in the first half of each 1/4 cycle, quiet (0.1) in the second.
            Mod p; volumeProbe (p, "CV1|2|0,1,0|0.5,1,0");
            FakePlayHead ph;
            Stereo in { std::vector<float> ((size_t) kSr), std::vector<float> ((size_t) kSr) };
            for (int i = 0; i < (int) kSr; ++i) { const float v = (i % 24000) < 12000 ? 0.8f : 0.1f; in.l[(size_t) i] = in.r[(size_t) i] = v; }
            renderHost (p, in, 512, ph);
            float first = 0.0f, second = 0.0f;
            for (int k = 0; k < Mod::levelBins; ++k) (k < Mod::levelBins / 2 ? first : second) += p.shaperLevel (0, k) / (float) (Mod::levelBins / 2);
            check (std::abs (first - 0.8f) < 0.02f && std::abs (second - 0.1f) < 0.02f,
                   "level by phase: first half " + juce::String (first, 3) + ", second half " + juce::String (second, 3) + " (input 0.8 / 0.1)");
            check (p.shaperLevel (1, 10) == 0.0f, "level display is zero for a shaper that is off");
            check (p.inputPeak() > 0.1f && p.inputPeak() <= 0.8f + 1e-6f && p.outputPeak (0) > 0.0f && p.outputPeak (1) > 0.0f,
                   "meters: input peak " + juce::String (p.inputPeak(), 3) + ", output L/R " + juce::String (p.outputPeak (0), 3) + "/" + juce::String (p.outputPeak (1), 3));
        }

        {   // Classic effects untouched: with every shaper off, the shaper globals change nothing.
            auto classic = [] (bool touchGlobals)
            {
                Mod p; allModulationOn (p);
                if (touchGlobals) { setParam (p, "shaperMix", 0.3f); setParam (p, "smooth", 20.0f); setParam (p, "trigMode", 1.0f); }
                return render (p, sine ((int) kSr, 220.0f, 330.0f, 0.5f), 512);
            };
            check (maxDiff (classic (false), classic (true)) == 0.0f, "shapers off: classic chain output unchanged by shaper settings");
        }

        {   // CPU (informational)
            Mod p;
            for (auto pre : { "shVol", "shFlt", "shPan", "shWid", "shCrs", "shDrv" }) setParam (p, (juce::String (pre) + "On").toRawUTF8(), 1.0f);
            setParam (p, "chorusOn", 1.0f);
            FakePlayHead ph;
            const auto in = sine (10 * (int) kSr, 220.0f, 330.0f, 0.5f);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            renderHost (p, in, 512, ph);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            std::printf ("    CPU: 6 shapers + chorus, 10 s stereo in %.0f ms (%.1f%% of real time, one core)\n", ms, ms / 100.0);
        }
    }

    void lofiPhase1()
    {
        std::printf ("\n== Lo-Fi phase 1 (RC-20 control set) ==\n");
        blockSizeIndependence<Ret> ("Lo-Fi (noise/flux/jitter/dropouts)", retroRandom, 1.0e-5f);

        {   // Informational: CPU cost with every module on (not a pass/fail check).
            Ret p;
            retroRandom (p);
            const auto in = sine (10 * (int) kSr, 220.0f, 330.0f, 0.5f);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            render (p, in, 512);
            const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
            std::printf ("    CPU: 10 s of stereo audio, all modules + flux, in %.0f ms (%.1f%% of real time, one core, Release)\n", ms, ms / 100.0);
        }

        {   // Space pre-delay must delay the reverb onset (was a GAP: parameter ignored).
            auto onset = [] (float predelayMs)
            {
                Ret p;
                setParam (p, "spaceOn", 1.0f); setParam (p, "spaceMix", 1.0f); setParam (p, "magnitude", 1.0f);
                setParam (p, "spacePredelay", predelayMs);
                const auto out = render (p, impulse ((int) kSr), 512);
                return firstAbove (out.l, 1.0e-3f);
            };
            const int a = onset (0.0f), b = onset (200.0f);
            std::printf ("    onset at 0 ms: sample %d, at 200 ms: sample %d\n", a, b);
            const auto ms = (b - a) * 1000.0 / kSr;
            check (ms > 190.0 && ms < 210.0, "Space pre-delay 0 -> 200 ms moves reverb onset by " + juce::String (ms, 1) + " ms (want ~200)");
        }

        for (int type : { 0, 1, 3, 6 })
        {   // Vinyl / hiss / crackle / tape noise must be stereo (was a GAP: mono).
            Ret p;
            setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", (float) type); setParam (p, "noiseLevel", 0.5f);
            const auto out = render (p, silence (48000), 512);
            double lr = 0.0, ll = 0.0, rr = 0.0;
            for (size_t i = 0; i < out.l.size(); ++i) { lr += out.l[i] * out.r[i]; ll += out.l[i] * out.l[i]; rr += out.r[i] * out.r[i]; }
            const auto corr = lr / std::sqrt (ll * rr + 1.0e-30);
            std::printf ("    noise type %d: level %.1f dBFS RMS, L/R correlation %.2f\n", type, rmsDb (out.l), corr);
            check (ll > 0.0 && corr < 0.9, "noise type " + juce::String (type) + " is stereo (L/R correlation " + juce::String (corr, 2) + " < 0.9)");
        }

        {   // Magnetic wear must be smooth: the old sample-and-hold gain stepped (clicks).
            Ret p;
            setParam (p, "magneticOn", 1.0f); setParam (p, "magneticWear", 1.0f); setParam (p, "magneticFlutter", 0.0f);
            setParam (p, "magneticMix", 1.0f); setParam (p, "magneticDropouts", 0.0f);
            const auto out = render (p, constant (4 * (int) kSr, 0.5f), 512);
            const auto mn = *std::min_element (out.l.begin() + 4800, out.l.end());
            const auto st = maxStep (out.l, 4800);
            check (st < 5.0e-4f, "wear gain is smooth: max step " + juce::String (st, 6) + " on 0.5 DC (want < 0.0005)");
            check (mn < 0.45f, "wear actually moves the level: min " + juce::String (mn, 3) + " (want < 0.45)");
        }

        {   // Dropouts: real volume losses, without clicks.
            Ret p;
            setParam (p, "magneticOn", 1.0f); setParam (p, "magneticWear", 0.0f); setParam (p, "magneticFlutter", 0.0f);
            setParam (p, "magneticMix", 1.0f); setParam (p, "magneticDropouts", 1.0f);
            setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f);
            setParam (p, "digitalOn", 0.0f); setParam (p, "eqOn", 0.0f);
            const auto out = render (p, constant (6 * (int) kSr, 0.5f), 512);
            const auto mn = *std::min_element (out.l.begin(), out.l.end());
            const auto st = maxStep (out.l, 1);
            check (mn < 0.3f, "dropouts drop the level: min " + juce::String (mn, 3) + " of 0.5 (want < 0.3)");
            check (st < 0.02f, "dropout edges are ramped: max step " + juce::String (st, 4) + " (want < 0.02)");
        }

        {   // Magnetic stereo switch.
            auto lrDiff = [] (float stereo)
            {
                Ret p;
                setParam (p, "magneticOn", 1.0f); setParam (p, "magneticWear", 1.0f); setParam (p, "magneticMix", 1.0f);
                setParam (p, "magneticDropouts", 0.8f); setParam (p, "magneticStereo", stereo);
                setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f);
                setParam (p, "digitalOn", 0.0f); setParam (p, "eqOn", 0.0f);
                const auto out = render (p, constant (2 * (int) kSr, 0.5f), 512);
                return maxDiff ({ out.l, out.l }, { out.r, out.r });
            };
            const auto off = lrDiff (0.0f), on = lrDiff (1.0f);
            check (off == 0.0f && on > 0.01f, "magnetic stereo off: L==R (diff " + juce::String (off, 6) + "), on: independent (diff " + juce::String (on, 3) + ")");
        }

        {   // Digital focus + CUT: only the focus band is crushed; CUT removes the rest.
            auto level = [] (float cut)
            {
                Ret p;
                setParam (p, "digitalOn", 1.0f); setParam (p, "digitalMix", 1.0f); setParam (p, "magnitude", 1.0f);
                setParam (p, "digitalRate", 0.0f); setParam (p, "digitalBits", 0.0f); setParam (p, "digitalSmooth", 0.0f);
                setParam (p, "digitalLo", 1000.0f); setParam (p, "digitalHi", 4000.0f); setParam (p, "digitalCut", cut);
                return rmsDb (render (p, sine ((int) kSr, 100.0f, 100.0f, 0.5f), 512).l, 4800);
            };
            const auto keep = level (0.0f), cut = level (1.0f);
            check (keep > -12.0f && cut < keep - 20.0f, "digital CUT removes a 100 Hz tone outside a 1-4 kHz focus: " + juce::String (keep, 1) + " dB -> " + juce::String (cut, 1) + " dB");
        }

        {   // Digital rate reduction is fractional. Hold length = 1 + rate * sr/1200; at rate 0.0375
            // and 48 kHz that is 2.5 samples -> 19.2 kHz effective rate, so a 15 kHz tone must alias
            // to 19.2 - 15 = 4.2 kHz. An integer hold counter (the old code) gives 2 samples ->
            // 24 kHz -> alias at 9 kHz instead.
            auto goertzelDb = [] (const std::vector<float>& v, size_t from, double hz)
            {
                const double w = 2.0 * juce::MathConstants<double>::pi * hz / kSr, c = 2.0 * std::cos (w);
                double s1 = 0.0, s2 = 0.0;
                for (size_t i = from; i < v.size(); ++i) { const double s0 = v[i] + c * s1 - s2; s2 = s1; s1 = s0; }
                const double pw = s1 * s1 + s2 * s2 - c * s1 * s2;
                return juce::Decibels::gainToDecibels (std::sqrt (pw) / (double) (v.size() - from), -200.0);
            };
            Ret p;
            setParam (p, "digitalOn", 1.0f); setParam (p, "digitalMix", 1.0f); setParam (p, "digitalBalance", 0.0f);
            setParam (p, "digitalRate", 0.0375f); setParam (p, "digitalSmooth", 0.0f);
            const auto out = render (p, sine ((int) kSr, 15000.0f, 15000.0f, 0.5f), 512);
            const auto at42 = goertzelDb (out.l, 4800, 4200.0), at90 = goertzelDb (out.l, 4800, 9000.0);
            check (at42 > at90 + 20.0, "fractional rate: 15 kHz aliases to 4.2 kHz (" + juce::String (at42, 1) + " dB) not 9 kHz (" + juce::String (at90, 1) + " dB)");
        }

        {   // Wobble start: the delay line has no history yet. It used to output the
            // zeroed line for the first ~4 ms and then jump to the signal. At full
            // mix the module must be continuous from sample 0: pass the input while
            // the line fills, then blend the wet path in.
            Ret p;
            setParam (p, "wobbleOn", 1.0f); setParam (p, "wobbleMix", 1.0f);
            setParam (p, "wobbleDepth", 0.0f); setParam (p, "wobbleBalance", 0.0f);
            setParam (p, "wobbleStereo", 0.0f);
            setParam (p, "distortOn", 0.0f); setParam (p, "digitalOn", 0.0f);
            setParam (p, "eqOn", 0.0f);
            const auto out = render (p, constant ((int) kSr / 2, 0.5f), 512);
            const auto st = maxStep (out.l, 0);
            check (std::abs (out.l.front() - 0.5f) < 1.0e-3f && st < 5.0e-4f,
                   "wobble starts without a transient: first sample " + juce::String (out.l.front(), 4)
                       + ", max step " + juce::String (st, 6) + " (want < 0.0005)");
        }

        {   // Vinyl groove-wow bed: the noise goes through the same kind of pre-delay,
            // so it used to be 4-6 ms of digital silence and then a burst of noise.
            // The bed must be audible from the first samples.
            Ret p;
            setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", 0.0f); setParam (p, "noiseLevel", 1.0f);
            setParam (p, "noiseFollow", 0.0f); setParam (p, "noiseDuck", 0.0f);
            setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f); setParam (p, "digitalOn", 0.0f);
            setParam (p, "eqOn", 0.0f);
            const auto out = render (p, constant ((int) kSr / 4, 0.0f), 512);
            auto rms = [] (const std::vector<float>& v, size_t from, size_t to)
            {
                double acc = 0.0;
                for (size_t i = from; i < to; ++i) acc += (double) v[i] * v[i];
                return (float) juce::Decibels::gainToDecibels (std::sqrt (acc / (double) std::max<size_t> (1, to - from)), -200.0);
            };
            const auto early = rms (out.l, 1, 145), steady = rms (out.l, 9600, out.l.size());
            check (early > steady - 6.0f, "vinyl noise starts with the transport: first 3 ms " + juce::String (early, 1)
                       + " dB vs steady " + juce::String (steady, 1) + " dB");
        }

        {   // Input gain drives the chain; +12 dB = x3.98 with every module off.
            Ret p;
            setParam (p, "inputGain", 12.0f);
            setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f);
            setParam (p, "digitalOn", 0.0f); setParam (p, "eqOn", 0.0f);
            const auto out = render (p, constant ((int) kSr / 2, 0.1f), 512);
            check (std::abs (out.l.back() - 0.1f * 3.981f) < 1.0e-3f, "input gain +12 dB: 0.1 -> " + juce::String (out.l.back(), 4));
        }

        {   // Master cut filters: Hard is steeper than Soft.
            auto level = [] (float slope)
            {
                Ret p;
                setParam (p, "lowCut", 800.0f); setParam (p, "cutSlope", slope);
                setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f); setParam (p, "digitalOn", 0.0f);
                return rmsDb (render (p, sine ((int) kSr, 200.0f, 200.0f, 0.5f), 512).l, 4800);
            };
            const auto soft = level (0.0f), hard = level (1.0f);
            check (soft < -12.0f && hard < soft - 10.0f, "low cut 800 Hz on 200 Hz: soft " + juce::String (soft, 1) + " dB, hard " + juce::String (hard, 1) + " dB");
        }

        {   // Noise post goes after the master EQ: a high cut must not touch post noise.
            auto level = [] (float post)
            {
                Ret p;
                setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", 1.0f); setParam (p, "noiseLevel", 0.5f);
                setParam (p, "noisePost", post); setParam (p, "highCut", 1000.0f); setParam (p, "cutSlope", 1.0f);
                const auto out = render (p, silence ((int) kSr), 512);
                // energy above ~5 kHz via first difference (a crude high-pass)
                std::vector<float> d (out.l.size());
                for (size_t i = 1; i < d.size(); ++i) d[i] = out.l[i] - out.l[i - 1];
                return rmsDb (d, 4800);
            };
            const auto pre = level (0.0f), post = level (1.0f);
            check (post > pre + 15.0f, "post noise bypasses the master EQ: HF " + juce::String (pre, 1) + " dB pre vs " + juce::String (post, 1) + " dB post");
        }

        {   // Sample noise is resampled from the file rate to the host rate, and the file path is
            // saved in the session and reloaded.
            const auto f = writeSineWav (24000.0, 100.0f, 1);
            Ret p;
            p.setPlayConfigDetails (2, 2, kSr, 512);
            p.prepareToPlay (kSr, 512);
            const auto err = p.loadNoiseSample (f);
            check (err.isEmpty(), "load 24 kHz WAV noise sample: '" + err + "'");
            setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", 4.0f); setParam (p, "noiseLevel", 1.0f);
            const auto out = render (p, silence ((int) kSr), 512);
            const int ups = zeroUpCrossings (out.l, 0);
            check (ups >= 97 && ups <= 103, "100 Hz sample at 24 kHz plays at 100 Hz on a 48 kHz host: " + juce::String (ups) + " cycles/s");

            juce::MemoryBlock state;
            p.getStateInformation (state);
            Ret q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            check (q.hasNoiseSample() && q.noiseSampleName() == f.getFileName(),
                   "session recall reloads the noise sample: '" + q.noiseSampleName() + "'");
            f.deleteFile();
            Ret m;
            m.setStateInformation (state.getData(), (int) state.getSize());
            check (! m.hasNoiseSample() && m.noiseSampleName().startsWith ("Missing"),
                   "missing sample file is reported, not silent: '" + m.noiseSampleName() + "'");
        }

        {   // Presets reset parameters they don't list (so new params can't leak between presets).
            Ret p;
            setParam (p, "magneticDropouts", 1.0f); setParam (p, "inputGain", 9.0f);
            p.setCurrentProgram (0);
            check (p.paramValue ("magneticDropouts") == 0.0f && p.paramValue ("inputGain") == 0.0f,
                   "preset Init resets unlisted params (dropouts " + juce::String (p.paramValue ("magneticDropouts"), 2)
                       + ", input " + juce::String (p.paramValue ("inputGain"), 2) + " dB)");
        }

        {   // Distort curves: every mode is bounded and DC-free.
            for (int mode = 0; mode < 6; ++mode)
            {
                Ret p;
                setParam (p, "distortOn", 1.0f); setParam (p, "distortMode", (float) mode); setParam (p, "distortDrive", 24.0f);
                setParam (p, "distortMix", 1.0f); setParam (p, "distortLo", 20.0f); setParam (p, "distortHi", 20000.0f);
                const auto out = render (p, sine (2 * (int) kSr, 150.0f, 150.0f, 0.8f), 512);
                double mean = 0.0;
                for (size_t i = kSr; i < out.l.size(); ++i) mean += out.l[i];
                mean /= (double) (out.l.size() - (size_t) kSr);
                check (allFinite (out, 4.0f) && std::abs (mean) < 0.01, "distort mode " + juce::String (mode) + ": bounded, DC " + juce::String (mean, 4));
            }
        }
    }
}

namespace
{
    // Dev utility, not a check: OVERLAY_RENDER_DIR=<dir> writes the listening
    // set (real plugin output) for Earshot / a human to measure.
    void writeWav24 (const juce::File& f, const Stereo& s, double sr)
    {
        f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), sr, 2, 24, {}, 0));
        if (w == nullptr) { std::printf ("  [FAIL] cannot write %s\n", f.getFullPathName().toRawUTF8()); return; }
        const float* ch[2] = { s.l.data(), s.r.data() };
        w->writeFromFloatArrays (ch, 2, (int) s.l.size());
    }

    int renderEarshotSet (const juce::File& dir)
    {
        dir.createDirectory();
        const int n = 3 * (int) kSr;

        auto bypass = [] (Ret& p)
        {
            setParam (p, "wobbleOn", 0.0f); setParam (p, "distortOn", 0.0f);
            setParam (p, "digitalOn", 0.0f); setParam (p, "eqOn", 0.0f);
        };

        {   // 1: wobble, full wet - the startup handoff must be inaudible.
            Ret p; bypass (p);
            setParam (p, "wobbleOn", 1.0f); setParam (p, "wobbleMix", 1.0f);
            setParam (p, "wobbleDepth", 0.5f); setParam (p, "wobbleRate", 0.8f);
            setParam (p, "wobbleStereo", 0.0f); setParam (p, "wobbleBalance", 0.0f);
            writeWav24 (dir.getChildFile ("01_wobble_wet.wav"), render (p, sine (n, 220.0f, 220.0f, 0.35f), 512), kSr);
        }

        {   // 2: same source, wobble dry - the onset must be identical.
            Ret p; bypass (p);
            setParam (p, "wobbleMix", 0.0f);
            writeWav24 (dir.getChildFile ("02_wobble_dry.wav"), render (p, sine (n, 220.0f, 220.0f, 0.35f), 512), kSr);
        }

        {   // 3: vinyl bed on silence - the noise must exist from the first samples.
            Ret p; bypass (p);
            setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", 0.0f); setParam (p, "noiseLevel", 0.5f);
            setParam (p, "noiseFollow", 0.0f); setParam (p, "noiseDuck", 0.0f);
            writeWav24 (dir.getChildFile ("03_vinyl_bed.wav"), render (p, silence (n), 512), kSr);
        }

        {   // 4: factory defaults on a drum-like program (both handoffs together).
            Ret p;
            auto in = silence (n);
            juce::Random r (7);
            for (int i = 0; i < n; ++i)
            {
                const double t = std::fmod ((double) i / kSr, 0.25);
                const auto hit = (float) (0.5 * std::exp (-t * 18.0)
                                          * (0.8 * std::sin (2.0 * juce::MathConstants<double>::pi * 60.0 * t)
                                             + 0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * 180.0 * t)));
                in.l[(size_t) i] = hit + 0.03f * (r.nextFloat() * 2.0f - 1.0f);
                in.r[(size_t) i] = hit * 0.9f + 0.03f * (r.nextFloat() * 2.0f - 1.0f);
            }
            writeWav24 (dir.getChildFile ("04_default_chain.wav"), render (p, in, 512), kSr);
        }

        std::printf ("  rendered 4 files to %s\n", dir.getFullPathName().toRawUTF8());
        return 0;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto renderDir = juce::SystemStats::getEnvironmentVariable ("OVERLAY_RENDER_DIR", {});
    if (renderDir.isNotEmpty())
        return renderEarshotSet (juce::File (renderDir));

    // ---------------------------------------------------------------------------------------
    std::printf ("\n== Modulator ==\n");
    blockSizeIndependence<Mod> ("Modulator", allModulationOn, 1.0e-5f);

    {
        std::printf ("Modulator: tremolo LFO period is host-block independent\n");
        // DC in -> output IS the tremolo gain. 2 Hz sine, depth 1: gain sweeps 0..1, period 0.5 s.
        for (int block : { 64, 512, 4096 })
        {
            Mod p;
            setParam (p, "tremOn", 1.0f); setParam (p, "tremRate", 2.0f);
            setParam (p, "tremDepth", 1.0f); setParam (p, "tremShape", 0.0f);
            const auto out = render (p, constant (2 * (int) kSr, 1.0f), block);
            const auto mn = *std::min_element (out.l.begin(), out.l.end());
            const auto mx = *std::max_element (out.l.begin(), out.l.end());
            const int ups = countUpCrossings (out.l, 0, 0.5f);
            check (mx - mn > 0.9f, "block " + juce::String (block) + ": tremolo gain swing = " + juce::String (mx - mn, 3) + " (want > 0.9)");
            check (ups >= 3 && ups <= 5, "block " + juce::String (block) + ": upward 0.5-crossings in 2 s = " + juce::String (ups) + " (want 4 +/- 1 for 2 Hz)");
        }
    }

    modulatorShapers();

    // ---------------------------------------------------------------------------------------
    std::printf ("\n== Lo-Fi (Retro Color) ==\n");
    blockSizeIndependence<Ret> ("Lo-Fi", retroDeterministic, 1.0e-5f);

    {
        std::printf ("Lo-Fi: hum must be a continuous tone (no per-block phase reset)\n");
        Ret p;
        setParam (p, "noiseOn", 1.0f); setParam (p, "noiseType", 2.0f); setParam (p, "noiseLevel", 1.0f);
        setParam (p, "noiseTone", 1.0f); setParam (p, "digitalOn", 0.0f);
        const auto out = render (p, silence ((int) kSr), 512);
        // Hum = 60 Hz + harmonics up to 300 Hz. For a smooth signal the second difference is
        // bounded by (2*pi*300/sr)^2 * amplitude-ish; a phase reset makes it jump by ~amplitude.
        float maxD2 = 0.0f, amp = 0.0f;
        for (size_t i = 2000; i + 1 < out.l.size(); ++i)
        {
            maxD2 = std::max (maxD2, std::abs (out.l[i + 1] - 2.0f * out.l[i] + out.l[i - 1]));
            amp = std::max (amp, std::abs (out.l[i]));
        }
        const float w = 2.0f * juce::MathConstants<float>::pi * 300.0f / (float) kSr;
        check (amp > 0.01f && maxD2 < 3.0f * w * w * amp,
               "hum max 2nd difference " + juce::String (maxD2, 7) + " vs smooth bound " + juce::String (3.0f * w * w * amp, 7));
    }

    lofiPhase1();

    // ---------------------------------------------------------------------------------------
    std::printf ("\n== Delay ==\n");
    blockSizeIndependence<Dly> ("Delay", delayDeterministic, 1.0e-4f);
    delayPhase2();
    delayRhythm();

    // ---------------------------------------------------------------------------------------
    std::printf ("\n== Safety: finite + bounded at extreme settings ==\n");
    {
        auto extremes = [] (auto& p, uint32_t seed)
        {
            uint32_t s = seed;
            auto next = [&s] { s = s * 1664525u + 1013904223u; return (s >> 8) / (float) (1u << 24); };
            for (auto* prm : p.getParameters())
            {
                auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm);
                if (r == nullptr) continue;
                const float v = next() < 0.5f ? 0.0f : 1.0f;   // min or max
                r->setValueNotifyingHost (v);
            }
        };

        auto noise = silence (2 * (int) kSr);
        juce::Random rng (42);
        for (size_t i = 0; i < noise.l.size(); ++i) { noise.l[i] = rng.nextFloat() * 2.0f - 1.0f; noise.r[i] = rng.nextFloat() * 2.0f - 1.0f; }
        noise.l[100] = noise.r[100] = 4.0f;   // hot transient

        for (uint32_t seed : { 1u, 2u, 3u, 4u, 5u, 6u })
        {
            { Mod p; extremes (p, seed); check (allFinite (render (p, noise, 512), 200.0f), "Modulator seed " + juce::String ((int) seed)); }
            { Dly p; extremes (p, seed); check (allFinite (render (p, noise, 512), 200.0f), "Delay seed " + juce::String ((int) seed)); }
            { Ret p; extremes (p, seed); check (allFinite (render (p, noise, 512), 200.0f), "Lo-Fi seed " + juce::String ((int) seed)); }
        }
    }

    // ---------------------------------------------------------------------------------------
    std::printf ("\n== Known gaps (report only; see plan doc) ==\n");
    std::printf ("\n%d checks, %d failed, %d gaps open, %d gaps closed\n", checks, failures, gapsOpen, gapsClosed);
    return failures == 0 ? 0 : 1;
}
