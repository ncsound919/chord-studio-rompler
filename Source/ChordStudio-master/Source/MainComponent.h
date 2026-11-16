#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <map>
#include "chords/ChordEngine.h"
#include "chords/Critic.h"
#include "music/Sequence.h"
#include "music/TrackRole.h"
#include "audio/AudioEngine.h"
#include "audio/OverlayApplier.h"
#include "music/Progression.h"
#include "midi/MidiMapper.h"
#include "llm/LlamaServer.h"
#include "llm/LlamaClient.h"
#include "app/RecourseBridge.h"
#include "app/LlmController.h"
#include "app/SynthPatchController.h"
#include "app/PluginChainController.h"
#include "app/ProgressionLibraryController.h"
#include "app/CompositionController.h"
#include "app/DrumMachineController.h"
#include "app/HardwareInputController.h"
#include "app/ProjectIoController.h"
#include <array>
#include <atomic>
#include <functional>

class MainComponent : public juce::Component,
                      private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Quit handling: unsaved work is offered Save / Don't Save / Cancel;
    // `quit` runs only if the user saves or discards.
    bool hasUnsavedChanges() const;
    void confirmQuit (std::function<void()> quit);

private:
    juce::WebBrowserComponent::Options buildWebOptions();
    std::optional<juce::WebBrowserComponent::Resource> getWebResource (const juce::String& path);

    void playPad (int index);
    void showAudioSettings();

    // Drum program / pad settings / step sequencer / kit & MIDI interchange:
    // owned by DrumMachineController (app/DrumMachineController.h); the bridge
    // entries and the transport clock forward to it.

    // Sample library and Pad Perform: owned by ProgressionLibraryController
    // (app/ProgressionLibraryController.h); the bridge entries forward to it.

    // ChordSeqAI sketch: preview a single chord and export the sketch as MIDI.
    void previewChord (const juce::String& symbol, int durationMs);
    void exportSketch (const juce::Array<juce::var>& symbols, int tempo, int beatsPerChord);

    // MPD226 hardware, performance state and the MIDI map: owned by
    // HardwareInputController (app/HardwareInputController.h); the bridge
    // entries and the timer's MIDI-learn poll forward to it.

    // Project save/load, single-file and multi-file exports, MPC import:
    // owned by ProjectIoController (app/ProjectIoController.h); the bridge
    // entries forward to it.

    juce::var buildState() const;
    juce::var buildCatalog() const;
    juce::var buildTracks() const;

    // Local LLM (llama.cpp + MiniCPM): natural language -> generator settings.
    // Owned by LlmController (app/LlmController.h); the interpretPrompt and
    // getLlmStatus native functions forward to it.

    // --- Plugin browser + chain (instrument / inserts / master): owned by
    // PluginChainController (app/PluginChainController.h); the plugin bridge
    // entries forward to it.

    // --- Internal FM synth (sound-design panel): owned by SynthPatchController
    // (app/SynthPatchController.h); the synth bridge entries forward to it.

    void pushState();
    // Ends a MIDI/audio recording pass: closes held notes and folds the take into the timeline. Safe to call when not recording.
    void finishRecording();
    void pushTracks();
    // pushTracks() followed immediately by pushState(), from ONE buildState().
    // Both events still fire; the payload is built and serialised once instead
    // of twice. Use this wherever a caller wants both -- the PluginChain
    // controller had eight such pairs, and each was paying for a redundant full
    // app-state rebuild (128 drum pads x 4 layers, all catalogues, all
    // progressions, plus up to four File::existsAsFile() stats) plus a second
    // WebView2 serialisation and a second full isAppState() validation walk on
    // the JS thread. See the definition for the full note.
    void pushTracksAndState();
    void pushLlmStatus();
    void notify (bool success, const juce::String& message);
    void timerCallback() override;

    // --- Automix (packages/automix): applies an Overlay session to the host
    // and reports the mix loudness the TypeScript drive loop feeds back on.
    // Instantiation is async, so a request is acknowledged immediately and the
    // result arrives on the `automixResult` event.
    void automixApplySession (const juce::String& sessionJson, const juce::var& bindings,
                              juce::WebBrowserComponent::NativeFunctionCompletion done);
    void automixMeasure (juce::WebBrowserComponent::NativeFunctionCompletion done);
    // Reverts any active automix pass (so the engine analyses the user's mix,
    // not the previous pass), then renders the whole song per track and per
    // drum channel on the export worker and keeps `maxSeconds` of
    // representative windows. Each stem arrives on `automixStem`; the summary
    // on `automixCaptured`.
    void automixCaptureStems (double maxSeconds, juce::WebBrowserComponent::NativeFunctionCompletion done);
    void automixCancelCapture (juce::WebBrowserComponent::NativeFunctionCompletion done);
    void automixRevert (juce::WebBrowserComponent::NativeFunctionCompletion done);
    void automixInstantiateStep (int index, int generation);
    void automixFail (const juce::String& message);
    void undoPreviousAutomix();
    // Bumped per apply; late plugin-load callbacks from an older apply are ignored.
    int automixGeneration = 0;

    juce::StringArray automixIds;
    std::vector<std::shared_ptr<juce::AudioPluginInstance>> automixInstances;
    cs::automix::OverlayApplyPlan automixPlan;
    std::unique_ptr<cs::automix::EngineOverlayHost> automixHost;
    cs::automix::OverlayApplyReport automixReport;
    bool automixActive = false;

    cs::AudioEngine audio;
    CompositionController comp;
    SynthPatchController synth;
    PluginChainController pluginChain;

    LlmController llm;

    RecourseBridge recourse;

    std::unique_ptr<juce::WebBrowserComponent> webView;
    std::unique_ptr<juce::FileChooser> chooser;
    // Files dropped on the timeline, uploaded from the WebView in chunks.
    struct TimelineUpload
    {
        juce::File file;
        std::unique_ptr<juce::FileOutputStream> out;
        juce::int64 bytes = 0;
    };
    std::map<juce::String, TimelineUpload> timelineUploads;
    void addAudioTakeClips (const cs::AudioEngine::AudioTake& take);
    juce::ApplicationProperties appProperties;
    // Persisted in the settings file; read once at construction. Drives the
    // guided first-run panel and is cleared by the `dismissFirstRun` route.
    std::atomic<bool> firstRun { true };

    class TransportClock : public juce::Timer
    {
    public:
        std::function<void()> onTick;
        void timerCallback() override { if (onTick) onTick(); }
    };

    TransportClock transportClock;

    ProgressionLibraryController progressionLib;
    DrumMachineController drums;
    HardwareInputController hw;
    ProjectIoController projectIo;
    bool controlDirty = false;
    double lastControlMs = 0.0;
    int autosaveTicks = 0;
    juce::String trackSignature;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
