// Project/export acceptance tests (JUCE): the export matches the song --
// every note and drum hit on its sample, latency-compensated, drums from bar 1
// at the song tempo, a drum stem -- and the project file round-trips the song.
// These failed before the 2026-09-23 fixes: exports had drums only if the
// pattern loop happened to be running (unsynced), drums led plugin-delayed
// tracks by the graph latency, and .cstudio did not store the song at all.
#include <JuceHeader.h>

#include "audio/AudioEngine.h"
#include "audio/Sample.h"
#include "chords/ChordEngine.h"
#include "drums/DrumProgram.h"
#include "music/SongFile.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using CheckFn = void (*) (bool, const char*);

namespace
{
    // Instrument: a one-sample impulse at each note-on, on its sample offset.
    class ImpulseInstrument final : public juce::AudioPluginInstance
    {
    public:
        const juce::String getName() const override { return "Impulse"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            buffer.clear();

            for (const auto metadata : midi)
                if (metadata.getMessage().isNoteOn() && metadata.samplePosition < buffer.getNumSamples())
                    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                        buffer.setSample (ch, metadata.samplePosition, 1.0f);
        }

        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            d.name = getName();
            d.pluginFormatName = "VST3";
            d.fileOrIdentifier = "test://impulse";
            d.isInstrument = true;
        }
    };

    // Insert: delays the signal by `latency` samples and reports it.
    class LatencyInsert final : public juce::AudioPluginInstance
    {
    public:
        explicit LatencyInsert (int latencySamples) : latency (latencySamples)
        {
            setLatencySamples (latency);
            line.assign ((size_t) (2 * latency + 8192), 0.0f);
        }

        const juce::String getName() const override { return "Latency"; }
        void prepareToPlay (double, int) override { setLatencySamples (latency); }
        void releaseResources() override {}

        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const float in = buffer.getSample (0, i);
                line[(size_t) write] = in;
                const int read = (write - latency + (int) line.size()) % (int) line.size();
                const float out = line[(size_t) read];
                write = (write + 1) % (int) line.size();

                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.setSample (ch, i, out);
            }
        }

        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            d.name = getName();
            d.pluginFormatName = "VST3";
            d.fileOrIdentifier = "test://latency";
        }

    private:
        int latency;
        std::vector<float> line;
        int write = 0;
    };

    juce::PluginDescription descriptionOf (const juce::AudioPluginInstance& p)
    {
        juce::PluginDescription d;
        p.fillInPluginDescription (d);
        return d;
    }

    std::vector<float> readWav (const juce::File& file, double& sampleRate)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr)
            return {};

        sampleRate = reader->sampleRate;
        juce::AudioBuffer<float> buffer ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&buffer, 0, (int) reader->lengthInSamples, 0, true, true);
        return std::vector<float> (buffer.getReadPointer (0), buffer.getReadPointer (0) + buffer.getNumSamples());
    }

    std::vector<int> onsets (const std::vector<float>& x)
    {
        std::vector<int> out;

        for (int i = 0; i < (int) x.size(); ++i)
            if (std::abs (x[(size_t) i]) > 1.0e-3f && (i == 0 || std::abs (x[(size_t) (i - 1)]) <= 1.0e-3f))
                out.push_back (i);

        return out;
    }

    // Sample-exact: the hit must be on the sample, not one either side.
    bool near (int a, double b) { return (double) a == b; }
}

void runProjectAcceptanceTests (CheckFn check)
{
    const double sr = 48000.0;

    // J3. The export: notes, drums and a latency-reporting insert all land on
    //     their samples; drums play from bar 1 at the song tempo even though
    //     the live pattern loop is stopped; the length is exact.
    {
        auto engine = std::make_unique<cs::AudioEngine>();
        engine->prepareOffline (sr, 256);

        auto inst0 = std::make_shared<ImpulseInstrument>();
        auto inst1 = std::make_shared<ImpulseInstrument>();
        auto delay = std::make_shared<LatencyInsert> (1000);
        engine->tracks[0].setInstrument (inst0, descriptionOf (*inst0), sr, 256);
        engine->tracks[1].setInstrument (inst1, descriptionOf (*inst1), sr, 256);
        engine->tracks[1].addInsert (delay, descriptionOf (*delay), sr, 256);

        auto program = cs::makeDefaultDrumProgram();
        program.pads[0].layer.active = true;
        program.pads[0].ampEnv.attackMs = 0.0;
        program.pads[0].layer.attackMs = 0.0;
        program.pads[0].pan = 0.0f;                 // hard left: full level on channel 0
        engine->drums().setProgram (program);

        auto click = std::make_shared<cs::Sample>();
        click->sampleRate = sr;
        click->buffer.setSize (1, 1);
        click->buffer.setSample (0, 0, 1.0f);
        engine->drums().setSample (0, click);
        engine->drums().setStep (0, 4, true, 1.0f);   // beat 2 at 120 BPM = 0.5 s
        engine->drums().setSequencerTempo (97.0);      // live tempo differs from the song

        cs::Sequence seq;
        seq.tempo = 120.0;
        seq.beatsPerBar = 4;
        seq.totalBars = 1;

        cs::NoteEvent a;
        a.track = 0; a.bar = 1; a.beat = 1.0; a.midi = 60; a.velocity = 100; a.durationBeats = 0.25;
        cs::NoteEvent b;
        b.track = 1; b.bar = 1; b.beat = 3.0; b.midi = 60; b.velocity = 100; b.durationBeats = 0.25;
        seq.events = { a, b };

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("chordstudio_export_acceptance.wav");
        file.deleteFile();

        const bool ok = engine->renderSequenceToWav (seq, file);
        double fileRate = 0.0;
        const auto x = readWav (file, fileRate);
        const auto hits = onsets (x);

        check (ok && fileRate == sr, "J3: bounce completes");
        check (hits.size() == 3 && near (hits[0], 0.0) && near (hits[1], 0.5 * sr) && near (hits[2], 1.0 * sr),
               "J3: note, drum hit and latency-compensated note land at 0 / 0.5 s / 1.0 s, and the pattern stops at the song end");
        check ((int) x.size() == (int) (2.0 * sr + 1.0 * sr), "J3: length is one bar at the song tempo plus the tail");
        check (! engine->drums().isSequencerPlaying(), "J3: the live drum transport is restored (stopped)");

        cs::AudioEngine::RenderOptions drumStem;
        drumStem.onlyTrack = cs::AudioEngine::kDrumStem;
        const bool stemOk = engine->renderSequenceToWav (seq, file, drumStem);
        const auto stemHits = onsets (readWav (file, fileRate));
        check (stemOk && stemHits.size() == 1 && near (stemHits[0], 0.5 * sr), "J3: the drum stem holds the drums only");

        cs::AudioEngine::RenderOptions trackStem;
        trackStem.onlyTrack = 0;
        engine->renderSequenceToWav (seq, file, trackStem);
        const auto trackHits = onsets (readWav (file, fileRate));
        check (trackHits.size() == 1 && near (trackHits[0], 0.0), "J3: a track stem has no drums");

        // A failed render must leave the previous export in place.
        const auto before = file.getSize();
        cs::Sequence empty;
        empty.totalBars = 0;
        cs::AudioEngine::RenderOptions nothing;
        nothing.tailSeconds = 0.0;
        check (! engine->renderSequenceToWav (empty, file, nothing) && file.getSize() == before,
               "J3: a render that fails leaves the existing file untouched");

        file.deleteFile();
    }

    // J4. The song round-trips through the project's <song> element note for
    //     note, fractional tempo included.
    {
        cs::ChordEngine chordEngine;
        cs::EngineSettings settings;
        settings.styleId = "behind-beat-neosoul";
        settings.seed = 42;
        settings.tempo = 87.35;
        settings.keyPc = 9;
        settings.scale = "minor";

        cs::SongState song;
        song.settings = settings;
        song.composition = chordEngine.generate (settings);
        song.arrangement.roles[0].mode = 3;
        song.groove.swing = 0.25f;

        const auto xml = cs::songToXml (song);
        const auto text = xml->toString();
        const auto parsed = juce::parseXML (text);

        cs::SongState loaded;
        juce::String error;
        const bool ok = parsed != nullptr && cs::songFromXml (*parsed, loaded, error);

        bool same = ok && loaded.composition.flat.size() == song.composition.flat.size()
                    && loaded.composition.sections.size() == song.composition.sections.size();

        for (size_t i = 0; same && i < song.composition.flat.size(); ++i)
        {
            const auto& x = song.composition.flat[i];
            const auto& y = loaded.composition.flat[i];
            same = x.chord.symbol() == y.chord.symbol() && x.roman == y.roman && x.voicing.notes == y.voicing.notes
                   && x.bass.midi == y.bass.midi && x.bass.pickup == y.bass.pickup && x.bar == y.bar && x.beat == y.beat;
        }

        check (same, "J4: every chord, voicing and bass note round-trips");
        check (ok && std::abs (loaded.settings.tempo - 87.35) < 1.0e-9 && loaded.settings.scale == "minor"
                   && loaded.settings.keyPc == 9 && loaded.arrangement.roles[0].mode == 3
                   && std::abs (loaded.groove.swing - 0.25f) < 1.0e-6f,
               "J4: settings (fractional tempo), arrangement and groove round-trip");

        juce::XmlElement hostile ("song");
        hostile.createNewChildElement ("sections")->createNewChildElement ("section")
            ->createNewChildElement ("chord")->setAttribute ("voicing", "");
        cs::SongState untouched = loaded;
        check (! cs::songFromXml (hostile, untouched, error)
                   && untouched.composition.flat.size() == loaded.composition.flat.size(),
               "J4: a song with no usable chords is rejected and changes nothing");
    }
}
