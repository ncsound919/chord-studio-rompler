#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "ui/PluginWindow.h"

#include <functional>

// Plugin-chain controller: VST3 instruments/inserts, master + submix chains,
// mixer routing, slot windows, and the chain-state snapshot. Fourth
// controller extracted out of MainComponent (ROADMAP Phase 1a, step 3b).
//
// Audio access: this controller operates on the AudioEngine supplied at
// construction (same pointer pattern as SynthPatchController), while the
// engine's lifetime and lifecycle (initialise/start/stop) stay on
// MainComponent — moving the member itself would mean rewriting ~100
// call sites in the drum/export/generate/hardware/file subsystems whose own
// controllers don't exist yet. That move can follow once they do; the
// access pattern is already the settled one. The plugin-window manager and
// the VST3 file chooser move here in full.
//
// Everything UI-ish (toasts, mixer/state pushes, the scan-progress event)
// comes back through Callbacks, so this class never touches MainComponent
// state directly.
class PluginChainController
{
public:
    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushTracks;
        std::function<void()> pushState;
        // pushTracks() + pushState() from a single buildState(). Prefer this over
        // calling both: buildState() is a full app-state rebuild and every payload
        // is serialised across the WebView2 bridge and re-validated on the JS
        // thread, so doing it twice per plugin change was pure cost. Falls back
        // to the two separate calls when a host does not supply it.
        std::function<void()> pushTracksAndState;
        std::function<void (const juce::var&)> emitScan;
    };

    // Emits tracksChanged, chainChanged and stateChanged from one state build.
    // Every caller in this file wants all three, so this is the only path they
    // use; pushTracks/pushState stay in the struct for hosts that only want one.
    void pushChainAndState();

    PluginChainController (juce::Component* owner, cs::AudioEngine* engine, Callbacks callbacks);

    // Closes all slot windows. Called from the owner's destructor body at the
    // same spot the old inline closeAll() ran (before the engine stops).
    void shutdown();

    void loadVst3 (int track);
    void showInstrument (int track);
    juce::String slotWindowKey (const juce::String& scope, int trackIndex, int index) const;
    void closeTrackWindows (int trackIndex);
    // Closes only the windows belonging to `scope` (moving/removing a submix or
    // master slot must not close an unrelated track's windows).
    void closeScopeWindows (const juce::String& scope, int trackIndex);
    void scan();
    void loadInstrumentFromCatalog (int trackIndex, const juce::String& pluginID);
    void addInsertFromCatalog (int trackIndex, const juce::String& pluginID);
    void addMasterInsertFromCatalog (const juce::String& pluginID);
    void setChannelRouting (int trackIndex, int sourceChannel, int sourceBus, int outputBus);
    void addSubmixInsertFromCatalog (int submix, const juce::String& pluginID);
    void removeSubmixSlot (int submix, int index);
    void setSubmixLevel (int submix, double gain, double pan);
    void removeSlot (const juce::String& scope, int trackIndex, int index);
    void moveSlot (const juce::String& scope, int trackIndex, int from, int to);
    void setSlotBypass (const juce::String& scope, int trackIndex, int index, bool bypass);
    void showSlotUI (const juce::String& scope, int trackIndex, int index);
    juce::var chainState() const;

private:
    // Guards the async dialog/host/scan hops: completions are skipped once
    // the owner is gone. Owner-alive also implies this controller and the
    // engine are alive (all MainComponent members, engine declared first).
    juce::Component::SafePointer<juce::Component> owner;
    cs::AudioEngine* engine;
    Callbacks callbacks;

    cs::PluginWindowManager pluginWindows;
    std::unique_ptr<juce::FileChooser> chooser;
};
