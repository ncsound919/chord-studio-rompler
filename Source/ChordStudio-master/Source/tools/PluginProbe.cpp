/*
    PluginProbe — headless verification harness for the plugin-hosting stack.

    It exercises the real VST3 hosting code paths against installed plugins
    (FabFilter Pro-Q 4 effect, Kontakt 8 instrument): catalogue scan, sync
    instantiation, bus/latency/parameter reporting, processBlock and plugin
    state round-trip. Prints PROBE: lines and flushes, so results survive a
    crash in a later stage (e.g. a third-party scanner crash).

    This is a developer tool, not part of the shipped app.
*/

#include <JuceHeader.h>
#include "audio/PluginHost.h"
#include "audio/AudioEngine.h"
#include "audio/OverlaySession.h"
#include <cmath>
#include <iostream>

namespace
{
    void line (const juce::String& s)
    {
        std::cout << "PROBE: " << s << std::endl;
    }

    void check (const juce::String& name, const juce::File& file)
    {
        line ("--- " + name + " : " + file.getFullPathName());

        if (! file.exists())
        {
            line ("  MISSING");
            return;
        }

        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);

        juce::AudioPluginFormat* vst3 = nullptr;

        for (auto* f : formats.getFormats())
            if (f->getName().equalsIgnoreCase ("VST3"))
                vst3 = f;

        if (vst3 == nullptr)
        {
            line ("  no VST3 format");
            return;
        }

        juce::OwnedArray<juce::PluginDescription> types;
        vst3->findAllTypesForFile (types, file.getFullPathName());
        line ("  types found: " + juce::String (types.size()));

        if (types.isEmpty())
            return;

        for (auto* d : types)
            line ("  type: " + d->name + " | " + d->manufacturerName
                  + " | instrument=" + juce::String (d->isInstrument ? 1 : 0));

        juce::String error;
        auto inst = formats.createPluginInstance (*types[0], 48000.0, 512, error);

        if (inst == nullptr)
        {
            line ("  INSTANTIATE FAILED: " + error);
            return;
        }

        inst->enableAllBuses();
        inst->prepareToPlay (48000.0, 512);
        line ("  instantiated: " + inst->getName()
              + " | hasEditor=" + juce::String (inst->hasEditor() ? 1 : 0)
              + " | inputs=" + juce::String (inst->getTotalNumInputChannels())
              + " | outputs=" + juce::String (inst->getTotalNumOutputChannels())
              + " | outBuses=" + juce::String (inst->getBusCount (false))
              + " | latency=" + juce::String (inst->getLatencySamples())
              + " | params=" + juce::String (inst->getParameters().size()));

        for (int b = 0; b < inst->getBusCount (false); ++b)
            if (auto* bus = inst->getBus (false, b))
                line ("    outBus " + juce::String (b) + ": " + bus->getName()
                      + " ch=" + juce::String (bus->getNumberOfChannels()));

        const int chans = juce::jmax (2, inst->getTotalNumInputChannels(),
                                      inst->getTotalNumOutputChannels());
        juce::AudioBuffer<float> buffer (chans, 512);
        buffer.clear();

        for (int ch = 0; ch < chans; ++ch)
            for (int i = 0; i < 512; ++i)
                buffer.setSample (ch, i, (i % 97) * 0.0001f);

        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        inst->processBlock (buffer, midi);

        float peak = 0.0f;
        bool finite = true;

        for (int ch = 0; ch < chans; ++ch)
            for (int i = 0; i < 512; ++i)
            {
                const float v = buffer.getSample (ch, i);
                finite = finite && std::isfinite (v);
                peak = juce::jmax (peak, std::abs (v));
            }

        line ("  processBlock: finite=" + juce::String (finite ? 1 : 0)
              + " peak=" + juce::String (peak, 6));

        juce::MemoryBlock state;
        inst->getStateInformation (state);
        line ("  state bytes: " + juce::String (state.getSize()));

        if (state.getSize() > 0)
        {
            inst->setStateInformation (state.getData(), (int) state.getSize());
            line ("  state round-trip applied");
        }

        inst->releaseResources();
    }
}

static bool bounceTest()
{
    line ("--- offline bounce test (AudioEngine graph) ---");

    cs::AudioEngine engine;
    engine.prepareOffline (44100.0, 512);
    engine.initialisePluginHost (nullptr);

    // Route channel 1 -> submix 1 -> master, so the submix + routing + master
    // path is exercised, not just a bare channel.
    engine.setChannelRouting (0, -1, 0, 0);

    cs::Sequence seq;
    seq.name = "probe";
    seq.tempo = 120;
    seq.beatsPerBar = 4;
    seq.totalBars = 2;
    seq.trackNames.push_back ("Synth");

    for (int bar = 1; bar <= 2; ++bar)
    {
        cs::NoteEvent e;
        e.track = 0; e.bar = bar; e.beat = 1.0; e.midi = 60; e.velocity = 100; e.durationBeats = 1.0;
        seq.events.push_back (e);
    }

    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);

    auto analyse = [] (const juce::File& f, const juce::String& label)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));

        if (reader == nullptr)
        {
            line ("  " + label + ": no reader");
            return;
        }

        const double sr = reader->sampleRate;
        const int chans = (int) reader->numChannels;
        const int64_t len = reader->lengthInSamples;
        const double srPerBeat = sr * 60.0 / 120.0;
        const int64_t expected = (int64_t) std::ceil (8.0 * srPerBeat)
                                   + (int64_t) std::llround (0.25 * sr);

        const int toRead = (int) juce::jmin<int64_t> (len, 1 << 20);
        juce::AudioBuffer<float> buf (juce::jmax (1, juce::jmin (2, chans)), toRead);
        reader->read (&buf, 0, toRead, 0, true, true);
        const float peak = buf.getMagnitude (0, toRead);

        line ("  " + label + ": sr=" + juce::String (sr) + " ch=" + juce::String (chans)
              + " len=" + juce::String (len) + " expected=" + juce::String (expected)
              + " peak=" + juce::String (peak, 5));
    };

    cs::AudioEngine::RenderOptions opts;
    opts.tailSeconds = 0.25;

    const auto mixFile = dir.getChildFile ("chordstudio-probe-mix.wav");
    const bool rendered = engine.renderSequenceToWav (seq, mixFile, opts);
    line ("  mix render ok=" + juce::String (rendered ? 1 : 0));

    if (rendered)
        analyse (mixFile, "mix");

    auto stemOpts = opts;
    stemOpts.onlyTrack = 0;
    const auto stemFile = dir.getChildFile ("chordstudio-probe-stem0.wav");

    if (engine.renderSequenceToWav (seq, stemFile, stemOpts))
        analyse (stemFile, "stem ch0");

    auto silentOpts = opts;
    silentOpts.onlyTrack = 1;
    const auto silentFile = dir.getChildFile ("chordstudio-probe-stem1.wav");

    if (engine.renderSequenceToWav (seq, silentFile, silentOpts))
        analyse (silentFile, "stem ch1 (expect silence)");

    if (juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_PROBE_BOUNCE_PLUGIN", {}) == "1"
        && engine.plugins() != nullptr)
    {
        engine.plugins()->addTypesFromFile (
            juce::File ("C:/Program Files/Common Files/VST3/FabFilter/FabFilter Pro-Q 4.vst3"));
        const auto types = engine.plugins()->getTypesSnapshot();

        if (! types.isEmpty())
        {
            const auto id = types[0].createIdentifierString();
            bool done = false;
            engine.addInsertAsync (0, id, [&done] (juce::String) { done = true; });

            for (int i = 0; i < 50 && ! done; ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (100);

            const auto pluginFile = dir.getChildFile ("chordstudio-probe-plugin.wav");

            if (engine.renderSequenceToWav (seq, pluginFile, opts))
                analyse (pluginFile, "insert: " + types[0].name);
        }
    }

    line ("bounce test done");
    return rendered;
}

namespace
{
    // First VST3 type in a bundle, instantiated headless. Null with `error`
    // set when the bundle is missing or unusable.
    std::unique_ptr<juce::AudioPluginInstance> firstInstanceOf (const juce::File& file, juce::String& error)
    {
        if (! file.exists())
        {
            error = "bundle missing: " + file.getFullPathName();
            return nullptr;
        }

        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);

        juce::OwnedArray<juce::PluginDescription> types;

        for (auto* f : formats.getFormats())
            if (f->getName().equalsIgnoreCase ("VST3"))
                f->findAllTypesForFile (types, file.getFullPathName());

        if (types.isEmpty())
        {
            error = "no VST3 types in " + file.getFullPathName();
            return nullptr;
        }

        auto inst = formats.createPluginInstance (*types[0], 48000.0, 512, error);

        if (inst != nullptr)
        {
            inst->enableAllBuses();
            inst->prepareToPlay (48000.0, 512);
        }

        return inst;
    }

    bool writeTestIr (const juce::File& file)
    {
        // 0.25 s of decaying noise: unmistakable convolved tail, tiny file.
        constexpr int frames = 12000;
        juce::AudioBuffer<float> ir (2, frames);
        juce::Random rng (0x5eed);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < frames; ++i)
                ir.setSample (ch, i, (rng.nextFloat() * 2.0f - 1.0f) * std::exp (-6.0f * (float) i / (float) frames));

        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                       .withSampleRate (48000.0)
                                                       .withNumChannels (2)
                                                       .withBitsPerSample (16));

        if (writer == nullptr)
            return false;

        const bool ok = writer->writeFromAudioSampleBuffer (ir, 0, frames);
        writer.reset();
        return ok;
    }

    // The automix apply path against REAL Overlay FX binaries: the generic
    // setStateInformation route (applyAndVerifyInstanceState) on a Channel
    // Strip, then a host-materialised IR on a Reverb, proved by actual wet
    // output rather than by return codes. Returns 0 pass, 1 fail, 2 skipped
    // (binaries absent).
    int overlayAutomixCheck (const juce::File& dir)
    {
        line ("--- Overlay FX automix path (real binaries) ---");

        static const char* files[] = {
            "Overlay Channel Strip.vst3", "Overlay Delay.vst3", "Overlay Master.vst3",
            "Overlay Modulator.vst3", "Overlay Lo-Fi.vst3", "Overlay Reverb.vst3",
        };

        for (const auto* name : files)
        {
            const auto f = dir.getChildFile (name);

            if (! f.exists())
            {
                line ("  SKIP: " + f.getFullPathName() + " absent");
                return 2;
            }
        }

        for (const auto* name : files)
            check (name, dir.getChildFile (name));

        juce::String error;

        // 1. A realistic automix Channel Strip blob through the generic path.
        if (auto strip = firstInstanceOf (dir.getChildFile ("Overlay Channel Strip.vst3"), error))
        {
            cs::automix::OverlayInstance inst;
            inst.plugin = "OverlayChannelStrip";
            inst.purpose = "probe";
            inst.params = { { "input", -3.5 }, { "hpfOn", 1.0 }, { "hpfFreq", 90.0 },
                            { "compType", 2.0 }, { "output", 1.25 } };
            inst.state = { { "chainOrder", "EQ,Dynamics,Saturation" } };

            const auto why = cs::automix::applyAndVerifyInstanceState (*strip, inst);

            if (why.isNotEmpty())
            {
                line ("  STRIP FAIL: " + why);
                return 1;
            }

            line ("  strip automix state applied and verified");
        }
        else
        {
            line ("  STRIP FAIL: " + error);
            return 1;
        }

        // 2. A host-written IR on a Reverb: materialise, apply, convolve.
        const auto irFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("chordstudio-probe-ir.wav");

        if (! writeTestIr (irFile))
        {
            line ("  REVERB FAIL: could not write " + irFile.getFullPathName());
            return 1;
        }

        if (auto reverb = firstInstanceOf (dir.getChildFile ("Overlay Reverb.vst3"), error))
        {
            cs::automix::OverlayInstance inst;
            inst.plugin = "OverlayReverb";
            inst.purpose = "probe";
            inst.params = { { "mix", 1.0 } };
            inst.state = { { "irPath", irFile.getFullPathName() } };

            if (const auto why = cs::automix::applyAndVerifyInstanceState (*reverb, inst); why.isNotEmpty())
            {
                line ("  REVERB FAIL: " + why);
                return 1;
            }

            // Wet-only impulse in: anything past sample 0 out is the IR tail,
            // which only exists if the plugin really loaded the host's file.
            juce::AudioBuffer<float> io (2, 2048);
            io.clear();
            io.setSample (0, 0, 1.0f);
            io.setSample (1, 0, 1.0f);
            juce::MidiBuffer midi;
            reverb->processBlock (io, midi);

            double tail = 0.0;

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 1; i < io.getNumSamples(); ++i)
                {
                    const double v = io.getSample (ch, i);
                    tail += v * v;
                }

            if (! (tail > 1e-8))
            {
                line ("  REVERB FAIL: no convolved tail (tail energy " + juce::String (tail) + ")");
                return 1;
            }

            line ("  reverb automix state applied; convolved tail energy " + juce::String (tail, 6));
        }
        else
        {
            line ("  REVERB FAIL: " + error);
            return 1;
        }

        line ("  overlay automix path ok");
        return 0;
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    line ("Chord Studio plugin probe");

    const juce::File vst3Dir ("C:/Program Files/Common Files/VST3");
    check ("FabFilter Pro-Q 4", vst3Dir.getChildFile ("FabFilter").getChildFile ("FabFilter Pro-Q 4.vst3"));
    check ("FabFilter Pro-C 3", vst3Dir.getChildFile ("FabFilter").getChildFile ("FabFilter Pro-C 3.vst3"));
    check ("Kontakt 8", vst3Dir.getChildFile ("Kontakt 8.vst3"));

    if (juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_PROBE_SCAN", {}) == "1")
    {
        line ("--- full VST3 catalogue scan ---");
        juce::AudioPluginFormatManager scanFormats;
        juce::addDefaultFormatsToManager (scanFormats);
        cs::PluginHost host (scanFormats, nullptr);

        host.scanVst3Blocking ([] (const juce::String&, float, bool finished)
                               {
                                   if (finished)
                                       line ("  scan finished");
                               });
        line ("  catalogue count: " + juce::String (host.getNumTypes()));
    }

    bounceTest();

    // Real Overlay FX binaries, when installed (CHORDSTUDIO_PROBE_OVERLAY names
    // the folder; default %USERPROFILE%\VST3): hosting plus the automix state
    // path, proved by wet output. Missing binaries skip, loudly.
    const juce::String overlayDirText =
        juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_PROBE_OVERLAY", {});
    const juce::File overlayDir = overlayDirText.isNotEmpty()
        ? juce::File (overlayDirText)
        : juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("VST3");
    const int overlay = overlayAutomixCheck (overlayDir);
    line (juce::String ("overlay automix: ") + (overlay == 0 ? "PASS" : overlay == 1 ? "FAIL" : "SKIP"));

    line ("done");
    return overlay == 1 ? 1 : 0;
}
