/*
    ChordHostPluginTests — the release integration gate between ChordStudio and
    the plugin suite.

    Two levels, both on the host's REAL hosting stack (PluginHost / AudioEngine),
    not a mock:

      1. Direct hosting: instantiate each built VST3, run it through
         processBlock, and round-trip its state.
      2. Graph integration: load each effect as a MASTER insert in the real
         AudioEngine graph and render the arrangement to a WAV, proving audio
         actually flows through the plugin and the insert is in the path.

    The plugin bundles are located from CHORDSTUDIO_PLUGIN_DIR (an explicit
    folder), else plugins/audit/vst3 under the working directory. When that
    folder is absent the run SKIPS (exit 0) and says so: a missing fixture must
    never masquerade as a pass. A plugin that is present but broken FAILS.
*/

#include <JuceHeader.h>

#include "audio/AudioEngine.h"
#include "audio/PluginHost.h"
#include "music/Sequence.h"

#include <cmath>
#include <iostream>

namespace
{
    int gChecks = 0;
    int gFails = 0;

    void check (bool condition, const juce::String& what)
    {
        ++gChecks;
        if (! condition)
        {
            ++gFails;
            std::cout << "FAIL: " << what << std::endl;
        }
    }

    void note (const juce::String& s) { std::cout << s << std::endl; }

    const char* kExpectedBundles[] = {
        "Mixology.vst3",
        "Aero Amp.vst3",
        "Supa Level.vst3",
        "Chord Studio Rompler.vst3",
    };

    juce::File pluginDir()
    {
        const auto env = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_PLUGIN_DIR", {});

        if (env.isNotEmpty())
            return juce::File (env);

        return juce::File::getCurrentWorkingDirectory()
                   .getChildFile ("plugins").getChildFile ("audit").getChildFile ("vst3");
    }

    std::unique_ptr<juce::AudioPluginInstance> instantiate (const juce::File& file,
                                                            double sampleRate, int blockSize,
                                                            juce::PluginDescription& descOut,
                                                            juce::String& error)
    {
        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);

        juce::OwnedArray<juce::PluginDescription> types;

        for (auto* f : formats.getFormats())
            if (f->getName().equalsIgnoreCase ("VST3"))
                f->findAllTypesForFile (types, file.getFullPathName());

        if (types.isEmpty())
        {
            error = "no VST3 types in bundle";
            return nullptr;
        }

        descOut = *types[0];
        auto inst = formats.createPluginInstance (*types[0], sampleRate, blockSize, error);

        if (inst != nullptr)
        {
            inst->enableAllBuses();
            inst->prepareToPlay (sampleRate, blockSize);
        }

        return inst;
    }

    cs::Sequence makeSequence()
    {
        cs::Sequence seq;
        seq.name = "integration";
        seq.tempo = 120;
        seq.beatsPerBar = 4;
        seq.totalBars = 4;
        seq.trackNames.push_back ("Synth");

        for (int bar = 1; bar <= 4; ++bar)
        {
            cs::NoteEvent e;
            e.track = 0; e.bar = bar; e.beat = 1.0; e.midi = 57 + bar; e.velocity = 100;
            e.durationBeats = 2.0;
            seq.events.push_back (e);
        }
        return seq;
    }

    float peakOfWav (const juce::File& file)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

        if (reader == nullptr)
            return -1.0f;

        const int toRead = (int) juce::jmin<juce::int64> (reader->lengthInSamples, 1 << 20);
        juce::AudioBuffer<float> buf (juce::jmax (1, (int) reader->numChannels), toRead);
        reader->read (&buf, 0, toRead, 0, true, true);
        return buf.getMagnitude (0, toRead);
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    const double sr = 48000.0;
    const int blockSize = 512;
    const auto dir = pluginDir();

    note ("ChordStudio host <-> plugin integration tests");
    note ("plugin dir: " + dir.getFullPathName());

    if (! dir.isDirectory())
    {
        // A release gate must fail closed: CHORDSTUDIO_REQUIRE_PLUGINS=1 turns a
        // missing fixture into a failure instead of a silent skip.
        if (juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_REQUIRE_PLUGINS", {}) == "1")
        {
            note ("FAIL: CHORDSTUDIO_REQUIRE_PLUGINS=1 but no plugin folder at "
                  + dir.getFullPathName());
            return 1;
        }

        note ("SKIP: plugin folder not found. Set CHORDSTUDIO_PLUGIN_DIR to a folder "
              "of built VST3 bundles (or CHORDSTUDIO_REQUIRE_PLUGINS=1 to fail instead).");
        return 0;
    }

    // --- 1. Direct hosting: instantiate, process, state round-trip -----------
    int present = 0;

    for (const auto* bundle : kExpectedBundles)
    {
        const auto file = dir.getChildFile (bundle);

        if (! file.exists())
        {
            note ("SKIP " + juce::String (bundle) + " (not present)");
            continue;
        }

        ++present;
        const juce::String name (bundle);

        juce::PluginDescription desc;
        juce::String error;
        auto inst = instantiate (file, sr, blockSize, desc, error);

        check (inst != nullptr, name + ": instantiates (" + error + ")");

        if (inst == nullptr)
            continue;

        note ("  " + name + ": " + inst->getName()
              + " in=" + juce::String (inst->getTotalNumInputChannels())
              + " out=" + juce::String (inst->getTotalNumOutputChannels())
              + " latency=" + juce::String (inst->getLatencySamples()));

        const int chans = juce::jmax (2, inst->getTotalNumInputChannels(),
                                      inst->getTotalNumOutputChannels());
        juce::AudioBuffer<float> buf (chans, blockSize);
        buf.clear();

        for (int ch = 0; ch < chans; ++ch)
            for (int i = 0; i < blockSize; ++i)
                buf.setSample (ch, i, (i % 97) * 0.0001f);

        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        inst->processBlock (buf, midi);

        bool finite = true;

        for (int ch = 0; ch < chans; ++ch)
            for (int i = 0; i < blockSize; ++i)
                finite = finite && std::isfinite (buf.getSample (ch, i));

        check (finite, name + ": processBlock output is finite");

        juce::MemoryBlock state;
        inst->getStateInformation (state);
        check (state.getSize() > 0, name + ": exposes state");

        if (state.getSize() > 0)
        {
            inst->setStateInformation (state.getData(), (int) state.getSize());
            check (true, name + ": state round-trip applied without crashing");
        }

        inst->releaseResources();
    }

    check (present > 0, "at least one expected plugin bundle is present");

    // --- 2. Graph integration: effects as master inserts, rendered -----------
    cs::AudioEngine engine;
    engine.prepareOffline (sr, blockSize);
    engine.initialisePluginHost (nullptr);

    const auto seq = makeSequence();
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);

    cs::AudioEngine::RenderOptions opts;
    opts.tailSeconds = 0.25;

    const auto baseWav = tmp.getChildFile ("chordstudio-it-base.wav");
    check (engine.renderSequenceToWav (seq, baseWav, opts), "baseline render succeeds");

    const float basePeak = peakOfWav (baseWav);
    note ("baseline peak: " + juce::String (basePeak, 5));
    const bool baseAudible = basePeak > 1e-4f;

    if (! baseAudible)
        note ("  (baseline is quiet; the non-silent assertion is skipped, not faked)");

    for (const auto* bundle : { "Mixology.vst3", "Aero Amp.vst3", "Supa Level.vst3" })
    {
        const auto file = dir.getChildFile (bundle);

        if (! file.exists())
        {
            note ("SKIP graph " + juce::String (bundle));
            continue;
        }

        const juce::String name (bundle);
        juce::PluginDescription desc;
        juce::String error;
        auto inst = instantiate (file, sr, blockSize, desc, error);

        if (inst == nullptr)
        {
            check (false, name + ": instantiate for the graph (" + error + ")");
            continue;
        }

        std::shared_ptr<juce::AudioPluginInstance> shared (inst.release());
        check (engine.addMasterInsertForTest (shared, desc), name + ": added as a master insert");
        check (engine.numMasterInserts() == 1, name + ": master insert is in the path");

        const auto outWav = tmp.getChildFile ("chordstudio-it-"
                                              + juce::String (bundle).replaceCharacter (' ', '_') + ".wav");
        check (engine.renderSequenceToWav (seq, outWav, opts), name + ": renders through the insert");

        const float peak = peakOfWav (outWav);
        note ("  " + name + " render peak: " + juce::String (peak, 5));
        check (std::isfinite (peak), name + ": render peak is finite");

        if (baseAudible)
            check (peak > 1e-4f, name + ": audio flows through the insert (non-silent)");

        check (engine.removeMasterInsert (0), name + ": master insert removed");
    }

    note ("----------------------------------------");
    note (juce::String (gChecks) + " checks, " + juce::String (gFails) + " failures");
    return gFails == 0 ? 0 : 1;
}
