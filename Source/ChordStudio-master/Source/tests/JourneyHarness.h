// Headless ChordStudio "app" for user-journey tests: the same controllers the
// WebView bridge routes call (composition, drums, progression library,
// hardware input, project I/O), wired to a real AudioEngine exactly as
// MainComponent wires them, minus the WebView, LLM and plugin UI. Journeys
// drive it with the payloads the UI sends and judge the audio it renders.
#pragma once

#include <JuceHeader.h>

#include "app/CompositionController.h"
#include "app/DrumMachineController.h"
#include "app/HardwareInputController.h"
#include "app/ProgressionLibraryController.h"
#include "app/ProjectIoController.h"
#include "app/MainComponentInternal.h"
#include "audio/AudioEngine.h"
#include "music/SongFile.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <vector>

namespace journey
{
    constexpr double kRate = 48000.0;
    constexpr int kBlock = 512;

    // ---------------------------------------------------------------- app ---
    struct App
    {
        juce::Component owner;
        std::unique_ptr<cs::AudioEngine> audio;
        juce::ApplicationProperties props;
        std::vector<std::pair<bool, juce::String>> notifications;
        int statePushes = 0;

        std::unique_ptr<CompositionController> comp;
        std::unique_ptr<ProgressionLibraryController> progressionLib;
        std::unique_ptr<DrumMachineController> drums;
        std::unique_ptr<HardwareInputController> hw;
        std::unique_ptr<ProjectIoController> projectIo;

        App()
        {
            audio = std::make_unique<cs::AudioEngine>();
            audio->prepareOffline (kRate, kBlock);

            juce::PropertiesFile::Options opts;
            opts.applicationName = "ChordStudioJourneys";
            opts.filenameSuffix = "settings";
            opts.osxLibrarySubFolder = "Application Support";
            props.setStorageParameters (opts);

            auto notify = [this] (bool ok, const juce::String& m) { notifications.emplace_back (ok, m); };
            auto push = [this] { ++statePushes; };

            comp = std::make_unique<CompositionController> (audio.get(), CompositionController::Callbacks { push });
            progressionLib = std::make_unique<ProgressionLibraryController> (
                &owner, audio.get(), ProgressionLibraryController::Callbacks { notify, push, [] {} });
            drums = std::make_unique<DrumMachineController> (
                &owner, audio.get(), &progressionLib->samples(),
                DrumMachineController::Callbacks {
                    notify, push, [] (const juce::var&) {}, [] (int) {},
                    [this] (int pad, float velocity) { if (hw) hw->notePadTriggered (pad, velocity); },
                    [this] { return comp->settings().tempo; } });
            hw = std::make_unique<HardwareInputController> (
                &owner, audio.get(), comp.get(), progressionLib.get(), drums.get(),
                HardwareInputController::Callbacks {
                    notify, push, push, [] (int) {}, [] {},
                    [] (const juce::String&, const juce::var&) {}, [] {} });
            projectIo = std::make_unique<ProjectIoController> (
                &owner, audio.get(), comp.get(), progressionLib.get(), drums.get(), &props,
                ProjectIoController::Callbacks {
                    notify, push, push, [] (const juce::String&, const juce::var&) {},
                    [this] { return hw->selectedTrack(); } });

            comp->syncArrangementToMixer();
            hw->selectTrack (0);
        }

        ~App()
        {
            projectIo->shutdown();
        }

        // The "generate" bridge route: settings patch, then regenerate.
        void generate (const juce::var& patch)
        {
            comp->applySettingsPatch (patch);
            comp->regenerate();
        }

        juce::String lastNotification() const
        {
            return notifications.empty() ? juce::String() : notifications.back().second;
        }

        bool anyFailureNotified() const
        {
            for (const auto& n : notifications)
                if (! n.first)
                    return true;

            return false;
        }

        // Live transport: drives the engine's device callback for `samples`
        // and returns what it played (stereo).
        juce::AudioBuffer<float> playLive (int samples)
        {
            juce::AudioBuffer<float> out (2, samples);
            out.clear();
            juce::AudioBuffer<float> block (2, kBlock);
            juce::AudioIODeviceCallbackContext ctx;

            for (int pos = 0; pos < samples; pos += kBlock)
            {
                const int n = juce::jmin (kBlock, samples - pos);
                block.clear();
                float* outs[2] = { block.getWritePointer (0), block.getWritePointer (1) };
                audio->audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, n, ctx);

                for (int ch = 0; ch < 2; ++ch)
                    out.copyFrom (ch, pos, block, ch, 0, n);
            }

            return out;
        }
    };

    inline void pump (int ms = 20)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
    }

    // --------------------------------------------------------- var helpers ---
    struct Obj
    {
        juce::DynamicObject::Ptr o { new juce::DynamicObject() };
        Obj& set (const char* key, const juce::var& v) { o->setProperty (key, v); return *this; }
        operator juce::var() const { return juce::var (o.get()); }
    };

    inline juce::var arr (std::initializer_list<juce::var> values)
    {
        juce::Array<juce::var> a;
        for (const auto& v : values) a.add (v);
        return a;
    }

    inline juce::String json (const juce::var& v) { return juce::JSON::toString (v, true); }

    // -------------------------------------------------------- audio helpers ---
    inline juce::AudioBuffer<float> readWav (const juce::File& file, double* rate = nullptr)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr)
            return {};

        if (rate != nullptr)
            *rate = reader->sampleRate;

        juce::AudioBuffer<float> b ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&b, 0, (int) reader->lengthInSamples, 0, true, true);
        return b;
    }

    inline juce::String wavBase64 (const juce::AudioBuffer<float>& b, double rate = kRate)
    {
        juce::MemoryBlock block;
        {
            auto stream = std::make_unique<juce::MemoryOutputStream> (block, false);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (stream.release());
            auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions {}
                                                       .withSampleRate (rate)
                                                       .withNumChannels (b.getNumChannels())
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        return juce::Base64::toBase64 (block.getData(), block.getSize());
    }

    inline std::vector<int> onsets (const juce::AudioBuffer<float>& b, int ch, float threshold, int refractory)
    {
        std::vector<int> out;
        const float* x = b.getReadPointer (ch);
        int last = -refractory - 1;

        for (int i = 0; i < b.getNumSamples(); ++i)
            if (std::abs (x[i]) > threshold && i - last > refractory)
            {
                out.push_back (i);
                last = i;
            }
            else if (std::abs (x[i]) > threshold)
                last = i;

        return out;
    }

    inline double rms (const juce::AudioBuffer<float>& b, int ch, int start = 0, int len = -1)
    {
        if (b.getNumSamples() == 0) return 0.0;
        start = juce::jlimit (0, b.getNumSamples(), start);
        if (len < 0 || start + len > b.getNumSamples()) len = b.getNumSamples() - start;
        if (len <= 0) return 0.0;
        double s = 0.0;
        const float* x = b.getReadPointer (ch);
        for (int i = start; i < start + len; ++i) s += (double) x[i] * x[i];
        return std::sqrt (s / len);
    }

    inline double db (double v) { return 20.0 * std::log10 (juce::jmax (1.0e-12, v)); }

    inline float peakAbs (const juce::AudioBuffer<float>& b)
    {
        float p = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            p = juce::jmax (p, b.getMagnitude (ch, 0, b.getNumSamples()));
        return p;
    }

    inline bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float* x = b.getReadPointer (ch);
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (x[i])) return false;
        }
        return true;
    }

    // Autocorrelation pitch over [start, start+len), 40..2000 Hz.
    inline double pitchHz (const juce::AudioBuffer<float>& b, int ch, int start, int len, double rate = kRate)
    {
        const float* x = b.getReadPointer (ch) + start;
        const int minLag = (int) (rate / 2000.0), maxLag = (int) (rate / 40.0);
        double best = -1.0; int bestLag = 0;
        std::vector<double> r ((size_t) maxLag + 2, 0.0);

        for (int lag = minLag; lag <= maxLag && lag < len / 2; ++lag)
        {
            double s = 0.0, e0 = 0.0, e1 = 0.0;
            for (int i = 0; i + lag < len; ++i) { s += x[i] * x[i + lag]; e0 += x[i] * x[i]; e1 += x[i + lag] * x[i + lag]; }
            r[(size_t) lag] = s / std::sqrt (e0 * e1 + 1e-20);
        }
        // first peak above 0.8 of the max, to avoid octave errors
        for (int lag = minLag; lag <= maxLag && lag < len / 2; ++lag) best = juce::jmax (best, r[(size_t) lag]);
        for (int lag = minLag + 1; lag < maxLag && lag < len / 2 - 1; ++lag)
            if (r[(size_t) lag] >= 0.85 * best && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1])
            { bestLag = lag; break; }

        if (bestLag == 0) return 0.0;
        // parabolic refinement
        const double a = r[(size_t) bestLag - 1], c = r[(size_t) bestLag], d = r[(size_t) bestLag + 1];
        const double shift = 0.5 * (a - d) / (a - 2 * c + d + 1e-20);
        return rate / (bestLag + shift);
    }

    // High-band energy share (first difference emphasises highs).
    inline double hfRatioDb (const juce::AudioBuffer<float>& b, int ch, int start, int len)
    {
        const float* x = b.getReadPointer (ch) + start;
        double full = 0.0, hf = 0.0;
        for (int i = 1; i < len; ++i) { full += x[i] * x[i]; const double d = x[i] - x[i - 1]; hf += d * d; }
        return db (std::sqrt (hf / (full + 1e-20)));
    }

    // ------------------------------------------------------ sample makers ---
    // A kick whose first sample is `peak` (default full scale). Tests that
    // measure a LINEAR fader relationship must pass a peak below the master
    // safety limiter's -0.4 dBFS knee (0.98), or they are measuring the
    // limiter instead of the fader: a 1.0-peak kick through the limiter reads
    // a 0.5 fader as -5.57 dB rather than -6.02 dB.
    inline juce::AudioBuffer<float> makeKick (float peak = 1.0f)
    {
        juce::AudioBuffer<float> b (1, (int) (0.25 * kRate));
        double ph = 0.0;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / kRate;
            const double f = 50.0 + 100.0 * std::exp (-t * 30.0);
            b.setSample (0, i, peak * (float) (std::cos (ph) * std::exp (-t * 12.0)));
            ph += juce::MathConstants<double>::twoPi * f / kRate;
        }
        return b;
    }

    inline juce::AudioBuffer<float> makeNoiseHit (double seconds, double decay, unsigned seed, bool highpass)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        juce::AudioBuffer<float> b (1, (int) (seconds * kRate));
        float prev = 0.0f;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float n = u (rng);
            float v = highpass ? 0.5f * (n - prev) : n;
            prev = n;
            b.setSample (0, i, v * (float) std::exp (-(i / kRate) * decay));
        }
        b.setSample (0, 0, 1.0f);   // a defined attack so onsets are exact
        return b;
    }

    inline juce::AudioBuffer<float> makeSine (double hz, double seconds, float level = 0.8f)
    {
        juce::AudioBuffer<float> b (1, (int) (seconds * kRate));
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / kRate));
        return b;
    }

    // A drum-only song of `bars` bars at `bpm`, for pattern bounces.
    inline cs::Sequence emptySong (double bpm, int bars)
    {
        cs::Sequence s;
        s.tempo = bpm;
        s.beatsPerBar = 4;
        s.totalBars = bars;
        return s;
    }

    inline juce::AudioBuffer<float> bounce (App& app, const cs::Sequence& seq, int onlyTrack = -1, double tail = 1.0,
                                            double lengthBeats = 0.0)
    {
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("journey_bounce_" + juce::String (juce::Random::getSystemRandom().nextInt()) + ".wav");
        cs::AudioEngine::RenderOptions o;
        o.onlyTrack = onlyTrack;
        o.tailSeconds = tail;
        o.lengthBeats = lengthBeats;
        const bool ok = app.audio->renderSequenceToWav (seq, file, o);
        auto b = ok ? readWav (file) : juce::AudioBuffer<float>();
        file.deleteFile();
        return b;
    }
}
