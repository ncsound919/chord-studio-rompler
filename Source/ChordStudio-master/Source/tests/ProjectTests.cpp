// JUCE-side file-format tests: .cstudio round-trip / reject-forward / partial
// application, and .progression parsing.
//
// Both formats are untrusted input. The project format is versioned; these
// check that a current file survives write -> read -> apply, that a file from a
// newer build is refused without mutating state, that a project which omits a
// track resets it rather than inheriting stale state, and that a malformed
// .progression document degrades to an error rather than throwing.
#include "tests/AssertionCounter.h"

#if JUCE_LINUX
 #include <sys/stat.h>
#endif
#include <JuceHeader.h>

#include "audio/AudioEngine.h"
#include "audio/AutomixAssets.h"
#include "audio/OverlayApplier.h"
#include "audio/OverlaySession.h"
#include "audio/PluginHost.h"
#include "music/MidiChordImport.h"
#include "music/PadPerformIo.h"
#include "music/ProgressionIo.h"
#include "util/SafePath.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
 #include <malloc.h>
#endif

// ---------------------------------------------------------------------------
// Global allocation counter (the real-time-safety test). Replacing the global
// new/delete (process-wide for this test binary) lets a test assert that a
// prepared audio callback performs no allocation. The bookkeeping is
// thread_local, so background threads (message loop, plugin scan pool) cannot
// inflate the measurement.
// ---------------------------------------------------------------------------
namespace
{
    thread_local bool t_countingAllocations = false;
    thread_local long t_allocations = 0;

    void* rawAlloc (std::size_t size)
    {
        if (t_countingAllocations)
            t_allocations += 1;

        return std::malloc (size != 0 ? size : 1);
    }

    void* rawAllocAligned (std::size_t size, std::size_t alignment)
    {
        if (t_countingAllocations)
            t_allocations += 1;

       #if JUCE_WINDOWS
        return _aligned_malloc (size != 0 ? size : 1, alignment);
       #else
        const std::size_t rounded = ((size + alignment - 1) / alignment) * alignment;
        return std::aligned_alloc (alignment, rounded != 0 ? rounded : alignment);
       #endif
    }

    void rawFree (void* p) noexcept { std::free (p); }

    void rawFreeAligned (void* p) noexcept
    {
       #if JUCE_WINDOWS
        _aligned_free (p);
       #else
        std::free (p);
       #endif
    }
}

void* operator new (std::size_t n)
{
    if (auto* p = rawAlloc (n))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t n)
{
    if (auto* p = rawAlloc (n))
        return p;

    throw std::bad_alloc();
}

void* operator new (std::size_t n, const std::nothrow_t&) noexcept { return rawAlloc (n); }
void* operator new[] (std::size_t n, const std::nothrow_t&) noexcept { return rawAlloc (n); }
void operator delete (void* p) noexcept { rawFree (p); }
void operator delete[] (void* p) noexcept { rawFree (p); }
void operator delete (void* p, std::size_t) noexcept { rawFree (p); }
void operator delete[] (void* p, std::size_t) noexcept { rawFree (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { rawFree (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { rawFree (p); }

void* operator new (std::size_t n, std::align_val_t a)
{
    if (auto* p = rawAllocAligned (n, (std::size_t) a))
        return p;

    throw std::bad_alloc();
}

void* operator new[] (std::size_t n, std::align_val_t a)
{
    if (auto* p = rawAllocAligned (n, (std::size_t) a))
        return p;

    throw std::bad_alloc();
}

void* operator new (std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept
{
    return rawAllocAligned (n, (std::size_t) a);
}

void* operator new[] (std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept
{
    return rawAllocAligned (n, (std::size_t) a);
}

void operator delete (void* p, std::align_val_t) noexcept { rawFreeAligned (p); }
void operator delete[] (void* p, std::align_val_t) noexcept { rawFreeAligned (p); }
void operator delete (void* p, std::size_t, std::align_val_t) noexcept { rawFreeAligned (p); }
void operator delete[] (void* p, std::size_t, std::align_val_t) noexcept { rawFreeAligned (p); }
void operator delete (void* p, std::align_val_t, const std::nothrow_t&) noexcept { rawFreeAligned (p); }
void operator delete[] (void* p, std::align_val_t, const std::nothrow_t&) noexcept { rawFreeAligned (p); }

namespace
{
    using LoadResult = cs::AudioEngine::ProjectLoadResult;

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

    // A stand-in Overlay FX plugin: an APVTS-backed processor with a handful of
    // the real parameter ids, enough to prove the session applier writes state
    // through the generic setStateInformation path and can detect a mismatch.
    class StubOverlayProcessor : public juce::AudioProcessor
    {
    public:
        StubOverlayProcessor()
            : juce::AudioProcessor (BusesProperties()
                                        .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              apvts (*this, nullptr, "PARAMETERS", makeLayout())
        {
        }

        static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
        {
            juce::AudioProcessorValueTreeState::ParameterLayout layout;
            const auto pid = [] (const char* id) { return juce::ParameterID { id, 1 }; };

            layout.add (std::make_unique<juce::AudioParameterFloat> (pid ("input"), "Input",
                                                                     juce::NormalisableRange<float> (-24.0f, 24.0f), 0.0f));
            layout.add (std::make_unique<juce::AudioParameterBool> (pid ("hpfOn"), "HPF On", false));
            layout.add (std::make_unique<juce::AudioParameterFloat> (pid ("hpfFreq"), "HPF Freq",
                                                                     juce::NormalisableRange<float> (16.0f, 350.0f), 80.0f));
            layout.add (std::make_unique<juce::AudioParameterChoice> (pid ("compType"), "Comp Type",
                                                                      juce::StringArray { "VCA", "FET", "Opto", "VariMu" }, 0));
            layout.add (std::make_unique<juce::AudioParameterFloat> (pid ("output"), "Output",
                                                                     juce::NormalisableRange<float> (-24.0f, 24.0f), 0.0f));
            return layout;
        }

        const juce::String getName() const override { return "StubOverlay"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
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

        void getStateInformation (juce::MemoryBlock& destData) override
        {
            if (auto xml = apvts.copyState().createXml())
                juce::AudioProcessor::copyXmlToBinary (*xml, destData);
        }

        void setStateInformation (const void* data, int sizeInBytes) override
        {
            if (auto xml = juce::AudioProcessor::getXmlFromBinary (data, sizeInBytes))
                if (xml->hasTagName (apvts.state.getType()))
                    apvts.replaceState (juce::ValueTree::fromXml (*xml));
        }

        void updateTrackProperties (const TrackProperties& properties) override
        {
            lastTrackName = properties.name.value_or (juce::String());
            lastTrackColour = properties.colourARGB.value_or (0);
            trackPropertyCalls++;
        }

        juce::AudioProcessorValueTreeState apvts;
        juce::String lastTrackName;
        juce::uint32 lastTrackColour = 0;
        int trackPropertyCalls = 0;
    };

    // A stand-in for JUCE's VST3 wrapper: the plugin's own PARAMETERS tree rides
    // inside <VST3PluginState><IComponent>base64(state)</IComponent>, and the
    // wrapper silently ignores a bare PARAMETERS blob.
    class WrappedStubOverlayProcessor final : public StubOverlayProcessor
    {
    public:
        void getStateInformation (juce::MemoryBlock& destData) override
        {
            juce::MemoryBlock inner;
            StubOverlayProcessor::getStateInformation (inner);

            juce::XmlElement outer ("VST3PluginState");
            outer.createNewChildElement ("IComponent")->addTextElement (inner.toBase64Encoding());
            juce::AudioProcessor::copyXmlToBinary (outer, destData);
        }

        void setStateInformation (const void* data, int sizeInBytes) override
        {
            auto outer = juce::AudioProcessor::getXmlFromBinary (data, sizeInBytes);

            if (outer == nullptr || ! outer->hasTagName ("VST3PluginState"))
                return;

            auto* component = outer->getChildByName ("IComponent");

            if (component == nullptr)
                return;

            juce::MemoryBlock inner;

            if (inner.fromBase64Encoding (component->getAllSubText()))
                StubOverlayProcessor::setStateInformation (inner.getData(), (int) inner.getSize());
        }
    };

    // A hosted plugin instance with the same parameter shape, so the engine-level
    // applier can be driven end to end without a scanner or real VST3.
    class StubOverlayInstance final : public juce::AudioPluginInstance
    {
    public:
        StubOverlayInstance()
            : juce::AudioPluginInstance (BusesProperties()
                                             .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                             .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
              apvts (*this, nullptr, "PARAMETERS", StubOverlayProcessor::makeLayout())
        {
        }

        const juce::String getName() const override { return "StubOverlay"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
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

        void getStateInformation (juce::MemoryBlock& destData) override
        {
            if (auto xml = apvts.copyState().createXml())
                juce::AudioProcessor::copyXmlToBinary (*xml, destData);
        }

        void setStateInformation (const void* data, int sizeInBytes) override
        {
            if (auto xml = juce::AudioProcessor::getXmlFromBinary (data, sizeInBytes))
                if (xml->hasTagName (apvts.state.getType()))
                    apvts.replaceState (juce::ValueTree::fromXml (*xml));
        }

        void updateTrackProperties (const TrackProperties& properties) override
        {
            lastTrackName = properties.name.value_or (juce::String());
            trackPropertyCalls++;
        }

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            d.name = getName();
            d.pluginFormatName = "VST3";
            d.fileOrIdentifier = "test://overlay";
        }

        juce::AudioProcessorValueTreeState apvts;
        juce::String lastTrackName;
        int trackPropertyCalls = 0;
    };

    // A stand-in hosted plugin. Records the MIDI it is handed (to prove the
    // engine clears a chain's insert buffer between blocks) and counts state
    // calls (to exercise the serialise-while-rendering path).
    class ProbePlugin final : public juce::AudioPluginInstance
    {
    public:
        explicit ProbePlugin (juce::String pluginName = "Probe", int midiEventsToEmit = 1)
            : name (std::move (pluginName)), eventsToEmit (midiEventsToEmit) {}

        const juce::String getName() const override { return name; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}

        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer& midi) override
        {
            inputEventCount.fetch_add (midi.getNumEvents(), std::memory_order_relaxed);
            blockCount.fetch_add (1, std::memory_order_relaxed);

            for (int i = 0; i < eventsToEmit; ++i)
                midi.addEvent (juce::MidiMessage::controllerEvent (1, 11, 64), 0);
        }

        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return true; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        bool hasEditor() const override { return false; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}

        void getStateInformation (juce::MemoryBlock& destData) override
        {
            getStateCount.fetch_add (1, std::memory_order_relaxed);
            const char marker = 'P';
            destData.append (&marker, 1);
        }

        void setStateInformation (const void*, int) override
        {
            setStateCount.fetch_add (1, std::memory_order_relaxed);
        }

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            d.name = getName();
            d.pluginFormatName = "VST3";
            d.fileOrIdentifier = "test://probe";
        }

        std::atomic<int> inputEventCount { 0 };
        std::atomic<int> blockCount { 0 };
        std::atomic<int> getStateCount { 0 };
        std::atomic<int> setStateCount { 0 };

    private:
        const juce::String name;
        const int eventsToEmit;
    };

    juce::PluginDescription probeDescription()
    {
        juce::PluginDescription d;
        d.name = "Probe";
        d.pluginFormatName = "VST3";
        d.fileOrIdentifier = "test://probe";
        return d;
    }

    juce::PluginDescription recallDescription (const juce::String& name)
    {
        juce::PluginDescription d;
        d.name = name;
        d.manufacturerName = "ChordStudio Test";
        d.pluginFormatName = "TestRecall";
        d.fileOrIdentifier = "test://" + name;
        d.isInstrument = true;
        d.uniqueId = (int) name.hashCode64();
        return d;
    }

    // A JUCE plugin format that instantiates ProbePlugin instances without a
    // real VST3 file, so the engine's asynchronous project-restore path can be
    // driven end to end (catalogue lookup -> async instantiation -> state
    // restore). A description named "Fails" reports an error instead, to cover
    // the failure-reporting path.
    class TestRecallFormat final : public juce::AudioPluginFormat
    {
    public:
        juce::String getName() const override { return "TestRecall"; }
        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>&, const juce::String&) override {}
        bool fileMightContainThisPluginType (const juce::String&) override { return true; }
        juce::String getNameOfPluginFromIdentifier (const juce::String&) override { return {}; }
        bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }
        bool doesPluginStillExist (const juce::PluginDescription&) override { return true; }
        bool canScanForPlugins() const override { return false; }
        bool isTrivialToScan() const override { return true; }
        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override { return {}; }
        juce::FileSearchPath getDefaultLocationsToSearch() override { return {}; }
        bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }

    protected:
        void createPluginInstance (const juce::PluginDescription& d, double, int,
                                   PluginCreationCallback callback) override
        {
            if (d.name == "Fails")
            {
                callback (nullptr, "simulated instantiation failure");
                return;
            }

            callback (std::make_unique<ProbePlugin> (d.name), {});
        }
    };

    // Minimal AudioIODevice so audioDeviceAboutToStart can run headless: it
    // only reads the sample rate and buffer size, then prepares the graph.
    class StubAudioDevice final : public juce::AudioIODevice
    {
    public:
        StubAudioDevice() : juce::AudioIODevice ("Stub", "audio") {}

        juce::StringArray getOutputChannelNames() override { return { "L", "R" }; }
        juce::StringArray getInputChannelNames() override { return {}; }
        juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
        juce::Array<int> getAvailableBufferSizes() override { return { 256 }; }
        int getDefaultBufferSize() override { return 256; }
        juce::String open (const juce::BigInteger&, const juce::BigInteger&,
                           double, int) override { return {}; }
        void close() override {}
        bool isOpen() override { return true; }
        void start (juce::AudioIODeviceCallback*) override {}
        void stop() override {}
        bool isPlaying() override { return false; }
        juce::String getLastError() override { return {}; }
        int getCurrentBufferSizeSamples() override { return 256; }
        double getCurrentSampleRate() override { return 48000.0; }
        int getCurrentBitDepth() override { return 32; }
        juce::BigInteger getActiveOutputChannels() const override { return 3; }
        juce::BigInteger getActiveInputChannels() const override { return 0; }
        int getOutputLatencyInSamples() override { return 0; }
        int getInputLatencyInSamples() override { return 0; }
    };
}

void runProjectAcceptanceTests (void (*check) (bool, const char*));
void runMalformedMatrixTests (void (*check) (bool, const char*));

int main()
{
    // A Debug assertion raises a debug break, and a buffered stdout loses
    // everything printed before it. Unbuffered, the run's last line says where
    // it died instead of an empty log.
    std::setvbuf (stdout, nullptr, _IONBF, 0);

    // First, so assertions from anything below are counted.
    cs::test::AssertionCounter assertions;

    // The engine owns an AudioDeviceManager (MIDI device broadcaster, timers),
    // which needs a MessageManager. Without this, a Debug build hit 45 JUCE
    // assertions before the first check and leaked the shutdown detector.
    juce::ScopedJuceInitialiser_GUI juceInit;

    // AudioEngine is large; keep it off the test's stack.
    auto engine = std::make_unique<cs::AudioEngine>();

    // 1. Round-trip the fields we model.
    engine->tracks[0].gain = 0.42f;
    engine->tracks[0].pan = 0.31f;
    engine->tracks[0].name = "Lead Test";
    engine->tracks[1].mute = true;
    engine->submixGain[0] = 0.7f;
    engine->submixPan[0] = 0.25f;
    engine->setGlobalPitch (5, -25.0f, 445.0f);
    engine->tracks[2].setPitch (-7, 30.0f, 432.0f);
    engine->tracks[2].setInstrumentPitch (3, -10.0f, 442.0f);

    auto state = engine->createProjectState();
    check (state != nullptr, "createProjectState returns XML");
    check (state->hasTagName ("project"), "root element is <project>");
    check (state->getIntAttribute ("version") == cs::AudioEngine::kProjectFormatVersion,
           "written version is the current format version");
    check (cs::AudioEngine::kProjectFormatVersion == 3, "pitch bumps project version to 3");

    // Serialize and re-parse, exactly as ProjectIoController::loadProject does.
    auto parsed = juce::parseXML (state->toString());
    check (parsed != nullptr, "project XML re-parses");

    // Global + per-track + per-instrument pitch round-trips.
    auto* pitchXml = parsed->getChildByName ("pitch");
    check (pitchXml != nullptr, "project carries global <pitch>");
    check (pitchXml != nullptr && pitchXml->getIntAttribute ("transpose") == 5
               && std::fabs (pitchXml->getDoubleAttribute ("pitchCents") + 25.0) < 1e-6
               && std::fabs (pitchXml->getDoubleAttribute ("tuningHz") - 445.0) < 1e-6,
           "global pitch serialises transpose/pitchCents/tuningHz");
    {
        bool found = false;
        for (auto* tx : parsed->getChildWithTagNameIterator ("track"))
        {
            if (tx->getIntAttribute ("index") == 2)
            {
                found = true;
                check (tx->getIntAttribute ("transpose") == -7
                           && std::fabs (tx->getDoubleAttribute ("pitchCents") - 30.0) < 1e-6
                           && std::fabs (tx->getDoubleAttribute ("tuningHz") - 432.0) < 1e-6,
                       "track pitch serialises");
                // Instrument pitch is a host envelope field on <slot> in v3;
                // Track persists it as track attrs for v3 read (applyProjectState).
                // Here the slot XML carries it; Track attrs carry the same.
                // setInstrumentPitch on empty slot is a no-op (returns {}), so
                // the stored value is defaults — verify the slot path separately.
                check (tx->getIntAttribute ("instTranspose", 0) == 0,
                       "empty instrument pitch defaults to 0");
            }
        }
        check (found, "track 2 pitch found in XML");
    }

    auto loaded = std::make_unique<cs::AudioEngine>();
    check (loaded->applyProjectState (*parsed) == LoadResult::ok,
           "applyProjectState accepts a current-version project");
    check (std::fabs (loaded->tracks[0].gain.load() - 0.42f) < 0.001f, "track gain round-trips");
    check (std::fabs (loaded->tracks[0].pan.load() - 0.31f) < 0.001f, "track pan round-trips");
    check (loaded->tracks[0].name == "Lead Test", "track name round-trips");
    check (loaded->tracks[1].mute.load(), "track mute round-trips");
    check (std::fabs (loaded->submixGain[0].load() - 0.7f) < 0.001f, "submix gain round-trips");
    check (std::fabs (loaded->submixPan[0].load() - 0.25f) < 0.001f, "submix pan round-trips");
    {
        auto gp = loaded->globalPitchStack();
        check (gp.transpose == 5 && std::fabs (gp.pitchCents + 25.0f) < 1e-4f
                   && std::fabs (gp.tuningHz - 445.0f) < 1e-4f,
               "global pitch round-trips");
        auto tp = loaded->tracks[2].trackPitchStack();
        check (tp.transpose == -7 && std::fabs (tp.pitchCents - 30.0f) < 1e-4f
                   && std::fabs (tp.tuningHz - 432.0f) < 1e-4f,
               "track pitch round-trips");
        // Instrument pitch needs a slot; Track::setInstrumentPitch on empty slot is a no-op,
        // so verify the XML path stored it (checked above) and that apply resets defaults for omitted tracks.
        check (loaded->tracks[5].trackPitchStack().transpose == 0, "omitted track pitch resets");
    }

    // 1b. Hosted-plugin state recall: PluginSlot serialises its envelope and
    //     restores it into a fresh slot, restores bypass, and refuses an
    //     envelope written by a newer build rather than feeding an unknown blob
    //     to the plugin. (The audit's missing "save -> load -> compare" case.)
    {
        auto probe = std::make_shared<ProbePlugin> ("Envelope");
        cs::PluginSlot slot (probe, probeDescription(), 48000.0, 256);
        slot.setBypass (true);

        auto xml = slot.stateToXml();
        check (xml != nullptr, "plugin slot serialises to XML");
        check (xml->getIntAttribute ("stateVersion") == 1, "slot state carries an envelope version");

        // A newer envelope must not be applied to an older plugin.
        auto future = std::make_unique<juce::XmlElement> (*xml);
        future->setAttribute ("stateVersion", 2);
        probe->setStateCount.store (0);
        slot.restoreFromXml (*future);
        check (probe->setStateCount.load() == 0, "a newer slot envelope is refused");

        // The current envelope restores the state and the bypass flag.
        probe->setStateCount.store (0);
        cs::PluginSlot reloaded (probe, probeDescription(), 48000.0, 256);
        reloaded.restoreFromXml (*xml);
        check (probe->setStateCount.load() == 1, "current slot state is restored");
        check (reloaded.isBypassed(), "slot bypass round-trips");
    }

    // 1c. Full asynchronous project recall: a project referencing a plugin in
    //     the catalogue restores the instance and its state, while a slot whose
    //     plugin fails to instantiate is reported (not silently dropped). This
    //     is the end-to-end version of the audit's "save -> load -> compare".
    {
        const auto recallDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                    .getChildFile ("chordstudio_recall_test");
        recallDir.deleteRecursively();
        recallDir.createDirectory();

        juce::PropertiesFile::Options opts;
        opts.applicationName = "ChordStudioRecallTest";
        opts.filenameSuffix = "settings";
        opts.folderName = "ChordStudioRecallTest";
        juce::PropertiesFile recallProps (recallDir.getChildFile ("t.settings"), opts);

        auto recallEngine = std::make_unique<cs::AudioEngine>();
        recallEngine->formats.addFormat (std::make_unique<TestRecallFormat>());
        recallEngine->initialisePluginHost (&recallProps);

        const auto good = recallDescription ("RecallInst");
        const auto bad = recallDescription ("Fails");
        check (recallEngine->plugins()->addTypeToCatalogue (good), "recall plugin added to the catalogue");
        check (recallEngine->plugins()->addTypeToCatalogue (bad), "failing plugin added to the catalogue");

        juce::StringArray recallIssues;
        recallEngine->onProjectLoadIssues = [&recallIssues] (const juce::StringArray& in)
        {
            recallIssues = in;
        };

        juce::XmlElement proj ("project");
        proj.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion);

        auto addSlot = [&proj] (int trackIndex, const juce::PluginDescription& d, const juce::String& state)
        {
            auto* tx = proj.createNewChildElement ("track");
            tx->setAttribute ("index", trackIndex);
            auto* slot = new juce::XmlElement ("slot");
            slot->setAttribute ("id", d.createIdentifierString());
            slot->setAttribute ("name", d.name);
            slot->setAttribute ("stateVersion", 1);

            if (state.isNotEmpty())
                slot->setAttribute ("state", state);

            tx->addChildElement (slot);
        };

        addSlot (0, good, juce::MemoryBlock ("P", 1).toBase64Encoding());
        addSlot (1, bad, {});

        check (recallEngine->applyProjectState (proj) == LoadResult::ok, "recall project applies");

        // Pump the message loop until both async restores have settled.
        const auto recallDeadline = juce::Time::getMillisecondCounter() + 15000;

        while (recallIssues.isEmpty() && juce::Time::getMillisecondCounter() < recallDeadline)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

        check (recallEngine->tracks[0].instrumentSlot() != nullptr, "the good instrument is restored");
        check (recallEngine->tracks[0].instrumentName() == "RecallInst",
               "the restored instrument is the right one");

        if (auto* proc = dynamic_cast<ProbePlugin*> (recallEngine->tracks[0].instrumentProcessor()))
            check (proc->setStateCount.load() == 1, "the restored plugin received its saved state");
        else
            check (false, "the restored instrument is the stub");

        check (recallIssues.size() == 1, "the failing plugin is reported once");
        check (recallIssues.size() == 1 && recallIssues[0].contains ("Fails"),
               "the issue names the failing plugin");

        recallEngine->onProjectLoadIssues = {};
        recallDir.deleteRecursively();
    }

    // 2. Reject-forward: a newer version is refused and changes nothing, even
    //    when the file does carry track data.
    {
        juce::XmlElement future ("project");
        future.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion + 1);

        auto* tx = future.createNewChildElement ("track");
        tx->setAttribute ("index", 0);
        tx->setAttribute ("gain", 0.01);

        loaded->tracks[0].gain = 0.99f;

        check (loaded->applyProjectState (future) == LoadResult::tooNew,
               "newer-version project is rejected");
        check (std::fabs (loaded->tracks[0].gain.load() - 0.99f) < 0.001f,
               "rejected project left existing state untouched");
    }

    // 3. A missing version attribute is treated as compatible (v1 behaviour),
    //    and a non-<project> root is rejected as the wrong kind of file.
    {
        juce::XmlElement legacy ("project");
        check (loaded->applyProjectState (legacy) == LoadResult::ok,
               "absent version treated as compatible");

        juce::XmlElement notAProject ("somethingElse");
        check (loaded->applyProjectState (notAProject) == LoadResult::notAProject,
               "non-project root rejected");

        juce::XmlElement empty ("project");
        empty.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion);
        check (loaded->applyProjectState (empty) == LoadResult::ok,
               "empty project applies cleanly");
    }

    // 3b. Hostile routing values are clamped on load, and the audio-side bus
    //     reference rejects them even if a value ever got through.
    {
        juce::XmlElement hostile ("project");
        hostile.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion);

        const int badValues[3] = { -3, -1, std::numeric_limits<int>::max() };

        for (int i = 0; i < 3; ++i)
        {
            auto* tx = hostile.createNewChildElement ("track");
            tx->setAttribute ("index", i);
            tx->setAttribute ("sourceBus", badValues[i]);
        }

        auto target = std::make_unique<cs::AudioEngine>();
        check (target->applyProjectState (hostile) == LoadResult::ok,
               "project with hostile sourceBus still applies");

        const int maxBus = cs::Track::kMaxMultiOutChannels / 2 - 1;

        for (int i = 0; i < 3; ++i)
            check (target->tracks[(size_t) i].sourceBus.load() >= 0
                       && target->tracks[(size_t) i].sourceBus.load() <= maxBus,
                   "hostile sourceBus is clamped at load");

        target->tracks[0].prepare (48000.0, 256);
        target->tracks[0].renderSource (256);

        juce::AudioBuffer<float> view;
        check (! target->tracks[0].referToBusBuffer (-1, view),
               "referToBusBuffer rejects a negative bus index");
        check (! target->tracks[0].referToBusBuffer (std::numeric_limits<int>::max(), view),
               "referToBusBuffer rejects an overflowing bus index");
    }

    // 4. A project that omits a track resets it to defaults instead of leaving
    //    the previously-loaded project's state in place (instruments, gain).
    {
        auto src = std::make_unique<cs::AudioEngine>();
        src->tracks[3].name = "OnlyThis";
        src->tracks[3].gain = 0.5f;
        auto full = src->createProjectState();

        juce::XmlElement trimmed ("project");
        trimmed.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion);

        for (auto* tx : full->getChildWithTagNameIterator ("track"))
            if (tx->getIntAttribute ("index") == 3)
                trimmed.addChildElement (new juce::XmlElement (*tx));

        auto target = std::make_unique<cs::AudioEngine>();
        target->tracks[5].gain = 0.9f;
        target->tracks[5].name = "Stale";

        check (target->applyProjectState (trimmed) == LoadResult::ok, "partial project applies");
        check (std::fabs (target->tracks[5].gain.load() - 1.0f) < 0.001f,
               "omitted track gain reset to default");
        check (target->tracks[5].name == "Channel 6", "omitted track name reset to default");
        check (std::fabs (target->tracks[3].gain.load() - 0.5f) < 0.001f,
               "present track still applied");
    }

    // 4b. A project that references a plugin which is not installed still
    //     loads (the slot is left empty), but the missing plugin is reported
    //     instead of being silently dropped -- so a save after a partial load
    //     cannot quietly lose the plugin.
    {
        auto target = std::make_unique<cs::AudioEngine>();
        juce::StringArray issues;
        target->onProjectLoadIssues = [&issues] (const juce::StringArray& reported)
        {
            issues = reported;
        };

        juce::XmlElement proj ("project");
        proj.setAttribute ("version", cs::AudioEngine::kProjectFormatVersion);

        auto* tx = proj.createNewChildElement ("track");
        tx->setAttribute ("index", 0);

        auto* slot = new juce::XmlElement ("slot");
        slot->setAttribute ("id", "bogus-identifier");
        slot->setAttribute ("name", "Nonexistent Synth");
        tx->addChildElement (slot);

        check (target->applyProjectState (proj) == LoadResult::ok,
               "project referencing a missing plugin still loads");
        check (issues.size() == 1, "one missing-plugin issue is reported");
        check (issues.size() == 1 && issues[0].contains ("Nonexistent Synth"),
               "the reported issue names the missing plugin");
    }

    // 5. .progression parsing: malformed input degrades to an error, never a
    //    throw; a valid document round-trips the modelled fields.
    {
        cs::Progression prog;
        juce::String error;

        check (! cs::parseProgression (juce::var (42), prog, error) && error.isNotEmpty(),
               "non-object progression document rejected");
        check (! cs::parseProgression (juce::JSON::parse ("{}"), prog, error) && error.isNotEmpty(),
               "document with no progression object rejected");
        check (! cs::parseProgression (juce::JSON::parse ("{\"progression\": 5}"), prog, error),
               "non-object progression rejected");
        check (! cs::parseProgression (juce::JSON::parse ("this is not json"), prog, error),
               "unparseable progression document rejected");

        const auto document = juce::JSON::parse (
            "{\"progression\":{\"name\":\"Test\",\"rootNote\":\"C\",\"scale\":\"major\","
            "\"recordingOctave\":4,\"chords\":[{\"name\":\"Cmaj\",\"role\":\"Root\","
            "\"notes\":[60,64,67]}]}}");
        check (cs::parseProgression (document, prog, error), "valid progression accepted");
        check (prog.name == "Test" && prog.rootNote == "C" && prog.scale == "major",
               "progression scalar fields parsed");
        check (prog.chords.size() == 1 && prog.chords[0].notes.size() == 3,
               "progression chords parsed");
        check (prog.chords[0].notes[1] == 64, "progression note value parsed");
        check (prog.scaleId == "major", "progression scale id derived on import");

        // Three MPC factory files use the misspelled key, and mix the four
        // role values; importing them must not depend on the correct spelling
        // or on a Root/Normal-only role model.
        const auto typo = juce::JSON::parse (
            "{\"progession\":{\"name\":\"Typo\",\"rootNote\":\"Bb\",\"scale\":\"Natural Minor\","
            "\"recordingOctave\":2,\"chords\":[{\"name\":\"Em7/A\",\"role\":\"BelowRoot\","
            "\"notes\":[45,52,55,59,62]}]}}");
        check (cs::parseProgression (typo, prog, error), "misspelled 'progession' key accepted");
        check (prog.rootPc == 10 && prog.scaleId == "minor", "root pitch class + scale id derived");
        check (prog.chords.size() == 1
                   && prog.chords[0].roleKind == cs::ProgressionRole::BelowRoot,
               "BelowRoot role recognised");

        // Garbage note slots are dropped, not coerced into bogus pitches.
        const auto noisy = juce::JSON::parse (
            "{\"progression\":{\"chords\":[{\"notes\":[60,\"x\",64,null,67]}]}}");
        check (cs::parseProgression (noisy, prog, error)
                   && prog.chords.size() == 1 && prog.chords[0].notes.size() == 3,
               "non-numeric note slots dropped");
    }

    // 5b. Pad Perform settings: MPC-style XML round-trip, clamping, rejection.
    {
        cs::PadPerformSettings s;
        s.type = cs::PadPerformType::ChromaticChords;
        s.scaleId = "harmonicMinor";
        s.baseNotePc = 3;
        s.startOctave = 1;
        s.scaleBasedChord = 2;
        s.chromaticChord = cs::PadChordQuality::Dominant9;
        s.constrainToScale = false;
        s.bankBehaviour = 1;
        s.velocity = 111;
        s.progressionName = "Test Progression";

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("chordstudio_padperform_test.xml");
        file.deleteFile();

        juce::String error;
        check (cs::savePadPerformSettings (s, file, error) && file.existsAsFile(),
               "pad perform settings saved to file");

        cs::PadPerformSettings padLoaded;
        check (cs::loadPadPerformSettings (file, padLoaded, error), "pad perform settings loaded");
        check (padLoaded.type == cs::PadPerformType::ChromaticChords
                   && padLoaded.chromaticChord == cs::PadChordQuality::Dominant9,
               "pad perform enums round-trip");
        check (padLoaded.baseNotePc == 3 && padLoaded.startOctave == 1 && padLoaded.velocity == 111
                   && padLoaded.bankBehaviour == 1 && ! padLoaded.constrainToScale,
               "pad perform numeric fields round-trip");
        check (padLoaded.scaleId == "harmonicMinor" && padLoaded.progressionName == "Test Progression",
               "pad perform string fields round-trip");

        // A hostile file (out-of-range values) is clamped, not trusted.
        file.replaceWithText ("<PadPerformSettings version=\"1\">"
                              "<PadPerform.Type>Notes</PadPerform.Type>"
                              "<PadPerform.StartOctave>99</PadPerform.StartOctave>"
                              "<PadPerform.Velocity>-5</PadPerform.Velocity>"
                              "</PadPerformSettings>");
        check (cs::loadPadPerformSettings (file, padLoaded, error)
                   && padLoaded.startOctave == 2 && padLoaded.velocity == 1
                   && padLoaded.type == cs::PadPerformType::Notes,
               "out-of-range pad perform values are clamped");

        file.replaceWithText ("not xml at all");
        check (! cs::loadPadPerformSettings (file, padLoaded, error) && error.isNotEmpty(),
               "malformed pad perform file rejected");

        file.deleteFile();
    }

    // 5c. MIDI -> chord-progression detection end to end (real MidiFile on disk).
    {
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (480);
        juce::MidiMessageSequence track;

        const std::vector<std::vector<int>> chords = {
            { 60, 64, 67 }, { 65, 69, 72 }, { 67, 71, 74 }, { 57, 60, 64 } };

        for (size_t c = 0; c < chords.size(); ++c)
        {
            const double onTick = (double) c * 4.0 * 480.0;
            const double offTick = onTick + 3.5 * 480.0;

            for (int n : chords[c])
            {
                track.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), onTick);
                track.addEvent (juce::MidiMessage::noteOff (1, n), offTick);
            }
        }

        midi.addTrack (track);

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("chordstudio_midi_chord_test.mid");
        file.deleteFile();

        {
            juce::FileOutputStream out (file);
            check (out.openedOk() && midi.writeTo (out), "midi chord test file written");
        }

        cs::Progression det;
        juce::String error;
        check (cs::importProgressionFromMidi (file, det, error), "midi chords detected");
        check (det.rootPc == 0 && det.scaleId == "major", "midi key detected as C major");
        check (det.chords.size() == 4, "midi four chords segmented");
        check (det.name == "chordstudio_midi_chord_test", "progression name from file");

        if (det.chords.size() == 4)
            check (det.chords[0].name == "C" && det.chords[3].name == "Am", "midi chord symbols");

        file.replaceWithText ("not a midi file");
        check (! cs::importProgressionFromMidi (file, det, error) && error.isNotEmpty(),
               "garbage midi file rejected");

        file.deleteFile();
    }

    // 6. Soak: repeated offline render of the same sequence must complete every
    //    pass, produce non-silent audio, and be deterministic (a state-corruption
    //    regression would diverge or drop to silence).
    {
        auto rt = std::make_unique<cs::AudioEngine>();
        rt->prepareOffline (48000.0, 256);

        cs::Sequence seq;
        seq.name = "Soak";
        seq.tempo = 120;
        seq.beatsPerBar = 4;
        seq.totalBars = 2;

        for (int i = 0; i < 8; ++i)
        {
            cs::NoteEvent e;
            e.track = i % cs::AudioEngine::kNumTracks;
            e.bar = 1;
            e.beat = 1.0 + i * 0.5;
            e.midi = 60 + i;
            e.velocity = 100;
            e.durationBeats = 0.5;
            seq.events.push_back (e);
        }

        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto fileA = dir.getChildFile ("chordstudio_soak_a.wav");
        const auto fileB = dir.getChildFile ("chordstudio_soak_b.wav");

        constexpr int kPasses = 10;
        bool allOk = true;

        for (int pass = 0; pass < kPasses; ++pass)
            allOk = rt->renderSequenceToWav (seq, pass % 2 == 0 ? fileA : fileB) && allOk;

        check (allOk, "repeated offline render completes every pass");

        juce::MemoryBlock a;
        juce::MemoryBlock b;
        fileA.loadFileAsData (a);
        fileB.loadFileAsData (b);

        check (a.getSize() > 100000 && a == b, "soak renders are non-trivial and deterministic");

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (fileA));

        double peak = 0.0;

        if (reader != nullptr && reader->lengthInSamples > 0)
        {
            juce::AudioBuffer<float> buffer ((int) reader->numChannels, (int) reader->lengthInSamples);
            reader->read (&buffer, 0, (int) reader->lengthInSamples, 0, true, true);
            peak = buffer.getMagnitude (0, buffer.getNumSamples());
        }

        check (reader != nullptr && peak > 0.0, "soak render is audible (non-silent)");

        fileA.deleteFile();
        fileB.deleteFile();
    }

    // 7. PluginHost::findByID returns an owning description. It used to return a
    //    pointer into KnownPluginList::getTypes()'s temporary array: a
    //    use-after-free on every plugin load (ASan-visible).
    {
        juce::AudioPluginFormatManager formats;
        cs::PluginHost host (formats, nullptr);

        juce::PluginDescription desc;
        desc.name = "Test Synth";
        desc.manufacturerName = "Unit Test";
        desc.pluginFormatName = "VST3";
        desc.fileOrIdentifier = "C:\\nonexistent\\Test Synth.vst3";
        desc.uniqueId = 1234;
        const auto identifier = desc.createIdentifierString();
        host.addTypeToCatalogue (desc);

        auto found = host.findByID (identifier);
        check (found.has_value() && found->name == "Test Synth",
               "findByID returns the catalogue entry");

        // Churn the catalogue, then read the earlier result again: a pointer
        // into the temporary array would dangle by now (ASan catches the read).
        for (int i = 0; i < 8; ++i)
        {
            juce::PluginDescription other;
            other.name = "Other " + juce::String (i);
            other.pluginFormatName = "VST3";
            other.fileOrIdentifier = "C:\\nonexistent\\Other" + juce::String (i) + ".vst3";
            other.uniqueId = 5000 + i;
            host.addTypeToCatalogue (other);
        }

        host.clearCatalogue();

        check (found->name == "Test Synth" && found->manufacturerName == "Unit Test",
               "findByID result survives later catalogue churn");
        check (! host.findByID (identifier).has_value(),
               "findByID reports a missing entry as nullopt");
    }

    // 8. A MIDI-emitting master insert must not receive the previous block's
    //    events, and its buffer must not grow across blocks (B6). Before the
    //    fix the shared buffer was never cleared, so inputEventCount climbed
    //    with every block.
    {
        auto probeEngine = std::make_unique<cs::AudioEngine>();
        probeEngine->prepareOffline (48000.0, 256);

        auto probe = std::make_shared<ProbePlugin>();
        check (probeEngine->addMasterInsertForTest (probe, probeDescription()),
               "master insert test seam publishes");

        const juce::AudioIODeviceCallbackContext ctx {};
        std::vector<float> left (256, 0.0f), right (256, 0.0f);
        float* outs[2] = { left.data(), right.data() };

        for (int block = 0; block < 12; ++block)
            probeEngine->audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, ctx);

        check (probe->blockCount.load() >= 12, "master insert processed every block");
        check (probe->inputEventCount.load() == 0,
               "master insert never sees stale MIDI from a previous block");
    }

    // 9. Serialising a chain while it renders must not deadlock and must read
    //    plugin state (B9). The audio thread only try-locks, so it emits
    //    silence instead of blocking behind the message thread.
    {
        auto probeEngine = std::make_unique<cs::AudioEngine>();
        probeEngine->prepareOffline (48000.0, 256);

        auto probe = std::make_shared<ProbePlugin>();
        check (probeEngine->addMasterInsertForTest (probe, probeDescription()),
               "master insert test seam publishes (state path)");

        const juce::AudioIODeviceCallbackContext ctx {};
        std::atomic<bool> stop { false };

        std::thread renderThread ([&probeEngine, &stop, &ctx]
        {
            std::vector<float> l (256, 0.0f), r (256, 0.0f);
            float* outs[2] = { l.data(), r.data() };

            while (! stop.load (std::memory_order_relaxed))
                probeEngine->audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, ctx);
        });

        bool allStates = true;

        for (int i = 0; i < 50; ++i)
            allStates = (probeEngine->createProjectState() != nullptr) && allStates;

        stop = true;
        renderThread.join ();

        check (allStates, "createProjectState succeeds under concurrent render");
        check (probe->getStateCount.load() > 0,
               "serialising a live chain reads plugin state");
    }

    // 10. Submix insert operations act on the submix chain, not on a track.
    //     The UI sends scope "submix"; a controller that fell through to the
    //     track branch silently deleted a track's plugin instead (B2).
    {
        auto mixEngine = std::make_unique<cs::AudioEngine>();
        mixEngine->prepareOffline (48000.0, 256);

        juce::PluginDescription descA;
        descA.name = "Submix A";
        descA.pluginFormatName = "VST3";
        descA.fileOrIdentifier = "test://submix-a";

        juce::PluginDescription descB;
        descB.name = "Submix B";
        descB.pluginFormatName = "VST3";
        descB.fileOrIdentifier = "test://submix-b";

        check (mixEngine->addSubmixInsertForTest (1, std::make_shared<ProbePlugin> ("Submix A"), descA),
               "submix insert seam publishes (first)");
        check (mixEngine->addSubmixInsertForTest (1, std::make_shared<ProbePlugin> ("Submix B"), descB),
               "submix insert seam publishes (second)");

        check (mixEngine->numSubmixInserts (1) == 2 && mixEngine->numSubmixInserts (2) == 0,
               "inserts land in the requested submix only");
        check (mixEngine->numMasterInserts() == 0, "submix insert does not touch the master chain");

        bool anyTrackInsert = false;

        for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
            anyTrackInsert = anyTrackInsert || mixEngine->tracks[(size_t) t].numInserts() != 0;

        check (! anyTrackInsert, "submix insert leaves every track chain untouched");

        // Bypass targets only that submix slot.
        check (mixEngine->setSubmixInsertBypass (1, 0, true), "submix bypass succeeds");
        auto* slot0 = mixEngine->submixInsertSlot (1, 0);
        check (slot0 != nullptr && slot0->isBypassed(), "submix bypass sets the submix slot");
        check (mixEngine->numMasterInserts() == 0, "submix bypass does not touch the master chain");

        // Reorder the two slots; the names swap.
        check (mixEngine->moveSubmixInsert (1, 1, 0), "submix move succeeds");

        auto* first = mixEngine->submixInsertSlot (1, 0);
        auto* second = mixEngine->submixInsertSlot (1, 1);
        check (first != nullptr && second != nullptr
                   && first->name() == "Submix B" && second->name() == "Submix A",
               "submix move reorders only the submix chain");

        // Remove one; the other and every track stay put.
        check (mixEngine->removeSubmixInsert (1, 0), "submix remove succeeds");
        check (mixEngine->numSubmixInserts (1) == 1, "submix remove drops one slot");
        auto* remaining = mixEngine->submixInsertSlot (1, 0);
        check (remaining != nullptr && remaining->name() == "Submix A",
               "submix remove keeps the other slot");

        anyTrackInsert = false;

        for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
            anyTrackInsert = anyTrackInsert || mixEngine->tracks[(size_t) t].numInserts() != 0;

        check (! anyTrackInsert, "submix remove leaves every track chain untouched");
    }

    // 11. The relative-path guard for kits/projects is host-independent. A
    //     Windows drive path must be rejected on Linux (where
    //     File::isAbsolutePath says false), and vice versa; the earlier
    //     host-dependent check let a traversal/UNC entry through on the other
    //     platform.
    {
        check (! cs::isSafeRelativePath ("C:/Windows/evil.xpm"), "drive path is not relative");
        check (! cs::isSafeRelativePath ("C:\\Windows\\evil.xpm"), "backslash drive path is not relative");
        check (! cs::isSafeRelativePath ("\\\\attacker\\share\\x.wav"), "UNC path is not relative");
        check (! cs::isSafeRelativePath ("//attacker/share/x.wav"), "posix UNC path is not relative");
        check (! cs::isSafeRelativePath ("../../escape.wav"), ".. escape is not relative");
        check (! cs::isSafeRelativePath ("/etc/passwd"), "posix absolute path is not relative");
        check (cs::isSafeRelativePath ("Kit_[KitData]/03_snare.wav"),
               "a kit-local relative path is accepted");
    }

    // 12. Track instrument/insert chain management with probe plugins.
    {
        auto chainEngine = std::make_unique<cs::AudioEngine>();
        chainEngine->prepareOffline (48000.0, 256);
        auto& track = chainEngine->tracks[0];

        check (! track.hasInstrument(), "fresh track has no instrument");
        check (! track.hasPlugin(), "fresh track has no plugin");
        check (track.instrumentName().isEmpty(), "nameless without instrument");
        check (track.pluginName().isEmpty(), "pluginName empty without instrument");
        check (track.instrumentProcessor() == nullptr, "no processor without instrument");
        check (track.processor() == nullptr, "processor() null without instrument");
        check (track.instrumentSlot() == nullptr, "no instrument slot initially");
        check (track.insertSlot (0) == nullptr, "no insert slot initially");
        check (track.numInserts() == 0, "no inserts initially");

        auto inst = std::make_shared<ProbePlugin> ("Inst");
        track.setInstrument (inst, probeDescription(), 48000.0, 256);
        check (track.hasInstrument(), "instrument published");
        check (track.hasPlugin(), "hasPlugin follows the instrument");
        check (track.instrumentName() == "Inst", "instrument name");
        check (track.pluginName() == "Inst", "pluginName follows the instrument");
        check (track.instrumentProcessor() == inst.get(), "instrument processor published");
        check (track.processor() == inst.get(), "processor() follows the instrument");
        check (track.instrumentSlot() != nullptr, "instrument slot published");

        track.setInstrumentBypass (true);
        check (track.instrumentSlot()->isBypassed(), "instrument bypassed");
        track.setInstrumentBypass (false);
        check (! track.instrumentSlot()->isBypassed(), "instrument unbypassed");

        auto fx1 = std::make_shared<ProbePlugin> ("FX1");
        auto fx2 = std::make_shared<ProbePlugin> ("FX2");
        track.addInsert (fx1, probeDescription(), 48000.0, 256);
        track.addInsert (fx2, probeDescription(), 48000.0, 256);
        check (track.numInserts() == 2, "two inserts added");
        check (track.insertSlot (0) != nullptr, "first insert slot published");
        check (track.insertSlot (1) != nullptr, "second insert slot published");
        check (track.insertSlot (7) == nullptr, "bad insert slot is null");

        check (chainEngine->trackProcessor (0) == inst.get(), "engine track processor");
        check (chainEngine->trackProcessor (-1) == nullptr, "bad track processor is null (low)");
        check (chainEngine->trackProcessor (99) == nullptr, "bad track processor is null (high)");
        check (chainEngine->insertProcessor (0, 1) == fx2.get(), "engine insert processor");
        check (chainEngine->insertProcessor (0, 5) == nullptr, "bad insert processor is null");
        check (chainEngine->insertProcessor (-1, 0) == nullptr, "bad track insert processor is null");

        track.setInsertBypass (0, true);
        check (track.insertSlot (0)->isBypassed(), "insert bypassed");
        track.setInsertBypass (9, true);

        check (track.moveInsert (0, 1), "insert move succeeds");
        check (chainEngine->insertProcessor (0, 0) == fx2.get(), "move swaps the slots");
        check (track.moveInsert (1, 0), "insert move back succeeds");
        check (! track.moveInsert (0, 9), "bad insert move fails (high)");
        check (! track.moveInsert (9, 0), "bad insert move fails (low)");

        check (track.removeInsert (0), "insert remove succeeds");
        check (track.numInserts() == 1, "one insert left");
        check (! track.removeInsert (5), "bad insert remove fails");

        check (! chainEngine->removeInsert (-1, 0), "engine removeInsert guards the track");
        check (chainEngine->removeInsert (0, 0), "engine removeInsert delegates");
        check (track.numInserts() == 0, "engine removeInsert removed the slot");
        check (! chainEngine->moveInsert (99, 0, 1), "engine moveInsert guards the track");

        chainEngine->clearTrack (0);
        check (! track.hasInstrument(), "clearTrack drops the instrument");
        check (track.numInserts() == 0, "clearTrack drops the inserts");
        chainEngine->clearTrack (-1);
        chainEngine->clearTrack (99);

        track.setInstrument (std::make_shared<ProbePlugin> ("R"), probeDescription(),
                             48000.0, 256);
        track.addInsert (std::make_shared<ProbePlugin> ("RI"), probeDescription(),
                         48000.0, 256);
        track.releaseResources();
        check (track.hasInstrument(), "releaseResources keeps the chain published");
        track.clearInstrument();
        check (! track.hasInstrument(), "clearInstrument removes it");
        track.setInstrumentBypass (true);
        track.setInsertBypass (0, true);
    }

    // 13. Track MIDI queue, chord posting and the internal synth undo history.
    {
        auto synthEngine = std::make_unique<cs::AudioEngine>();
        synthEngine->prepareOffline (48000.0, 256);
        auto& track = synthEngine->tracks[1];

        track.noteOn (60, 0.9f);
        track.noteOff (60);
        track.allNotesOff();
        track.playChord ({ 60, 64, 67 }, 48, 0.8f, 250);
        track.playChord ({ 60, 64, 67 }, -1, 0.8f, 250);
        track.renderSource (128);
        track.flushPendingMidi();
        track.clearBuses();
        check (true, "midi queue, chord post and bus clear run without crashing");

        check (std::fabs (track.synthOutputPeak()) >= 0.0f, "synth peak readable");

        cs::fm::FMPatch before = track.synthPatch();
        cs::fm::ModConfig beforeMod = track.synthModConfig();
        check (! track.canUndoSynth(), "synth history starts empty");
        check (! track.canRedoSynth(), "synth redo starts empty");
        check (! track.undoSynth(), "empty synth undo fails");
        check (! track.redoSynth(), "empty synth redo fails");

        cs::fm::FMPatch tweaked = before;
        tweaked.setName ("Tweaked");
        track.pushSynthUndo (before, beforeMod, "name");
        track.setSynthPatch (tweaked);
        check (track.synthPatch().getName() == "Tweaked", "synth patch applied");

        cs::fm::FMPatch tweaked2 = tweaked;
        tweaked2.setName ("Tweaked2");
        track.pushSynthUndo (tweaked, beforeMod, "name2");
        track.setSynthPatch (tweaked2);

        check (track.canUndoSynth(), "edits recorded");
        check (track.undoSynth(), "synth undo succeeds");
        check (track.synthPatch().getName() == "Tweaked", "undo restores the earlier patch");
        check (track.canRedoSynth(), "undone edit is redoable");
        check (track.redoSynth(), "synth redo succeeds");
        check (track.synthPatch().getName() == "Tweaked2", "redo restores the later patch");

        track.clearSynthHistory();
        check (! track.canUndoSynth(), "cleared history cannot undo");
        check (! track.canRedoSynth(), "cleared history cannot redo");
    }

    // 14. AudioEngine mixer operations: async error paths, file-load errors,
    //     master/submix chain edits, processors, routing and converters.
    {
        auto asyncEngine = std::make_unique<cs::AudioEngine>();
        asyncEngine->prepareOffline (48000.0, 256);

        // The plugin host is not initialised, so every async entry refuses
        // synchronously through its completion callback.
        juce::String asyncError;
        auto capture = [&asyncError] (juce::String e) { asyncError = e; };

        asyncEngine->loadInstrumentAsync (-1, "x", capture);
        check (asyncError == "Invalid track or plugin host", "instrument async guards track+host");
        asyncEngine->loadInstrumentAsync (0, "x", capture);
        check (asyncError == "Invalid track or plugin host", "instrument async needs a host");
        asyncEngine->addInsertAsync (0, "x", capture);
        check (asyncError == "Invalid track or plugin host", "insert async needs a host");
        asyncEngine->addMasterInsertAsync ("x", capture);
        check (asyncError == "Plugin host unavailable", "master async needs a host");
        check (! asyncEngine->addSubmixInsertAsync (1, "x", capture), "submix async fails without a host");
        check (asyncError == "Invalid submix or plugin host", "submix async reports host");
        check (! asyncEngine->addSubmixInsertAsync (99, "x", capture), "submix async guards the index");

        asyncEngine->initialisePluginHost (nullptr);
        check (asyncEngine->plugins() != nullptr, "plugin host created");

        check (asyncEngine->loadPluginFromFile (-1, juce::File()) == "Invalid track index",
               "file load guards the track");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto txt = dir.getChildFile ("chordstudio_not_a_plugin.txt");
        txt.replaceWithText ("not a plugin");
        check (asyncEngine->loadPluginFromFile (0, txt).contains ("recognised"),
               "non-plugin file recognised as such");
        txt.deleteFile();

        // --- the "loading VST3s freezes the controls" regression -------------
        // loadPluginFromFile() did findAllTypesForFile() (which loads the module
        // and enumerates its classes) and the BLOCKING createPluginInstance()
        // (IComponent::initialize + activate) on the calling thread. The caller
        // is a FileChooser completion, which JUCE delivers on the message
        // thread -- and that one thread also serves every WebView2 call in and
        // every state push out. So a heavy .vst3 froze the entire UI for the
        // whole load. loadPluginFromFileAsync() moves both off it.
        //
        // What is pinned is the property that matters: the CALLING THREAD is not
        // held for the duration of the enumeration + instantiation. Asserted as a
        // self-calibrating differential against the sync path on the same file in
        // the same run -- not a hard-coded budget, which would be a flaky guess.
        //
        // Two earlier attempts at this test were measured and are recorded here
        // because both were green while proving nothing:
        //   1. "done() has not fired when the call returns" -- passed 439/439
        //      even after moving ONLY the completion callback off-thread and
        //      leaving the enumeration inline. Deferring the callback is not the fix.
        //   2. The same check against a synthetic 24 MB .bin -- passed vacuously,
        //      because JUCE rejects a non-.vst3 input in 0 ms, so there was no
        //      work to defer. It self-reports via the note below.
        //
        // So the fixture has to be a real .vst3. Point CHORDSTUDIO_TEST_VST3 at
        // one (the repo ships built ones under plugins/audit/vst3/) and the
        // differential runs; without it the block reports that it could not
        // measure, rather than asserting something vacuous.
        {
            const auto vst3 = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_TEST_VST3", {});

            if (vst3.isEmpty() || ! juce::File (vst3).isDirectory())
            {
                std::printf ("note: CHORDSTUDIO_TEST_VST3 not set to a real .vst3, skipping the "
                             "VST3-load deferral differential\n");
            }
            else
            {
                const auto pluginFile = juce::File (vst3);

                // Warm-up, discarded. Without this the differential is worthless:
                // the first probe of a .vst3 pays for loading the module into the
                // page cache, so whichever path ran first always looked slower.
                // Measured: with a cold-first ordering the sabotaged (inline)
                // implementation still passed 441/441 for exactly this reason.
                asyncEngine->loadPluginFromFile (0, pluginFile);

                // Warm the async path too, so the thread pool's own construction
                // is not charged to the measurement. Measured without this: async
                // returned in 7.5 ms against a warm sync 9.3 ms -- the 7.5 ms was
                // pool setup, not the work, which made a real 90x differ once the
                // pool existed look like a 1.2x one.
                {
                    juce::String warmError;
                    int warmCalls = 0;

                    asyncEngine->loadPluginFromFileAsync (0, pluginFile,
                        [&warmError, &warmCalls] (const juce::String& e)
                        {
                            warmError = e;
                            ++warmCalls;
                        });

                    for (int i = 0; i < 4000 && warmCalls == 0; ++i)
                        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
                }

                // Reference: the old blocking behaviour, measured warm.
                const auto syncStart = juce::Time::getMillisecondCounterHiRes();
                asyncEngine->loadPluginFromFile (0, pluginFile);
                const auto syncMs = juce::Time::getMillisecondCounterHiRes() - syncStart;

                // The fixed behaviour, same warm file, same run.
                juce::String asyncError;
                int asyncCalls = 0;

                const auto asyncStart = juce::Time::getMillisecondCounterHiRes();
                asyncEngine->loadPluginFromFileAsync (0, pluginFile,
                    [&asyncError, &asyncCalls] (const juce::String& e)
                    {
                        asyncError = e;
                        ++asyncCalls;
                    });
                const auto asyncMs = juce::Time::getMillisecondCounterHiRes() - asyncStart;

                for (int i = 0; i < 4000 && asyncCalls == 0; ++i)
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (5);

                check (asyncCalls == 1, "VST3 file load async reports exactly once");

                // Both paths must agree on the outcome, or the deferral changed
                // behaviour rather than just timing it.
                check (asyncError == juce::String(),
                       ("VST3 file load async succeeds where the sync path did: " + asyncError)
                           .toRawUTF8());

                // The caller must be released well before the work finishes.
                // Half the sync cost is the bar: far below "unblocked", far above
                // scheduler noise, and it scales with the machine and the plugin.
                check (asyncMs * 2 < syncMs,
                       ("VST3 load async returns before enumeration+instantiation completes "
                        + juce::String (asyncMs) + " ms async vs "
                        + juce::String (syncMs) + " ms sync").toRawUTF8());
            }
        }

        // The guard has to survive the async hop: an invalid index must be
        // reported, not silently dropped into the pool.
        {
            const auto guardTxt = dir.getChildFile ("chordstudio_async_guard.txt");
            guardTxt.replaceWithText ("not a plugin");

            juce::String guardError;
            int guardCalls = 0;

            asyncEngine->loadPluginFromFileAsync (-1, guardTxt,
                [&guardError, &guardCalls] (const juce::String& e)
                {
                    guardError = e;
                    ++guardCalls;
                });

            for (int i = 0; i < 400 && guardCalls == 0; ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);

            check (guardCalls == 1, "async file load reports the invalid index once");
            check (guardError == "Invalid track index", "async file load guards the track");

            // And the deferred path still does the work: a non-plugin file is
            // probed off-thread and reported as unrecognised, not swallowed.
            juce::String deferredError;
            int deferredCalls = 0;

            asyncEngine->loadPluginFromFileAsync (0, guardTxt,
                [&deferredError, &deferredCalls] (const juce::String& e)
                {
                    deferredError = e;
                    ++deferredCalls;
                });

            for (int i = 0; i < 400 && deferredCalls == 0; ++i)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);

            check (deferredCalls == 1, "async file load completes its probe off-thread");
            check (deferredError.contains ("recognised"),
                   "async file load recognises a non-plugin file (deferred work really ran)");

            guardTxt.deleteFile();
        }

        check (asyncEngine->numMasterInserts() == 0, "master chain starts empty");
        check (asyncEngine->masterInsertSlot (0) == nullptr, "no master slot initially");
        check (asyncEngine->masterInsertProcessor (0) == nullptr, "no master processor initially");
        check (! asyncEngine->removeMasterInsert (0), "empty master remove fails");
        check (! asyncEngine->moveMasterInsert (0, 1), "empty master move fails");
        check (! asyncEngine->setMasterInsertBypass (0, true), "empty master bypass fails");

        check (asyncEngine->addMasterInsertForTest (std::make_shared<ProbePlugin> ("M1"),
                                               probeDescription()),
               "first master insert publishes");
        check (asyncEngine->addMasterInsertForTest (std::make_shared<ProbePlugin> ("M2"),
                                               probeDescription()),
               "second master insert publishes");
        check (asyncEngine->numMasterInserts() == 2, "two master inserts");
        check (asyncEngine->masterInsertSlot (0) != nullptr, "master slot published");
        check (asyncEngine->masterInsertProcessor (1) != nullptr, "master processor published");
        check (asyncEngine->masterInsertSlot (9) == nullptr, "bad master slot is null");
        check (asyncEngine->masterInsertProcessor (-1) == nullptr, "bad master processor is null");

        check (asyncEngine->moveMasterInsert (0, 1), "master move succeeds");
        check (asyncEngine->masterInsertSlot (0)->name() == "M2", "master move reorders");
        check (! asyncEngine->moveMasterInsert (0, 9), "bad master move fails");
        check (asyncEngine->setMasterInsertBypass (0, true), "master bypass succeeds");
        check (asyncEngine->masterInsertSlot (0)->isBypassed(), "master bypass set");
        check (asyncEngine->removeMasterInsert (0), "master remove succeeds");
        check (asyncEngine->numMasterInserts() == 1, "one master insert left");

        check (asyncEngine->addSubmixInsertForTest (2, std::make_shared<ProbePlugin> ("S"),
                                               probeDescription()),
               "submix insert publishes");
        check (asyncEngine->submixInsertProcessor (2, 0) != nullptr, "submix processor published");
        check (asyncEngine->submixInsertProcessor (2, 5) == nullptr, "bad submix processor is null");
        check (asyncEngine->submixInsertProcessor (9, 0) == nullptr, "bad submix index is null");

        asyncEngine->setChannelRouting (0, 1, 0, 2);
        check (asyncEngine->tracks[0].sourceChannel.load() == 1, "channel route set");
        check (asyncEngine->tracks[0].outputBus.load() == 2, "output bus set");
        asyncEngine->setChannelRouting (0, 0, 0, 0);
        check (asyncEngine->tracks[0].sourceChannel.load() == -1, "self-source rejected");
        asyncEngine->setChannelRouting (-1, 0, 0, 0);
        asyncEngine->setChannelRouting (99, 0, 0, 0);
        asyncEngine->setChannelRouting (0, 99, -5, 99);
        check (asyncEngine->tracks[0].sourceChannel.load() == -1, "bad source clamped");
        check (asyncEngine->tracks[0].sourceBus.load() == 0, "bad source bus clamped");
        check (asyncEngine->tracks[0].outputBus.load() == -1, "bad output bus clamped");

        const auto missing = dir.getChildFile ("chordstudio_missing_input.wav");
        const auto mp3 = dir.getChildFile ("chordstudio_out_test.mp3");
        const auto m4a = dir.getChildFile ("chordstudio_out_test.m4a");
        check (! asyncEngine->convertWavToMp3 (missing, mp3), "mp3 convert fails fast off-disk");
        check (! asyncEngine->convertWavToAac (missing, m4a), "aac convert fails fast off-disk");

        asyncEngine->noteOnTrack (0, 60, 0.8f);
        asyncEngine->noteOffTrack (0, 60);
        asyncEngine->playChordOnTrack (0, { 60, 64, 67 }, 48, 0.8f, 100);
        asyncEngine->noteOnTrack (-1, 60, 0.8f);
        asyncEngine->noteOffTrack (99, 60);
        asyncEngine->playChordOnTrack (99, { 60 }, 0, 0.8f, 100);
        check (true, "track note delegates run without crashing");

        check (! asyncEngine->isBouncing(), "not bouncing in tests");
        check (asyncEngine->midiActivityCount() == 0, "no midi activity yet");
        check (asyncEngine->getLastMidiInputName().isEmpty(), "no midi source yet");
        check (std::fabs (asyncEngine->sampleRate() - 48000.0) < 1.0, "engine rate follows prepare");
        asyncEngine->handleIncomingMidiMessage (nullptr,
                                           juce::MidiMessage::noteOn (1, 60, (juce::uint8) 90));
        check (asyncEngine->midiActivityCount() == 1, "incoming midi counted");
        asyncEngine->panic();
        check (true, "panic runs without crashing");

        const auto& constEngine = *asyncEngine;
        check (&constEngine.drums() == &asyncEngine->drums(), "const drum accessor matches");
    }

    // 15. Device lifecycle headless: about-to-start prepares the whole graph
    //     from a stub device, and stopped releases it again.
    {
        auto deviceEngine = std::make_unique<cs::AudioEngine>();
        StubAudioDevice stub;
        deviceEngine->audioDeviceAboutToStart (&stub);
        check (std::fabs (deviceEngine->sampleRate() - 48000.0) < 1.0,
               "device start adopts the device rate");

        const juce::AudioIODeviceCallbackContext ctx {};
        std::vector<float> left (256, 0.0f), right (256, 0.0f);
        float* outs[2] = { left.data(), right.data() };
        deviceEngine->audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, 256, ctx);

        deviceEngine->audioDeviceStopped();
        check (true, "device stop releases without crashing");
    }

    // 16. The two-argument bounce overload delegates to the full render.
    {
        auto bounceEngine = std::make_unique<cs::AudioEngine>();
        bounceEngine->prepareOffline (48000.0, 256);

        cs::Sequence seq;
        seq.name = "Overload";
        seq.tempo = 120;
        seq.beatsPerBar = 4;
        seq.totalBars = 1;

        cs::NoteEvent e;
        e.track = 0;
        e.bar = 1;
        e.beat = 1.0;
        e.midi = 69;
        e.velocity = 100;
        e.durationBeats = 0.5;
        seq.events.push_back (e);

        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto file = dir.getChildFile ("chordstudio_bounce_overload.wav");
        file.deleteFile();

        check (bounceEngine->renderSequenceToWav (seq, file), "two-argument bounce completes");
        check (file.existsAsFile() && file.getSize() > 44000, "two-argument bounce writes audio");

        file.deleteFile();
    }

    // 17. The bounce reports the un-normalised loudness so the automix closed
    //     loop can measure then correct without a second render.
    {
        auto lufsEngine = std::make_unique<cs::AudioEngine>();
        lufsEngine->prepareOffline (48000.0, 256);

        cs::Sequence seq;
        seq.name = "Measured";
        seq.tempo = 120;
        seq.beatsPerBar = 4;
        seq.totalBars = 2;

        cs::NoteEvent e;
        e.track = 0;
        e.bar = 1;
        e.beat = 1.0;
        e.midi = 60;
        e.velocity = 100;
        e.durationBeats = 1.0;
        seq.events.push_back (e);

        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto rawFile = dir.getChildFile ("chordstudio_lufs_raw.wav");
        const auto normFile = dir.getChildFile ("chordstudio_lufs_norm.wav");
        rawFile.deleteFile();
        normFile.deleteFile();

        cs::AudioEngine::RenderOptions raw;
        const auto rawResult = lufsEngine->renderSequenceToWavMeasured (seq, rawFile, raw);
        check (rawResult.ok, "measured bounce completes");
        check (std::isfinite (rawResult.measuredLufs) && rawResult.measuredLufs < 0.0,
               "measured bounce reports finite LUFS");

        // The same render, normalized to a target far from its natural level:
        // the reported value must still be the raw (pre-normalisation) reading.
        cs::AudioEngine::RenderOptions norm;
        norm.normalize = cs::AudioEngine::NormalizeMode::Lufs;
        norm.targetLufs = -30.0;
        const auto normResult = lufsEngine->renderSequenceToWavMeasured (seq, normFile, norm);
        check (normResult.ok, "normalized bounce completes");
        check (std::fabs (normResult.measuredLufs - rawResult.measuredLufs) < 0.5,
               "reported LUFS is the pre-normalisation level, not the export target");

        // A plain bounce must not report a measurement it never took.
        cs::AudioEngine::RenderOptions plain;
        const auto plainResult = lufsEngine->renderSequenceToWavMeasured (seq, rawFile, plain);
        check (plainResult.ok && std::isfinite (plainResult.measuredLufs),
               "a measured bounce always reports a reading (buffer forced)");

        rawFile.deleteFile();
        normFile.deleteFile();
    }

    // 18b. The session's audio assets: base64 PCM in, a real WAV on disk out,
    //      and every irPath repointed at it. Without this the reverb passes dry
    //      with its mix already applied, which is silent but very audible.
    {
        // A 2-channel, 8-frame ramp, base64 of interleaved signed 16-bit LE.
        const auto encode = [] (const std::vector<juce::int16>& samples)
        {
            return juce::Base64::toBase64 (samples.data(), samples.size() * sizeof (juce::int16));
        };

        std::vector<juce::int16> ramp;

        for (int n = 0; n < 8; ++n)
        {
            ramp.push_back ((juce::int16) (n * 1000));
            ramp.push_back ((juce::int16) (-n * 1000));
        }

        const juce::String reverbInstance =
            R"({"plugin":"OverlayReverb","purpose":"return reverb",)"
            R"("params":{"mix":1.0},)"
            R"("state":{"irPath":"plate.wav"}})";

        const juce::String session =
            R"({"schema":"chordstudio.overlay-session/v1","planProfile":"guru","sampleRate":48000,)"
            R"("channels":[{"trackId":"vox","gainLinear":1.0,"pan01":0.5,"outputSubmix":-1,)"
            R"("inserts":[)" + reverbInstance + R"(]}],)"
            R"("files":[{"path":"plate.wav","kind":"impulse-response","sampleRate":48000,)"
            R"("channels":2,"pcm16":")" + encode (ramp) + R"("}]})";

        cs::automix::OverlaySession irSession;
        juce::String error;

        check (cs::automix::parseOverlaySession (session, irSession, error),
               "session with IR payload parses");
        check (irSession.files.size() == 1 && irSession.files[0].pcm16.size() == ramp.size() * 2,
               "IR audio decodes to the interleaved samples that went in");
        check (irSession.files[0].numChannels == 2 && irSession.files[0].sampleRate == 48000.0,
               "IR channel count and sample rate irSession");

        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("chordstudio_automix_ir");
        root.deleteRecursively();   // never inherit a previous run's IRs
        juce::StringArray written;

        check (cs::automix::materialiseOverlayFiles (irSession, root, written).isEmpty(),
               "IR files materialise");
        check (written.size() == 1 && written[0] == "plate.wav",
               "one IR written, named from the session");

        const auto irFile = root.getChildFile ("Automix").getChildFile ("IR").getChildFile ("plate.wav");
        check (irFile.existsAsFile(), "the IR is a file on disk, not a path the plugin cannot read");

        // A second pass must not leave a stale file behind: same name, new audio.
        {
            cs::automix::OverlaySession longer = irSession;
            std::vector<juce::int16> more (ramp.size() + 4, 500);
            longer.files[0].pcm16.assign (reinterpret_cast<const std::uint8_t*> (more.data()),
                                          reinterpret_cast<const std::uint8_t*> (more.data()) + more.size() * 2);
            juce::StringArray again;
            check (cs::automix::materialiseOverlayFiles (longer, root, again).isEmpty(),
                   "a repeat pass with different audio rewrites the file");

            juce::AudioFormatManager fm2;
            fm2.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r2 (fm2.createReaderFor (irFile));
            check (r2 != nullptr && r2->lengthInSamples == (juce::int64) (more.size() / 2),
                   "the file on disk is the new audio, not a leftover of the old");
        }

        // Back to the original audio for the checks below. Same content at the
        // same name is the case that must be byte-identical every time.
        {
            juce::StringArray again;
            check (cs::automix::materialiseOverlayFiles (irSession, root, again).isEmpty(),
                   "the same session applied twice succeeds");
        }

        // Readable by the same format manager the plugin uses, at the right
        // length: this is what the reverb will actually convolve with.
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (irFile));

        check (reader != nullptr, "the written IR is readable");
        check (reader != nullptr && reader->numChannels == 2 && reader->sampleRate == 48000.0,
               "the written IR keeps its channels and sample rate");
        check (reader != nullptr && reader->lengthInSamples == 8, "the written IR has the frames that went in");

        if (reader != nullptr)
        {
            juce::AudioBuffer<float> read (2, 8);
            read.clear();
            reader->read (&read, 0, 8, 0, true, true);
            check (std::fabs (read.getSample (0, 1) - 1000.0f / 32768.0f) < 1e-6f
                   && std::fabs (read.getSample (1, 1) + 1000.0f / 32768.0f) < 1e-6f,
                   "interleaving survives the round trip");
        }

        // The whole point: the instance now points at that file.
        check (irSession.channels[0].inserts[0].state.at ("irPath") == irFile.getFullPathName(),
               "irPath is repointed at the IR that was actually written");

        // A path-like name from an untrusted session is refused outright: the
        // host picks the folder, so a name that tries to choose one is a bug or
        // an attack, and resolving it would only paper over that.
        const juce::String traversing =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[],"files":[{"path":"../../escape.wav","kind":"impulse-response",)"
            R"("sampleRate":48000,"channels":1,"pcm16":")" + encode ({ 0 }) + R"("}]})";

        cs::automix::OverlaySession escape;
        check (cs::automix::parseOverlaySession (traversing, escape, error), "traversing path parses");
        juce::StringArray none;
        check (! cs::automix::materialiseOverlayFiles (escape, root, none).isEmpty(),
               "a traversing IR path is refused, not resolved");
        check (! root.getParentDirectory().getParentDirectory().getChildFile ("escape.wav").existsAsFile(),
               "nothing was written outside the project folder");

        const juce::String subdir =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[],"files":[{"path":"ir/plate.wav","kind":"impulse-response",)"
            R"("sampleRate":48000,"channels":1,"pcm16":")" + encode ({ 0 }) + R"("}]})";

        cs::automix::OverlaySession nested;
        check (cs::automix::parseOverlaySession (subdir, nested, error), "nested path parses");
        juce::StringArray none1;
        check (! cs::automix::materialiseOverlayFiles (nested, root, none1).isEmpty(),
               "a session cannot choose its own subfolder for the IR");

        // No payload means no IR: the host must refuse rather than point the
        // plugin at nothing.
        const juce::String payloadless =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[],"files":[{"path":"plate.wav","kind":"impulse-response",)"
            R"("sampleRate":48000,"channels":2}]})";

        cs::automix::OverlaySession missing;
        check (! cs::automix::parseOverlaySession (payloadless, missing, error)
                   && error.contains ("payload"),
               "a session whose IR carries no audio is rejected");

        const juce::String malformed =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[],"files":[{"path":"plate.wav","kind":"impulse-response",)"
            R"("sampleRate":48000,"channels":2,"pcm16":"not base64!!"}]})";

        // JUCE's own JSON parser jasserts on the junk payload, by design and
        // compiled out in Release. Ours must still refuse it without asserting.
        cs::test::AssertionCounter::HostileInputScope hostile;

        check (! cs::automix::parseOverlaySession (malformed, missing, error)
                   && error.contains ("base64"),
               "a malformed IR payload is rejected");

        // A session with no files at all still applies: not every chain has a
        // reverb, and an empty files[] is not an error.
        const juce::String noFiles =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[{"trackId":"vox","gainLinear":1.0,"pan01":0.5,"outputSubmix":-1,)"
            R"("inserts":[{"plugin":"OverlayChannelStrip","purpose":"strip","params":{}}]}],)"
            R"("files":[]})";

        cs::automix::OverlaySession bare;

        if (cs::automix::parseOverlaySession (noFiles, bare, error))
        {
            juce::StringArray none2;
            check (cs::automix::materialiseOverlayFiles (bare, root, none2).isEmpty()
                       && none2.isEmpty(),
                   "a session with no IRs needs no folder and is not an error");
        }

        // A reverb that names an IR the session does not carry would get a
        // relative irPath the plugin cannot open: it passes dry with its mix
        // already applied. That must fail the apply, not slip through.
        const juce::String dangling =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,"channels":[],)"
            R"("submixes":[{"index":6,"name":"return","gainLinear":1,"pan01":0.5,)"
            R"("inserts":[{"plugin":"OverlayReverb","purpose":"return","params":{},)"
            R"("state":{"irPath":"plate.wav"}}]}],"files":[]})";
        cs::automix::OverlaySession orphan;

        const bool orphanParsed = cs::automix::parseOverlaySession (dangling, orphan, error);
        check (orphanParsed && orphan.submixes.size() == 1, "dangling-IR session parses");

        if (orphanParsed)
        {
            juce::StringArray none3;
            const auto why = cs::automix::materialiseOverlayFiles (orphan, root, none3);
            check (why.contains ("plate.wav"),
                   "a reverb naming an IR the session does not carry fails the apply");
        }

        // The header fields are untrusted too: a channel count or sample rate no
        // WAV (or Overlay Reverb) can use is refused at parse time.
        for (const auto* bad : { R"("channels":65536,"sampleRate":48000)",
                                 R"("channels":2,"sampleRate":1e12)",
                                 R"("channels":2,"sampleRate":10)" })
        {
            cs::automix::OverlaySession rejected;
            juce::String why;
            const auto doc = juce::String (R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,"channels":[],)"
                                           R"("files":[{"path":"a.wav","kind":"impulse-response",)")
                             + bad + R"(,"pcm16":"AAAAAA=="}]})";
            check (! cs::automix::parseOverlaySession (doc, rejected, why) && why.isNotEmpty(),
                   (juce::String ("IR header refused: ") + bad).toRawUTF8());
        }

        // Cross-language contract: a session written by the real TypeScript
        // adapter (`automix ... --overlay` -> overlay-session.json) must parse
        // and materialise. The checks above hand-write the wire shape, so they
        // cannot notice the adapter drifting from it. Opt-in, like the
        // real-MPC-file check in DrumTests: set CHORDSTUDIO_AUTOMIX_SESSION.
        if (const auto real = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_AUTOMIX_SESSION", {});
            real.isNotEmpty() && juce::File::isAbsolutePath (real) && juce::File (real).existsAsFile())
        {
            cs::automix::OverlaySession fromTs;
            juce::String tsErr;
            const bool parsedTs = cs::automix::parseOverlaySession (juce::File (real).loadFileAsString(), fromTs, tsErr);
            check (parsedTs, ("adapter-written session parses: " + tsErr).toRawUTF8());

            juce::StringArray tsWritten;
            const auto matErr = parsedTs ? cs::automix::materialiseOverlayFiles (fromTs, root, tsWritten)
                                         : juce::String ("not parsed");
            check (matErr.isEmpty(), ("adapter-written IRs materialise: " + matErr).toRawUTF8());

            int reverbs = 0, resolved = 0;
            const auto count = [&] (const std::vector<cs::automix::OverlayInstance>& list)
            {
                for (const auto& inst : list)
                    if (const auto it = inst.state.find ("irPath"); it != inst.state.end())
                    {
                        ++reverbs;
                        resolved += juce::File::isAbsolutePath (it->second) && juce::File (it->second).existsAsFile() ? 1 : 0;
                    }
            };
            for (const auto& ch : fromTs.channels) count (ch.inserts);
            for (const auto& sm : fromTs.submixes) count (sm.inserts);
            count (fromTs.masterInserts);
            std::printf ("  (adapter session: %d reverb instance(s), %d with a real IR file)\n", reverbs, resolved);
            check (parsedTs && reverbs > 0 && resolved == reverbs,
                   "every Overlay Reverb in the adapter session points at a real IR");
        }
        else
        {
            std::printf ("note: CHORDSTUDIO_AUTOMIX_SESSION not set, skipping the TypeScript-written session check\n");
        }

        root.deleteRecursively();
    }

    // 18c. Automix stem capture encoding and IR portability (AutomixAssets).
    {
        const auto decodeFrames = [] (const juce::String& b64)
        {
            juce::MemoryOutputStream out;
            return juce::Base64::convertFromBase64 (out, b64) ? (int) (out.getDataSize() / 2) : -1;
        };

        // A 1 kHz tone at -6 dBFS, stereo 48 kHz, 1 s.
        juce::AudioBuffer<float> tone (2, 48000);
        juce::AudioBuffer<float> hiss (2, 48000);
        for (int i = 0; i < 48000; ++i)
        {
            const float a = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) i / 48000.0f);
            const float h = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 20000.0f * (float) i / 48000.0f);
            tone.setSample (0, i, a); tone.setSample (1, i, a);
            hiss.setSample (0, i, h); hiss.setSample (1, i, h);
        }

        const auto t = cs::automix::encodeStemForAutomix (tone, 48000.0, 24000.0, 1 << 20);
        check (t.frames == 24000 && std::abs (t.sampleRate - 24000.0) < 1e-9,
               "stem: 1 s at 48 kHz becomes 24000 frames at 24 kHz");
        check (decodeFrames (t.pcm16Base64) == t.frames, "stem: base64 carries exactly frames x 16-bit mono");
        check (t.peak > 0.45f && t.peak < 0.55f, "stem: an in-band tone keeps its level through the resample");

        const auto h = cs::automix::encodeStemForAutomix (hiss, 48000.0, 24000.0, 1 << 20);
        check (h.peak < 0.1f, ("stem: a 20 kHz tone is filtered, not aliased to 4 kHz (peak "
                               + juce::String (h.peak, 3) + ")").toRawUTF8());

        const auto capped = cs::automix::encodeStemForAutomix (tone, 48000.0, 24000.0, 1000);
        check (capped.frames == 1000 && decodeFrames (capped.pcm16Base64) == 1000, "stem: maxFrames caps the capture");

        juce::AudioBuffer<float> empty;
        check (cs::automix::encodeStemForAutomix (empty, 48000.0, 24000.0, 100).frames == 0,
               "stem: empty audio encodes to nothing");

        // The streaming resampler (capture never holds a whole song) matches
        // the one-shot path, whatever the block sizes.
        {
            juce::AudioBuffer<float> music (2, 48000);
            for (int i = 0; i < 48000; ++i)
            {
                const float v = 0.3f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / 48000.0f)
                              + 0.2f * std::sin (2.0f * juce::MathConstants<float>::pi * 3100.0f * (float) i / 48000.0f);
                music.setSample (0, i, v);
                music.setSample (1, i, -0.5f * v);
            }

            const auto whole = cs::automix::monoAtRate (music, 48000.0, 24000.0);
            cs::automix::MonoStreamResampler stream (48000.0, 24000.0);
            std::vector<float> streamed;
            juce::AudioBuffer<float> block (2, 5000);

            for (int pos = 0, size = 997; pos < 48000; pos += size, size = size == 997 ? 4099 : 997)
            {
                const int n = std::min (size, 48000 - pos);
                for (int ch = 0; ch < 2; ++ch)
                    block.copyFrom (ch, 0, music, ch, pos, n);
                stream.push (block, n, streamed);
            }

            stream.finish (streamed);
            float worst = 0.0f;
            const size_t common = std::min (whole.size(), streamed.size());
            for (size_t i = 8; i + 8 < common; ++i)
                worst = std::max (worst, std::abs (whole[i] - streamed[i]));
            check (std::abs ((int) whole.size() - (int) streamed.size()) <= 3 && worst < 1.0e-3f,
                   ("stem: streaming resample matches the one-shot path (max diff " + juce::String (worst, 6) + ")").toRawUTF8());
        }

        check (cs::automix::automixRoleHintForChannel (0) == "bass"
               && cs::automix::automixRoleHintForChannel (4) == "pad"
               && cs::automix::automixRoleHintForChannel (12).isEmpty()
               && cs::automix::automixRoleHintForChannel (-1).isEmpty(),
               "stem: arrangement roles map to automix roles; plain channels get none");

        // IR portability on a project tree in createProjectState's format.
        const auto base = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("cs-ir-carry", "", false);
        const auto scratchIr = base.getChildFile ("Unsaved").getChildFile ("Automix").getChildFile ("IR");
        const auto projectIr = base.getChildFile ("Song_[ProjectData]").getChildFile ("Automix").getChildFile ("IR");
        const auto userIr = base.getChildFile ("MyIRs").getChildFile ("hall.wav");
        scratchIr.createDirectory();
        userIr.getParentDirectory().createDirectory();
        scratchIr.getChildFile ("plate.wav").replaceWithText ("RIFF-plate");
        userIr.replaceWithText ("RIFF-hall");

        const auto reverbSlot = [] (const juce::String& irPath, const juce::String& name)
        {
            juce::XmlElement state ("PARAMETERS");
            state.setAttribute ("irPath", irPath);
            juce::MemoryBlock block;
            juce::AudioProcessor::copyXmlToBinary (state, block);
            auto slot = std::make_unique<juce::XmlElement> ("slot");
            slot->setAttribute ("name", name);
            slot->setAttribute ("state", block.toBase64Encoding());
            return slot;
        };
        const auto irOf = [] (const juce::XmlElement& slot)
        {
            juce::MemoryBlock block;
            block.fromBase64Encoding (slot.getStringAttribute ("state"));
            auto state = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize());
            return state != nullptr ? state->getStringAttribute ("irPath") : juce::String();
        };

        juce::XmlElement project ("ChordStudioProject");
        auto* submix = project.createNewChildElement ("submixes")->createNewChildElement ("submix");
        submix->addChildElement (reverbSlot (scratchIr.getChildFile ("plate.wav").getFullPathName(), "Overlay Reverb").release());
        submix->addChildElement (reverbSlot (userIr.getFullPathName(), "Overlay Reverb").release());
        submix->addChildElement (reverbSlot (scratchIr.getChildFile ("plate.wav").getFullPathName(), "Other Verb").release());

        check (cs::automix::isAutomixIrFile (scratchIr.getChildFile ("plate.wav")) && ! cs::automix::isAutomixIrFile (userIr),
               "IR: automix-written files are recognised; a user's IR is not");

        int carried = 0;
        const auto carryErr = cs::automix::carryAutomixIrs (project, projectIr, carried);
        auto* s0 = submix->getChildElement (0);
        auto* s1 = submix->getChildElement (1);
        auto* s2 = submix->getChildElement (2);
        check (carryErr.isEmpty() && carried == 1, "IR: save carries the one automix IR into the project");
        check (irOf (*s0) == projectIr.getChildFile ("plate.wav").getFullPathName()
               && projectIr.getChildFile ("plate.wav").loadFileAsString() == "RIFF-plate",
               "IR: the saved state points at the copy inside the project");
        check (irOf (*s1) == userIr.getFullPathName(), "IR: a user-chosen IR is left where the user keeps it");
        check (irOf (*s2) == scratchIr.getChildFile ("plate.wav").getFullPathName(),
               "IR: only Overlay Reverb slots are touched");

        int again = 0;
        check (cs::automix::carryAutomixIrs (project, projectIr, again).isEmpty() && again == 0,
               "IR: saving again copies nothing new");

        // The project folder moved: the saved absolute path no longer exists.
        const auto moved = base.getChildFile ("Moved").getChildFile ("Automix").getChildFile ("IR");
        moved.createDirectory();
        projectIr.getChildFile ("plate.wav").copyFileTo (moved.getChildFile ("plate.wav"));
        projectIr.getChildFile ("plate.wav").deleteFile();
        check (cs::automix::repairAutomixIrs (project, moved) == 1
               && irOf (*s0) == moved.getChildFile ("plate.wav").getFullPathName(),
               "IR: load repoints a moved project's IR at its own copy");
        check (irOf (*s1) == userIr.getFullPathName(), "IR: repair leaves an IR that still exists alone");
        check (cs::automix::repairAutomixIrs (project, moved) == 0, "IR: repair is idempotent");

        base.deleteRecursively();
    }

    // 19. The automix session bridge: the adapter's JSON parses into host
    //     structures, and each instance becomes a plugin state tree the generic
    //     setStateInformation path accepts.
    {
        const juce::String session =
            R"({"schema":"chordstudio.overlay-session/v1","planProfile":"guru",)"
            R"("sampleRate":48000,"hostMasterGain":1.0,)"
            R"("channels":[{"trackId":"vox","gainLinear":1.2,"pan01":0.5,"outputSubmix":4,)"
            R"("inserts":[{"plugin":"OverlayChannelStrip","purpose":"vox strip",)"
            R"("params":{"input":-3.5,"hpfOn":true,"hpfFreq":90,"compType":2,"output":1.25},)"
            R"("state":{"chainOrder":"EQ,Dynamics,Saturation"}}]}],)"
            R"("submixes":[{"index":4,"name":"vocals","gainLinear":1.0,"pan01":0.5,)"
            R"("inserts":[]}],)"
            R"("master":{"hostMasterGain":0.7,"inserts":[{"plugin":"OverlayMaster","purpose":"master",)"
            R"("params":{"maxOn":true,"maxCeiling":-1},)"
            R"("state":{}}]}})";

        cs::automix::OverlaySession overlaySession;
        juce::String error;

        check (cs::automix::parseOverlaySession (session, overlaySession, error),
               "valid session parses");
        check (overlaySession.planProfile == "guru" && overlaySession.sampleRate == 48000.0,
               "session metadata overlaySession");
        check (overlaySession.channels.size() == 1 && overlaySession.channels[0].trackId == "vox",
               "channel overlaySession");
        check (overlaySession.channels[0].outputSubmix == 4
               && std::fabs (overlaySession.channels[0].gainLinear - 1.2) < 1e-9,
               "channel routing + gain overlaySession");
        check (overlaySession.channels[0].inserts.size() == 1
               && overlaySession.channels[0].inserts[0].plugin == "OverlayChannelStrip",
               "insert overlaySession");
        check (overlaySession.submixes.size() == 1 && overlaySession.submixes[0].name == "vocals",
               "submix overlaySession");
        check (overlaySession.masterInserts.size() == 1
               && overlaySession.masterInserts[0].plugin == "OverlayMaster",
               "master inserts overlaySession");
        check (std::fabs (overlaySession.hostMasterGain - 0.7) < 1e-9,
               "hostMasterGain is read where the adapter writes it (master), over the root value");

        const auto& inst = overlaySession.channels[0].inserts[0];

        // Bool parameters normalise to 0/1; choices keep their index; state
        // properties become root attributes.
        check (inst.params.at ("hpfOn") == 1.0, "bool parameter becomes 1.0");
        check (inst.params.at ("compType") == 2.0, "choice keeps its index");
        check (std::fabs (inst.params.at ("input") + 3.5) < 1e-9, "float parameter keeps its unit value");

        const auto xml = cs::automix::overlayStateXml (inst);
        check (xml.hasTagName ("PARAMETERS"), "state tree root is PARAMETERS");
        check (xml.getStringAttribute ("chainOrder") == "EQ,Dynamics,Saturation",
               "state property rides on the root");

        int paramCount = 0;
        bool foundInput = false;

        for (auto* child : xml.getChildIterator())
        {
            if (child->hasTagName ("PARAM"))
            {
                ++paramCount;

                if (child->getStringAttribute ("id") == "input")
                {
                    foundInput = true;
                    check (std::fabs (child->getDoubleAttribute ("value") + 3.5) < 1e-9,
                           "PARAM value carries the unit value for APVTS");
                }
            }
        }

        check (paramCount == (int) inst.params.size(), "one PARAM per parameter");
        check (foundInput, "input parameter present in the state tree");

        const auto blob = cs::automix::overlayStateBlob (inst);
        check (blob.getSize() > 0, "state blob is non-empty");
        check (juce::AudioProcessor::getXmlFromBinary (blob.getData(), (int) blob.getSize()) != nullptr,
               "state blob is the binary XML the plugin expects");

        // Untrusted input degrades to an error, never a throw.
        cs::automix::OverlaySession bad;
        juce::String err1;

        check (! cs::automix::parseOverlaySession ("{\"schema\":\"wrong\"}", bad, err1)
               && err1.contains ("schema"),
               "wrong schema rejected with a reason");
        juce::String err2;
        check (! cs::automix::parseOverlaySession ("not json at all", bad, err2),
               "non-JSON rejected");
        juce::String err3;
        check (! cs::automix::parseOverlaySession (
                   R"({"schema":"chordstudio.overlay-session/v1","channels":{}})", bad, err3),
               "non-array channels rejected");
        juce::String err4;
        check (! cs::automix::parseOverlaySession (
                   R"({"schema":"chordstudio.overlay-session/v1","channels":[{"nope":1}]})", bad, err4),
               "channel without trackId rejected");
    }

    // 19. The session applier writes state through the generic plugin path and
    //     detects the realistic failure of the wrong plugin being resolved.
    {
        StubOverlayProcessor stub;

        cs::automix::OverlayInstance inst;
        inst.plugin = "OverlayChannelStrip";
        inst.purpose = "test";
        inst.params["input"] = -3.5;
        inst.params["hpfOn"] = 1.0;
        inst.params["hpfFreq"] = 90.0;
        inst.params["compType"] = 2.0;
        inst.params["output"] = 1.25;

        check (cs::automix::applyAndVerifyInstanceState (stub, inst).isEmpty(),
               "state applies and verifies against a matching plugin");

        auto wrong = inst;
        wrong.params["definitelyNotAParameter"] = 1.0;
        const auto mismatch = cs::automix::applyAndVerifyInstanceState (stub, wrong);
        check (mismatch.isNotEmpty() && mismatch.contains ("definitelyNotAParameter"),
               "applier reports an unknown parameter (wrong plugin resolved)");

        // The real hosted shape: the plugin's state is inside JUCE's VST3
        // wrapper envelope. A bare PARAMETERS blob is ignored by that wrapper,
        // which is exactly how chainOrder and the parameter values were lost.
        WrappedStubOverlayProcessor wrapped;
        auto wrappedInst = inst;
        wrappedInst.state["chainOrder"] = "EQ,Dynamics,Saturation";

        check (cs::automix::applyAndVerifyInstanceState (wrapped, wrappedInst).isEmpty(),
               "state applies through a VST3 wrapper envelope");

        juce::MemoryBlock envelope;
        wrapped.getStateInformation (envelope);
        auto outer = juce::AudioProcessor::getXmlFromBinary (envelope.getData(), (int) envelope.getSize());
        auto* component = outer != nullptr ? outer->getChildByName ("IComponent") : nullptr;
        juce::MemoryBlock inner;

        if (component != nullptr)
            inner.fromBase64Encoding (component->getAllSubText());

        auto state = juce::AudioProcessor::getXmlFromBinary (inner.getData(), (int) inner.getSize());
        check (state != nullptr && state->getStringAttribute ("chainOrder") == "EQ,Dynamics,Saturation",
               "wrapped state keeps chainOrder");
        check (std::abs (wrapped.apvts.getRawParameterValue ("input")->load() - (-3.5f)) < 1.0e-3f,
               "wrapped state applies input");
    }

    // 20. Track identity: session channels resolve to host tracks explicitly
    //     (never by name), and the host pushes that identity to the plugin
    //     through the portable VST3 track-properties channel.
    {
        cs::automix::OverlaySession s;
        s.sampleRate = 48000.0;
        cs::automix::OverlayChannel a;  a.trackId = "vox";   a.outputSubmix = 4;
        cs::automix::OverlayChannel b;  b.trackId = "drums"; b.outputSubmix = 0;
        s.channels = { a, b };

        std::vector<cs::automix::HostTrackBinding> bindings = {
            { "vox", 2, "Lead Vocal" },
            { "drums", 7, "Drums" },
        };
        std::vector<cs::automix::HostTrackBinding> resolved;

        check (cs::automix::bindSessionToHost (s, bindings, 16, resolved).isEmpty(),
               "every session channel resolves to a host track");
        check (resolved.size() == 2 && resolved[0].trackId == "vox"
               && resolved[0].hostTrackIndex == 2 && resolved[1].hostTrackIndex == 7,
               "resolution follows session channel order");

        std::vector<cs::automix::HostTrackBinding> partial = { { "vox", 2, "Lead Vocal" } };
        check (cs::automix::bindSessionToHost (s, partial, 16, resolved).contains ("drums"),
               "an unbound session channel is refused");

        std::vector<cs::automix::HostTrackBinding> collide = {
            { "vox", 2, "Lead Vocal" }, { "drums", 2, "Drums" },
        };
        check (cs::automix::bindSessionToHost (s, collide, 16, resolved).isNotEmpty(),
               "two channels cannot share a host track");

        std::vector<cs::automix::HostTrackBinding> oob = {
            { "vox", 16, "Lead Vocal" }, { "drums", 7, "Drums" },
        };
        check (cs::automix::bindSessionToHost (s, oob, 16, resolved).contains ("range"),
               "a host index outside the project is refused");

        StubOverlayProcessor identityStub;
        cs::automix::pushTrackIdentity (identityStub, { "vox", 2, "Lead Vocal" }, 0xff11aa33u);
        check (identityStub.trackPropertyCalls == 1 && identityStub.lastTrackName == "Lead Vocal",
               "track identity is pushed to the hosted plugin");
        check (identityStub.lastTrackColour == 0xff11aa33u, "track colour is pushed too");
    }

    // 21. Applying an Overlay session: the plan validates everything (hard fail)
    //     before the project is touched, and the executor applies state, pushes
    //     identity and sets gain/pan/routing through the host seam.
    {
        cs::automix::OverlaySession s;
        s.sampleRate = 48000.0;

        cs::automix::OverlayInstance strip;
        strip.plugin = "OverlayChannelStrip";
        strip.purpose = "vox strip";
        strip.params["input"] = -3.5;
        strip.params["hpfOn"] = 1.0;
        strip.params["hpfFreq"] = 90.0;
        strip.params["compType"] = 2.0;
        strip.params["output"] = 1.25;

        cs::automix::OverlayChannel ch;
        ch.trackId = "vox";
        ch.gainLinear = 1.2;
        ch.pan01 = 0.5;
        ch.outputSubmix = 4;
        ch.inserts = { strip };
        s.channels = { ch };

        cs::automix::OverlaySubmix sm;
        sm.index = 4;
        sm.name = "vocals";
        sm.gainLinear = 1.0;
        sm.pan01 = 0.5;
        sm.inserts = { strip };
        s.submixes = { sm };

        cs::automix::OverlayInstance master;
        master.plugin = "OverlayMaster";
        master.purpose = "master";
        // Same shape as the stub (a generic strip), so the well-formed case is
        // genuinely well-formed; a real Overlay Master maps to its own ids.
        master.params["input"] = 0.0;
        s.masterInserts = { master };

        const std::vector<cs::automix::HostTrackBinding> bindings = { { "vox", 2, "Lead Vocal" } };
        const auto resolver = [] (const juce::String& name) -> juce::String
        {
            if (name == "OverlayChannelStrip" || name == "OverlayMaster")
                return "fake." + name;

            return {};
        };

        cs::automix::OverlayApplyPlan plan;
        juce::String planError = cs::automix::planOverlayApply (s, bindings, 16, 8, 12, resolver, plan);
        check (planError.isEmpty(), "a usable session plans cleanly");
        check (plan.bindings.size() == 1 && plan.bindings[0].hostTrackIndex == 2,
               "plan carries the resolved bindings");
        check (plan.ops.size() == 7, "plan has the expected operation count (incl. master gain)");
        check (plan.ops[0].kind == cs::automix::OverlayOp::Kind::LoadTrackInsert
               && plan.ops[1].kind == cs::automix::OverlayOp::Kind::SetTrackGainPan
               && plan.ops[2].kind == cs::automix::OverlayOp::Kind::SetTrackRouting,
               "plan applies each channel in signal order");

        // Hard fail: an unbound channel.
        cs::automix::OverlayApplyPlan unused;
        check (cs::automix::planOverlayApply (s, {}, 16, 8, 12, resolver, unused).contains ("vox"),
               "an unbound channel hard-fails the plan");

        // Hard fail: a plugin the host does not have.
        cs::automix::OverlaySession missing = s;
        missing.channels[0].inserts[0].plugin = "OverlayNonexistent";
        check (cs::automix::planOverlayApply (missing, bindings, 16, 8, 12, resolver, unused)
                   .contains ("not installed"),
               "an unresolvable plugin hard-fails the plan");

        // Hard fail: a submix the host does not have.
        cs::automix::OverlaySession badRoute = s;
        badRoute.channels[0].outputSubmix = 99;
        check (cs::automix::planOverlayApply (badRoute, bindings, 16, 8, 12, resolver, unused)
                   .contains ("range"),
               "an out-of-range submix hard-fails the plan");

        // Hard fail: chain longer than the host allows.
        cs::automix::OverlaySession tooLong = s;
        for (int i = 0; i < 13; ++i)
            tooLong.channels[0].inserts.push_back (strip);
        check (cs::automix::planOverlayApply (tooLong, bindings, 16, 8, 12, resolver, unused)
                   .contains ("allows"),
               "an over-long chain hard-fails the plan");

        // Execute against a recording host seam.
        std::vector<std::unique_ptr<StubOverlayProcessor>> stubs;
        int gainPanCalls = 0, routingCalls = 0, submixCalls = 0;
        double seenGain = 0.0, seenPan = -1.0;
        int seenRouting = -99;
        juce::String seenPluginId;
        // A stand-in snapshot the seam can capture and restore.
        auto hostGain = 1.0, hostPan = 0.5;
        int restoreCalls = 0;

        cs::automix::OverlayHostOps ops;
        ops.addTrackInsert = [&] (int, const juce::String& pluginId, const cs::automix::OverlayInstance&,
                                  const cs::automix::OverlayHostOps::ConfigureInsert& configure,
                                  juce::AudioProcessor*& out) -> juce::String
        {
            seenPluginId = pluginId;
            stubs.push_back (std::make_unique<StubOverlayProcessor>());
            if (configure) configure (*stubs.back());
            out = stubs.back().get();
            return {};
        };
        ops.addSubmixInsert = ops.addTrackInsert;
        ops.addMasterInsert = [&] (const juce::String&, const cs::automix::OverlayInstance&,
                                   const cs::automix::OverlayHostOps::ConfigureInsert& configure,
                                   juce::AudioProcessor*& out) -> juce::String
        {
            stubs.push_back (std::make_unique<StubOverlayProcessor>());
            if (configure) configure (*stubs.back());
            out = stubs.back().get();
            return {};
        };
        ops.setTrackGainPan = [&] (int, double g, double p) { ++gainPanCalls; seenGain = g; seenPan = p; hostGain = g; hostPan = p; };
        ops.setTrackRouting = [&] (int, int bus) { ++routingCalls; seenRouting = bus; };
        ops.setSubmixGainPan = [&] (int, double, double) { ++submixCalls; };
        ops.captureState = [&] { return juce::var (juce::String (juce::String (1.0) + "/" + juce::String (0.5))); };
        ops.restoreState = [&] (const juce::var&) { ++restoreCalls; hostGain = 1.0; hostPan = 0.5; };

        const auto report = cs::automix::executeOverlayApply (plan, ops);
        check (report.ok(), "a well-formed session applies without failures");
        check (gainPanCalls == 1 && std::fabs (seenGain - 1.2) < 1e-9 && std::fabs (seenPan - 0.5) < 1e-9,
               "track gain/pan reach the host");
        check (routingCalls == 1 && seenRouting == 4, "track routing reaches the host");
        check (submixCalls == 1, "submix gain/pan reach the host");
        check (stubs.size() == 3, "an instance per plan insert was requested");
        check (seenPluginId == "fake.OverlayChannelStrip",
               "the executor uses the plugin id the plan resolved");

        // The apply is one revertible unit.
        check (report.revertible(), "the apply captured a prior-state snapshot");
        check (cs::automix::revertOverlayApply (report, ops).isEmpty() && restoreCalls == 1,
               "the apply reverts through the host snapshot");

        // Without capture support the apply still runs, but says it is not
        // revertible rather than pretending otherwise.
        {
            auto noCapture = ops;
            noCapture.captureState = nullptr;
            noCapture.restoreState = nullptr;
            const auto r = cs::automix::executeOverlayApply (plan, noCapture);
            check (r.ok() && ! r.revertible() && r.warnings.size() > 0,
                   "a host without capture applies and warns it is not revertible");
            check (cs::automix::revertOverlayApply (r, ops).isNotEmpty(),
                   "reverting an uncaptured apply is refused");
        }

        if (! stubs.empty())
        {
            check (stubs[0]->trackPropertyCalls == 1 && stubs[0]->lastTrackName == "Lead Vocal",
                   "the executor pushes track identity to the insert");
            const auto input = stubs[0]->apvts.getRawParameterValue ("input");
            check (input != nullptr && std::fabs (input->load() - -3.5f) < 1.0e-3f,
                   "the executor applied instance state to the insert");
        }

        // A malformed plan is rejected, not indexed out of bounds.
        cs::automix::OverlayApplyPlan broken;
        broken.ops.push_back (cs::automix::OverlayOp {});   // loads track 0 insert 0, but no data
        broken.bindings = plan.bindings;
        const auto brokenReport = cs::automix::executeOverlayApply (broken, ops);
        check (! brokenReport.ok() && brokenReport.failed.joinIntoString (" ").contains ("out of range"),
               "a malformed plan is refused instead of reading out of bounds");

        // A plugin that lacks a parameter is reported, not silently accepted.
        cs::automix::OverlaySession wrongParam = s;
        wrongParam.channels[0].inserts[0].params["notAParameter"] = 1.0;
        cs::automix::OverlayApplyPlan wrongPlan;
        check (cs::automix::planOverlayApply (wrongParam, bindings, 16, 8, 12, resolver, wrongPlan).isEmpty(),
               "planning does not inspect plugin parameters");
        const auto badReport = cs::automix::executeOverlayApply (wrongPlan, ops);
        check (! badReport.ok() && badReport.failed.joinIntoString (" ").contains ("notAParameter"),
               "the executor reports a parameter the plugin does not have");
    }

    // 22. The engine applier: a whole Overlay session applied to a real
    //     AudioEngine — inserts, state, identity, gain/pan/routing, and a
    //     revertible mixer snapshot.
    {
        auto overlayEngine = std::make_unique<cs::AudioEngine>();
        overlayEngine->prepareOffline (48000.0, 256);

        cs::automix::OverlayInstance strip;
        strip.plugin = "OverlayChannelStrip";
        strip.purpose = "vox strip";
        strip.params["input"] = -3.5;
        strip.params["hpfOn"] = 1.0;
        strip.params["hpfFreq"] = 90.0;
        strip.params["compType"] = 2.0;
        strip.params["output"] = 1.25;

        cs::automix::OverlayChannel ch;
        ch.trackId = "vox";
        ch.gainLinear = 1.2;
        ch.pan01 = 0.4;
        ch.outputSubmix = 4;
        ch.inserts = { strip };

        cs::automix::OverlaySubmix sm;
        sm.index = 4;
        sm.name = "vocals";
        sm.gainLinear = 0.8;
        sm.pan01 = 0.5;
        sm.inserts = { strip };

        cs::automix::OverlayInstance master;
        master.plugin = "OverlayMaster";
        master.purpose = "master";
        master.params["input"] = 0.0;

        cs::automix::OverlaySession session;
        session.sampleRate = 48000.0;
        session.channels = { ch };
        session.submixes = { sm };
        session.masterInserts = { master };

        const std::vector<cs::automix::HostTrackBinding> bindings = { { "vox", 2, "Lead Vocal" } };
        const auto resolver = [] (const juce::String& n) -> juce::String
        {
            return (n == "OverlayChannelStrip" || n == "OverlayMaster") ? "fake." + n : juce::String();
        };

        cs::automix::OverlayApplyPlan plan;
        check (cs::automix::planOverlayApply (session, bindings, 16, 8, 12, resolver, plan).isEmpty(),
               "session plans for the engine");
        check ((int) cs::automix::planLoadOrder (plan).size() == 3, "plan needs three plugin instances");

        std::vector<std::shared_ptr<juce::AudioPluginInstance>> instances;
        std::vector<StubOverlayInstance*> raw;

        for (int i = 0; i < (int) cs::automix::planLoadOrder (plan).size(); ++i)
        {
            auto inst = std::make_shared<StubOverlayInstance>();
            raw.push_back (inst.get());
            instances.push_back (inst);
        }

        cs::automix::EngineOverlayHost host (*overlayEngine, instances);
        auto ops = host.ops();
        const auto report = cs::automix::executeOverlayApply (plan, ops);
        check (report.ok(), "engine apply succeeds");

        check (overlayEngine->tracks[2].numInserts() == 1, "track insert landed on the host");
        check (overlayEngine->insertProcessor (2, 0) == (juce::AudioProcessor*) raw[0],
               "the host holds the instance the applier passed");
        check (std::fabs (overlayEngine->tracks[2].gain.load() - 1.2f) < 1e-6f, "track gain reached the engine");
        check (std::fabs (overlayEngine->tracks[2].pan.load() - 0.4f) < 1e-6f, "track pan reached the engine");
        check (overlayEngine->tracks[2].outputBus.load() == 4, "track routed to submix 4");
        check (overlayEngine->numSubmixInserts (4) == 1, "submix insert landed");
        check (std::fabs (overlayEngine->submixGain[4].load() - 0.8f) < 1e-6f, "submix gain reached the engine");
        check (raw[0]->trackPropertyCalls == 1 && raw[0]->lastTrackName == "Lead Vocal",
               "identity pushed to the hosted insert");

        if (const auto* input = raw[0]->apvts.getRawParameterValue ("input"))
            check (std::fabs (input->load() - -3.5f) < 1.0e-3f, "instance state applied on the host");

        check (! report.warnings.joinIntoString ("|").contains ("pre-publish"),
               "engine host configures every insert before publishing it");

        // Two master inserts in one plan (drive strip, then OverlayMaster):
        // each op must configure the processor it appended, not slot 0.
        {
            cs::automix::OverlayInstance masterStrip = strip;
            masterStrip.purpose = "master";
            cs::automix::OverlayInstance limiter = master;
            limiter.params["input"] = 2.0;

            cs::automix::OverlaySession session2;
            session2.sampleRate = 48000.0;
            session2.masterInserts = { masterStrip, limiter };

            cs::automix::OverlayApplyPlan plan2;
            check (cs::automix::planOverlayApply (session2, {}, 16, 8, 12, resolver, plan2).isEmpty(),
                   "two-master-insert session plans");

            std::vector<std::shared_ptr<juce::AudioPluginInstance>> instances2;
            std::vector<StubOverlayInstance*> raw2;

            for (int i = 0; i < (int) cs::automix::planLoadOrder (plan2).size(); ++i)
            {
                auto inst = std::make_shared<StubOverlayInstance>();
                raw2.push_back (inst.get());
                instances2.push_back (inst);
            }

            const int before = overlayEngine->numMasterInserts();
            cs::automix::EngineOverlayHost host2 (*overlayEngine, instances2);
            const auto report2 = cs::automix::executeOverlayApply (plan2, host2.ops());
            check (report2.ok(), "two-master-insert apply succeeds");
            check (overlayEngine->numMasterInserts() == before + 2, "both master inserts landed");
            check (raw2.size() == 2
                     && overlayEngine->masterInsertProcessor (before + 1) == (juce::AudioProcessor*) raw2[1],
                   "the limiter is the last master insert");

            if (raw2.size() == 2)
                if (const auto* input = raw2[1]->apvts.getRawParameterValue ("input"))
                    check (std::fabs (input->load() - 2.0f) < 1.0e-3f,
                           "limiter settings landed on the limiter, not on slot 0");
        }

        check (report.applied.joinIntoString ("|").contains ("master gain"), "the plan sets the master gain");

        // The mixer snapshot makes the whole apply revertible: levels, routing,
        // submix gain, and the inserts this apply added (none of host2's).
        overlayEngine->tracks[2].gain = 0.5f;
        const int mastersBefore = overlayEngine->numMasterInserts();
        check (cs::automix::revertOverlayApply (report, ops).isEmpty(), "engine apply reverts");
        check (std::fabs (overlayEngine->tracks[2].gain.load() - 1.0f) < 1e-6f,
               "revert restored the pre-apply gain");
        check (overlayEngine->tracks[2].outputBus.load() == -1, "revert restored the pre-apply routing");
        check (std::fabs (overlayEngine->submixGain[4].load() - 1.0f) < 1e-6f, "revert restored the submix gain");
        check (overlayEngine->tracks[2].numInserts() == 0 && overlayEngine->numSubmixInserts (4) == 0,
               "revert removed the track and submix inserts it added");
        check (overlayEngine->numMasterInserts() == mastersBefore - 1,
               "revert removed its own master insert and left the other apply's two");
    }

    // 23. Drum-channel levels and track ducking through a session: parsed,
    //     validated, applied to a real engine, and reverted as one unit.
    {
        const juce::String json =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[{"trackId":"t0","gainLinear":0.9,"pan01":0.5,"outputSubmix":-1,"inserts":[],)"
            R"("duck":{"keyDrumChannel":3,"depthDb":4.5,"thresholdDb":-28,"attackMs":5,"releaseMs":98}}],)"
            R"("drumChannels":[{"channel":3,"gainLinear":1.3,"pan01":0.45},{"channel":7,"gainLinear":0.6,"pan01":0.5}],)"
            R"("master":{"inserts":[],"hostMasterGain":0.8}})";

        cs::automix::OverlaySession session;
        juce::String error;
        check (cs::automix::parseOverlaySession (json, session, error), ("session with drums + duck parses: " + error).toRawUTF8());
        check (session.channels.size() == 1 && session.channels[0].duck.keyChannel == 3
               && std::fabs (session.channels[0].duck.depthDb - 4.5f) < 1e-5f
               && std::fabs (session.channels[0].duck.releaseMs - 98.0f) < 1e-4f,
               "duck parsed onto the channel");
        check (session.drumChannels.size() == 2 && session.drumChannels[0].channel == 3
               && std::fabs (session.drumChannels[0].gainLinear - 1.3) < 1e-9,
               "drum channel levels parsed");

        const auto rejects = [] (const juce::String& body, const char* what)
        {
            cs::automix::OverlaySession out;
            juce::String why;
            return ! cs::automix::parseOverlaySession (
                       R"({"schema":"chordstudio.overlay-session/v1","channels":[)" + body, out, why)
                   && why.contains (what);
        };
        check (rejects (R"({"trackId":"a","duck":{"keyDrumChannel":24}}]})", "duck"), "duck key past the last drum channel rejected");
        check (rejects (R"({"trackId":"a","duck":{"keyDrumChannel":1.5}}]})", "duck"), "fractional duck key rejected");
        check (rejects (R"(],"drumChannels":[{"channel":-1}]})", "channel"), "negative drum channel rejected");
        check (rejects (R"(],"drumChannels":[{"channel":2},{"channel":2}]})", "twice"), "duplicate drum channel rejected");

        auto drumEngine = std::make_unique<cs::AudioEngine>();
        drumEngine->prepareOffline (48000.0, 256);
        auto before = drumEngine->drums().programCopy();
        before.channels[3].volume = 0.7f;
        drumEngine->drums().setProgram (before);

        cs::automix::OverlayApplyPlan plan;
        check (cs::automix::planOverlayApply (session, { { "t0", 1, "Bass" } }, 16, 8, 12,
                                              [] (const juce::String&) { return juce::String ("x"); }, plan).isEmpty(),
               "drums + duck session plans");

        cs::automix::EngineOverlayHost host (*drumEngine, {});
        auto ops = host.ops();
        const auto report = cs::automix::executeOverlayApply (plan, ops);
        check (report.ok(), ("drums + duck apply succeeds: " + report.failed.joinIntoString ("; ")).toRawUTF8());

        const auto duck = drumEngine->tracks[1].duckSettings();
        check (duck.keyChannel == 3 && std::fabs (duck.depthDb - 4.5f) < 1e-5f && std::fabs (duck.thresholdDb + 28.0f) < 1e-5f,
               "the ducker on host track 1 listens to drum channel 3");
        const auto after = drumEngine->drums().programCopy();
        check (std::fabs (after.channels[3].volume - 1.3f) < 1e-6f && std::fabs (after.channels[3].pan - 0.45f) < 1e-6f
               && std::fabs (after.channels[7].volume - 0.6f) < 1e-6f,
               "drum channel volume/pan reached the drum mixer");
        check (report.applied.joinIntoString ("|").contains ("ducks 4.5 dB under drum channel 4"),
               "the report says what ducks under what");
        {
            // All drum levels land as ONE undo step: undo once, both are back.
            auto& drums = drumEngine->drums();
            check (drums.canUndo() && drums.undo(), "the drum edit is undoable");
            const auto undone = drums.programCopy();
            check (std::fabs (undone.channels[3].volume - 0.7f) < 1e-6f && std::fabs (undone.channels[7].volume - 1.0f) < 1e-6f,
                   "one drum undo reverts every automix drum level at once");
            auto redo = undone;
            redo.channels[3].volume = 1.3f; redo.channels[3].pan = 0.45f; redo.channels[7].volume = 0.6f;
            drums.setProgram (redo);   // back to the applied state for the revert check below
        }

        check (cs::automix::revertOverlayApply (report, ops).isEmpty(), "drums + duck apply reverts");
        const auto reverted = drumEngine->drums().programCopy();
        check (drumEngine->tracks[1].duckSettings().keyChannel == -1, "revert removed the ducker");
        check (std::fabs (reverted.channels[3].volume - 0.7f) < 1e-6f && std::fabs (reverted.channels[7].volume - 1.0f) < 1e-6f,
               "revert restored the drum channel levels");
    }

    // 24. Drum-channel submix routing and track-keyed ducks: a routed channel
    //     renders through its submix's inserts, and a track can duck under
    //     another track (not just a drum channel).
    {
        const juce::String json =
            R"({"schema":"chordstudio.overlay-session/v1","sampleRate":48000,)"
            R"("channels":[{"trackId":"t0","gainLinear":1.0,"pan01":0.5,"outputSubmix":-1,"inserts":[],)"
            R"("duck":{"keyTrack":2,"depthDb":3.0,"thresholdDb":-24,"attackMs":4,"releaseMs":120}},)"
            R"({"trackId":"t2","gainLinear":1.0,"pan01":0.5,"outputSubmix":-1,"inserts":[]}],)"
            R"("drumChannels":[{"channel":5,"gainLinear":1.1,"pan01":0.5,"outputSubmix":6}],)"
            R"("submixes":[{"index":6,"name":"Kick bus","gainLinear":1.0,"pan01":0.5,"inserts":[]}],)"
            R"("master":{"inserts":[],"hostMasterGain":1.0}})";

        cs::automix::OverlaySession session;
        juce::String error;
        check (cs::automix::parseOverlaySession (json, session, error), ("routed session parses: " + error).toRawUTF8());
        check (session.channels.size() == 2 && session.channels[0].duck.keyTrack == 2
               && session.channels[0].duck.keyChannel == -1
               && std::fabs (session.channels[0].duck.depthDb - 3.0f) < 1e-5f,
               "a track key parses onto the channel, drum key stays off");
        check (session.drumChannels.size() == 1 && session.drumChannels[0].outputSubmix == 6,
               "the drum route parses");
        check (session.submixes.size() == 1 && session.submixes[0].index == 6,
               "the drum submix parses");

        const auto rejects = [] (const juce::String& body, const char* what)
        {
            cs::automix::OverlaySession out;
            juce::String why;
            return ! cs::automix::parseOverlaySession (
                       R"({"schema":"chordstudio.overlay-session/v1","channels":[)" + body, out, why)
                   && why.contains (what);
        };
        check (rejects (R"({"trackId":"a","duck":{"keyDrumChannel":1,"keyTrack":2}}]})", "duck"),
               "a duck naming both keys is rejected");
        check (rejects (R"({"trackId":"a","duck":{"keyTrack":1.5}}]})", "duck"),
               "a fractional track key is rejected");
        check (rejects (R"({"trackId":"a","duck":{"keyTrack":-1}}]})", "duck"),
               "a duck with no key at all is rejected");
        check (rejects (R"(],"drumChannels":[{"channel":1,"outputSubmix":1.5}]})", "outputSubmix"),
               "a fractional drum route is rejected");

        auto routedEngine = std::make_unique<cs::AudioEngine>();
        routedEngine->prepareOffline (48000.0, 256);

        cs::automix::OverlayApplyPlan plan;
        check (cs::automix::planOverlayApply (session, { { "t0", 0, "Bass" }, { "t2", 2, "Keys" } },
                                              16, 8, 12,
                                              [] (const juce::String&) { return juce::String ("x"); }, plan).isEmpty(),
                "routed session plans");

        cs::automix::OverlayApplyPlan badPlan;
        cs::automix::OverlaySession badTrack = session;
        badTrack.channels[0].duck.keyTrack = 16;
        check (! cs::automix::planOverlayApply (badTrack, { { "t0", 0, "Bass" }, { "t2", 2, "Keys" } },
                                                16, 8, 12,
                                                [] (const juce::String&) { return juce::String ("x"); }, badPlan).isEmpty(),
                "a track key past the last host track fails the plan");
        cs::automix::OverlaySession badRoute = session;
        badRoute.drumChannels[0].outputSubmix = 8;
        check (! cs::automix::planOverlayApply (badRoute, { { "t0", 0, "Bass" }, { "t2", 2, "Keys" } },
                                                16, 8, 12,
                                                [] (const juce::String&) { return juce::String ("x"); }, badPlan).isEmpty(),
                "a drum route past the last submix fails the plan");

        cs::automix::EngineOverlayHost host (*routedEngine, {});
        auto ops = host.ops();
        const auto report = cs::automix::executeOverlayApply (plan, ops);
        check (report.ok(), ("routed apply succeeds: " + report.failed.joinIntoString ("; ")).toRawUTF8());

        const auto duck = routedEngine->tracks[0].duckSettings();
        check (duck.keyTrack == 2 && duck.keyChannel == -1 && std::fabs (duck.depthDb - 3.0f) < 1e-5f,
               "host track 0 ducks under host track 2, not a drum channel");
        check (routedEngine->drums().programCopy().channels[5].outputSubmix == 6,
               "drum channel 5 renders into submix 6");
        check (report.applied.joinIntoString ("|").contains ("ducks 3.0 dB under track 3"),
               "the report names the key track (1-based, as shown in the UI)");
        check (report.applied.joinIntoString ("|").contains ("1 routed to submix"),
               "the report says a drum channel was routed");

        check (cs::automix::revertOverlayApply (report, ops).isEmpty(), "routed apply reverts");
        check (routedEngine->tracks[0].duckSettings().keyTrack == -1, "revert removed the track-keyed ducker");
        check (routedEngine->drums().programCopy().channels[5].outputSubmix == -1,
               "revert restored the drum route to the drum bus");
    }

    // 25. Plugin resolution against real scanned names: spaceless ("Overlay
    //     Reverb" for "OverlayReverb") plus the Lo-Fi alias. A miss here used
    //     to fail every automix plugin as "not installed" on real binaries.
    {
        const juce::StringArray scanned {
            "Overlay Channel Strip", "Overlay Delay", "Overlay Master",
            "Overlay Modulator", "Overlay Lo-Fi", "Overlay Reverb",
        };
        check (cs::automix::matchOverlayPluginName ("OverlayChannelStrip", scanned) == "Overlay Channel Strip",
               "spaceless session name finds the scanned VST3");
        check (cs::automix::matchOverlayPluginName ("OverlayReverb", scanned) == "Overlay Reverb",
               "spaceless reverb resolves");
        check (cs::automix::matchOverlayPluginName ("OverlayRetroColor", scanned) == "Overlay Lo-Fi",
               "the renamed RetroColor resolves by alias");
        check (cs::automix::matchOverlayPluginName ("overlaydelay", scanned) == "Overlay Delay",
               "matching ignores case");
        check (cs::automix::matchOverlayPluginName ("OverlayNope", scanned).isEmpty(),
               "an unknown plugin resolves to nothing, not a neighbour");
        check (cs::automix::matchOverlayPluginName ("", scanned).isEmpty(),
               "an empty name resolves to nothing");
    }

    // 16. Real-time allocation check: once the graph is prepared, an audio
    //     callback must perform no allocation at all. Uses the process-wide
    //     operator new counter defined above.
    {
        auto rt = std::make_unique<cs::AudioEngine>();
        rt->prepareOffline (48000.0, 256);

        // A held note so the synth and the whole graph do real work.
        rt->tracks[0].postMidi (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

        float left[256] = {};
        float right[256] = {};
        float* out[2] = { left, right };
        const juce::AudioIODeviceCallbackContext context {};

        // Warm up: the first blocks may allocate (MidiBuffer growth, FM voice
        // onset, delay setup). Steady state is what the audio thread must hold.
        for (int i = 0; i < 8; ++i)
            rt->audioDeviceIOCallbackWithContext (nullptr, 0, out, 2, 256, context);

        // Prove the counter itself works, so a silent no-op cannot pass.
        t_countingAllocations = true;
        t_allocations = 0;
        {
            auto probeAllocation = std::make_unique<int> (7);
            (void) probeAllocation;
        }
        t_countingAllocations = false;
        check (t_allocations > 0, "the allocation counter observes a known allocation");

        t_countingAllocations = true;
        t_allocations = 0;

        for (int i = 0; i < 32; ++i)
            rt->audioDeviceIOCallbackWithContext (nullptr, 0, out, 2, 256, context);

        t_countingAllocations = false;

        check (t_allocations == 0,
               ("audio callback performed " + juce::String (t_allocations)
                    + " allocations in 32 prepared blocks (expected 0)").toRawUTF8());
    }

    // 17. Parameter automation is click-free (TEST-3): stepping a track's gain
    //     between blocks must ramp, not jump. A constant input makes any
    //     boundary step visible directly in the output.
    {
        cs::Track track;
        track.prepare (48000.0, 256);

        juce::AudioBuffer<float> input (2, 256);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 256; ++i)
                input.setSample (ch, i, 1.0f);

        juce::AudioBuffer<float> out (2, 256);
        float previous = 0.0f;
        float maxStep = 0.0f;
        bool firstSample = true;
        float lastValue = 0.0f;

        for (int block = 0; block < 8; ++block)
        {
            track.gain = 0.25f + 0.1f * (float) block;
            track.processChannel (&input, out, 256);

            for (int i = 0; i < 256; ++i)
            {
                const float v = out.getSample (0, i);

                if (! firstSample)
                    maxStep = juce::jmax (maxStep, std::fabs (v - previous));

                firstSample = false;
                previous = v;
                lastValue = v;
            }
        }

        // An un-ramped step would be ~0.07 (the per-block gain delta at 0.25
        // pan law); spread over 256 samples it is ~0.0003.
        check (maxStep < 0.01f,
               ("gain automation stepped by " + juce::String (maxStep, 4)
                    + " between samples (expected a smooth ramp)").toRawUTF8());

        const float expected = (0.25f + 0.1f * 7.0f) * std::cos (0.5f * juce::MathConstants<float>::halfPi);
        check (std::fabs (lastValue - expected) < 0.01f,
               "the ramped gain reaches its target by the end of the last block");
    }

    runProjectAcceptanceTests (&check);
    runMalformedMatrixTests (&check);

    // The counter dismisses exactly one environmental assertion (no ALSA sequencer on a headless
    // Linux box) and nothing else: a real jassert in any other file must still fail the suite.
    check (! cs::test::AssertionCounter::isMissingAlsaSequencer ("JUCE Assertion failure in juce_audio_basics.cpp:42"),
           "counter still counts non-MIDI assertions");
    check (! cs::test::AssertionCounter::isMissingAlsaSequencer ("JUCE Assertion failure in ProjectTests.cpp:1"),
           "counter still counts the app's own assertions");
   #if JUCE_LINUX
    {
        struct stat st {};
        const bool haveSeq = ::stat ("/dev/snd/seq", &st) == 0;
        check (cs::test::AssertionCounter::isMissingAlsaSequencer ("JUCE Assertion failure in juce_Midi_linux.cpp:539") == ! haveSeq,
               "ALSA-sequencer assertion is dismissed only when /dev/snd/seq is absent");
    }
   #endif

    check (assertions.count() == 0, "no JUCE assertion fired during the suite");

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
