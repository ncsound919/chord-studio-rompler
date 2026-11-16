#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include "chords/Scale.h"
#include "audio/SampleEdit.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "chords/Randomizer.h"
#include "music/Melody.h"
#include "music/MidiWriter.h"
#include "ui/SynthBridge.h"

#include <ChordStudioWeb.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

using namespace csapp;

MainComponent::MainComponent()
    : comp (&audio,
            {
                [this]() { pushState(); },
                // A regenerate while the song plays used to leave the engine on the
                // old notes until the next play: republish when the transport runs.
                [this]()
                {
                    if (audio.transportPlaying())
                        audio.setLiveSequence (comp.sequence());
                }
            }),
      synth (this, &audio,
             {
                 [this] (bool ok, const juce::String& message) { notify (ok, message); },
                 [this]() { pushTracks(); },
                 [this] (int trackIndex)
                 {
                     if (webView != nullptr)
                         webView->emitEventIfBrowserIsVisible ("synthChanged",
                                                               cs::synthbridge::buildState (audio, trackIndex));
                 }
             }),
      pluginChain (this, &audio,
                   {
                       [this] (bool ok, const juce::String& message) { notify (ok, message); },
                       [this]() { pushTracks(); },
                       [this]() { pushState(); },
                       [this]() { pushTracksAndState(); },
                       [this] (const juce::var& scan)
                       {
                           if (webView != nullptr)
                               webView->emitEventIfBrowserIsVisible ("pluginScanProgress", scan);
                       }
                   }),
      llm (this,
            {
                [this] (bool ok, const juce::String& message) { notify (ok, message); },
                [this]() -> juce::var { return buildState(); },
                [this]() { pushLlmStatus(); },
                [this] (const juce::var& patch) { comp.applySettingsPatch (patch); },
                [this]() { comp.regenerate(); }
            }),
       recourse (this),
       progressionLib (this, &audio,
                       {
                           [this] (bool ok, const juce::String& message) { notify (ok, message); },
                           [this]() { pushState(); },
                           [this]() { drums.push(); }
                       }),
       drums (this, &audio, &progressionLib.samples(),
              {
                  [this] (bool ok, const juce::String& message) { notify (ok, message); },
                  [this]() { pushState(); },
                  [this] (const juce::var& state)
                  {
                      if (webView != nullptr)
                          webView->emitEventIfBrowserIsVisible ("drumsChanged", state);
                  },
                  [this] (int step)
                  {
                      if (webView != nullptr)
                          webView->emitEventIfBrowserIsVisible ("drumStep", step);
                  },
                  [this] (int pad, float velocity)
                  {
                      hw.notePadTriggered (pad, velocity);
                  },
                  [this]() { return comp.settings().tempo; },
                  [this] (const juce::var& input)
                  {
                      if (webView != nullptr)
                          webView->emitEventIfBrowserIsVisible ("inputSampler", input);
                  }
              }),
      hw (this, &audio, &comp, &progressionLib, &drums,
          {
              [this] (bool ok, const juce::String& message) { notify (ok, message); },
              [this]() { pushState(); },
              [this]() { pushTracks(); },
              [this] (int index) { playPad (index); },
              [this]() { projectIo.exportMidiFile(); },
              [this] (const juce::String& name, const juce::var& value)
              {
                  if (webView != nullptr)
                      webView->emitEventIfBrowserIsVisible (name, value);
              },
              [this]()
              {
                  controlDirty = true;
                  lastControlMs = juce::Time::getMillisecondCounterHiRes();
                  projectIo.markDirty();
              }
          }),
      projectIo (this, &audio, &comp, &progressionLib, &drums, &appProperties,
                 {
                     [this] (bool ok, const juce::String& message) { notify (ok, message); },
                     [this]() { pushState(); },
                     [this]() { pushTracks(); },
                     [this] (const juce::String& name, const juce::var& value)
                     {
                         if (webView != nullptr)
                             webView->emitEventIfBrowserIsVisible (name, value);
                     },
                     [this]() { return hw.selectedTrack(); }
                 })
{
    setSize (1180, 700);

    loadExternalData();

    webView = std::make_unique<juce::WebBrowserComponent> (buildWebOptions());
    addAndMakeVisible (*webView);

    {
        juce::PropertiesFile::Options opts;
        opts.applicationName = "Chord Studio";
        opts.filenameSuffix = "settings";
        opts.folderName = "Chord Studio";
        opts.osxLibrarySubFolder = "Application Support";
        appProperties.setStorageParameters (opts);
        audio.initialisePluginHost (appProperties.getUserSettings());

        if (auto* props = appProperties.getUserSettings())
            firstRun = ! props->getBoolValue ("firstRunDone", false);
    }

    // MPC-style Pad Perform Settings.xml lives next to the app's settings file.
    progressionLib.setPadPerformSettingsFile (
        appProperties.getUserSettings()->getFile().getSiblingFile ("Pad Perform Settings.xml"));
    progressionLib.loadPadPerformSettings();

    // Seed the progression library with a few engine-generated progressions so
    // Pad Perform's Progression mode and the library have content on a fresh
    // machine. After loadExternalData() so the CSV styles can participate.
    progressionLib.seedGeneratedProgressions();

    // Install the MIDI filter BEFORE start(). start() enables every MIDI input
    // device, so a MIDI thread can call midiFilter() the instant it returns;
    // assigning the std::function afterwards raced that read against
    // std::function::operator=, which frees the old target under the reader.
    audio.midiFilter = [this] (const juce::MidiMessage& m) { return hw.processMidi (m); };
    audio.onAudioTake = [this] (const cs::AudioEngine::AudioTake& take) { addAudioTakeClips (take); };

    audio.start();
    comp.syncArrangementToMixer();

    transportClock.onTick = [this]
    {
        drums.transportTick();
        hw.transportTick();

        // Stream the song playhead to the UI while it moves (and once at the
        // end), so the transport bar tracks it without polling the whole state.
        if (webView != nullptr)
        {
            const auto p = audio.transportPosition();

            if (p.playing || p.songEnded)
            {
                auto* t = new juce::DynamicObject();
                t->setProperty ("ppq", p.ppqPosition);
                t->setProperty ("playing", p.playing);
                t->setProperty ("songEnded", p.songEnded);
                t->setProperty ("barCount", p.barCount);
                t->setProperty ("bpm", p.bpm);
                t->setProperty ("timeSigNumerator", p.timeSigNumerator);
                t->setProperty ("looping", p.looping);
                webView->emitEventIfBrowserIsVisible ("transportTick", juce::var (t));
            }
        }
    };
    transportClock.startTimerHz (30);

    hw.selectTrack (0);
    comp.regenerate();
    projectIo.beginSession();
    startTimerHz (2);
    llm.warmUp();

    const auto dev = devServerUrl();

    webView->goToURL (dev.isNotEmpty() ? dev
                                       : juce::WebBrowserComponent::getResourceProviderRoot());
}

MainComponent::~MainComponent()
{
    stopTimer();

    // A clean shutdown: no crash-recovery offer next launch.
    projectIo.endSession();

    // Kill the local model first: it unblocks any in-flight HTTP request the
    // worker thread is waiting on, so removing the jobs can't hang shutdown.
    llm.shutdown();

    // Export jobs capture `this` and touch the audio engine, so they must be
    // finished before anything below is torn down. A bounce holds the engine's
    // render lock, hence the generous timeout.
    projectIo.shutdown();

    // Same for the rating-service proxy: drain its pool while the WebView the
    // completion feeds is still alive.
    recourse.shutdown();

    pluginChain.shutdown();
    audio.stop();
}

bool MainComponent::hasUnsavedChanges() const
{
    return projectIo.isDirty();
}

void MainComponent::confirmQuit (std::function<void()> quit)
{
    if (! projectIo.isDirty())
    {
        quit();
        return;
    }

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::QuestionIcon)
                       .withTitle ("Save changes?")
                       .withMessage ("This session has unsaved changes. Save the project before quitting?")
                       .withButton ("Save")
                       .withButton ("Don't Save")
                       .withButton ("Cancel")
                       .withAssociatedComponent (this);

    juce::Component::SafePointer<MainComponent> safe (this);

    juce::AlertWindow::showAsync (options, [safe, quit] (int result)
    {
        if (safe == nullptr)
            return;

        if (result == 1)             // Save
            safe->projectIo.saveProjectThen ([quit] (bool saved) { if (saved) quit(); });
        else if (result == 2)        // Don't Save
            quit();
        // 0: Cancel
    });
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
}

void MainComponent::resized()
{
    if (webView != nullptr)
        webView->setBounds (getLocalBounds());
}

void MainComponent::pushState()
{
    if (webView != nullptr)
        webView->emitEventIfBrowserIsVisible ("stateChanged", buildState());
}

void MainComponent::pushTracks()
{
    if (webView != nullptr)
        webView->emitEventIfBrowserIsVisible ("tracksChanged", buildState());

    if (webView != nullptr)
        webView->emitEventIfBrowserIsVisible ("chainChanged", pluginChain.chainState());
}

void MainComponent::pushTracksAndState()
{
    if (webView == nullptr)
        return;

    // One buildState(), three events.
    //
    // The eight PluginChainController.cpp call sites that used to do
    // `pushTracks(); pushState();` asked for the same payload twice in a row.
    // buildState() is not cheap -- it rebuilds the composition, all tracks, the
    // drum state (128 pads x 4 layers), every catalogue library and every
    // progression, and LlmController::buildStatus() performs up to four
    // File::existsAsFile() stat calls inside it. Each payload is then
    // JSON-serialised across the WebView2 bridge AND walked field-by-field by
    // isAppState() on the JS thread before React sees it. Every plugin
    // install/remove/move therefore cost two full state builds where one does.
    //
    // All three events still fire, because App.tsx registers separate
    // onTracksChanged, onChainChanged and onStateChanged handlers and all three
    // must keep running -- they just receive the identical payload instead of a
    // second serialisation of it.
    const auto state = buildState();

    webView->emitEventIfBrowserIsVisible ("tracksChanged", state);
    webView->emitEventIfBrowserIsVisible ("chainChanged", pluginChain.chainState());
    webView->emitEventIfBrowserIsVisible ("stateChanged", state);
}

void MainComponent::pushLlmStatus()
{
    if (webView != nullptr)
        webView->emitEventIfBrowserIsVisible ("llmStatusChanged", llm.buildStatus());
}

void MainComponent::notify (bool success, const juce::String& message)
{
    if (webView == nullptr)
        return;

    auto* o = new juce::DynamicObject();
    o->setProperty ("success", success);
    o->setProperty ("message", message);
    webView->emitEventIfBrowserIsVisible ("notify", juce::var (o));
}

void MainComponent::timerCallback()
{
    // Autosave the session every minute while it has unsaved changes (the
    // timer runs at 2 Hz).
    if (++autosaveTicks >= 120)
    {
        // Deferred while audio plays; retry every 2 s until there's a pause.
        autosaveTicks = projectIo.autosaveIfDirty() ? 0 : 116;
    }

    // Backstop for the MIDI thread's drum fast path: any state change that did
    // not refresh it explicitly is picked up within half a second.
    hw.refreshFastPath();

    if (controlDirty
        && juce::Time::getMillisecondCounterHiRes() - lastControlMs > 350.0)
    {
        controlDirty = false;
        comp.regenerate();
    }

    if (webView != nullptr)
    {
        const auto learned = hw.takeLearned();

        if (learned.isNotEmpty())
        {
            hw.pushMidiMap();
            notify (true, "Learned " + learned);
        }
    }

    // The song ran out (no loop) while recording: keep what was played.
    if (audio.transportRecording() && ! audio.transportPlaying())
    {
        finishRecording();
        pushState();
    }

    juce::String sig;

    for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
        sig << audio.tracks[(size_t) i].pluginName() << '|';

    if (sig != trackSignature)
    {
        trackSignature = sig;
        pushTracks();
    }
}

void MainComponent::finishRecording()
{
    audio.setTransportRecording (false);   // also closes notes still held
    audio.endAudioTake();

    // Drained even when nothing was armed, so a stale note can never ride
    // into the next take.
    const auto notes = audio.takeRecordedNotes();

    if (notes.empty())
        return;

    comp.timelineSnapshot();   // a take is undoable like any other edit

    if (comp.addRecordedNotes (notes) > 0)
    {
        audio.setLiveSequence (comp.sequence());
        projectIo.markDirty();
        notify (true, "Recorded " + juce::String ((int) notes.size()) + " note" + (notes.size() == 1 ? "" : "s"));
    }
    else
    {
        comp.timelineDiscardSnapshot();
    }
}

// A finished timeline audio take becomes clips on its channel: one per loop
// pass (all but the last muted, like stacked takes), each skipping the device
// latency so the audio lines up with what was playing. Stretch-warped at the
// tempo it was recorded at, so a later tempo change keeps it in time.
void MainComponent::addAudioTakeClips (const cs::AudioEngine::AudioTake& take)
{
    std::vector<juce::int64> bounds { 0 };

    for (const auto w : take.wraps)
        if (w > bounds.back() && w < take.frames)
            bounds.push_back (w);

    bounds.push_back (take.frames);
    const double tempo = juce::jlimit (20.0, 400.0, take.tempo);
    const std::string path = take.file.getFullPathName().toStdString();
    const int passes = (int) bounds.size() - 1;
    int added = 0;

    comp.timelineSnapshot();

    for (int i = 0; i < passes; ++i)
    {
        const juce::int64 from = bounds[(size_t) i] + take.latencyFrames;
        const juce::int64 to = i == passes - 1 ? take.frames
                                                : juce::jmin (take.frames, bounds[(size_t) i + 1] + take.latencyFrames);

        if ((double) (to - from) < take.sampleRate * 0.01)
            continue;

        const double beats = (double) (to - from) / take.sampleRate * tempo / 60.0;
        const double start = i == 0 ? take.startBeat : take.loopStartBeat;
        const int id = comp.timeline().addAudioClip (take.channel, start, beats, path,
                                                     (double) from / take.sampleRate, cs::kAudioWarpStretch, tempo);

        if (id != 0)
        {
            ++added;

            if (i < passes - 1)
                comp.timeline().setClipMuted (id, true);
        }
    }

    if (added == 0)
    {
        comp.timelineDiscardSnapshot();
        return;
    }

    comp.timelineChanged();
    audio.setLiveSequence (comp.sequence());
    projectIo.markDirty();
    notify (take.droppedBlocks == 0,
            "Audio take: " + juce::String (added) + " clip" + (added == 1 ? "" : "s") + " on channel "
                + juce::String (take.channel + 1)
                + (take.droppedBlocks > 0 ? " (" + juce::String (take.droppedBlocks) + " blocks lost: disk too slow)" : ""));
    pushState();
}
