#pragma once

#include <set>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace fx
{
    // Per-plugin description of a WebView editor.
    //
    // WebEditorBase itself is plugin-agnostic: it reflects the APVTS parameter
    // list, exposes the nine native functions declared in ui/src/lib/bridge.ts,
    // and serves the embedded ui/dist bundle. Anything that cannot be derived
    // from the APVTS (parameter grouping, macro selection, factory preset list,
    // live analysis) is supplied here by the plugin.
    //
    // All callbacks are invoked on the message thread.
    struct WebEditorConfig
    {
        juce::String plugin;              // e.g. "channel_strip"
        juce::String title;
        juce::String subtitle;
        juce::String vizKind { "spectrum" };
        int width { 1040 };
        int height { 640 };

        // Maps a parameter id to a UI group. Empty results become "Params".
        std::function<juce::String (const juce::String& paramId)> groupFor;

        // Parameter ids exposed as the macro row (must be real parameters).
        juce::StringArray macroIds;

        // Optional factory preset bridge. Only consulted when numPresets is set.
        std::function<int()> numPresets;
        std::function<juce::String (int)> presetName;
        std::function<void (int)> applyPreset;   // unset -> processor::setCurrentProgram

        // Live analysis. Must return an object shaped like ui/src/types.ts
        // VizState. When unset, getViz returns honest zeros (never animation).
        std::function<juce::var()> buildViz;

        // Optional user-file bridge. When loadSampleFile is set, the built-in
        // `loadSample` native function opens a file chooser and routes the
        // chosen file to it on the message thread; the callback returns an
        // error message or an empty string on success. When sampleName is set,
        // its result is reported through PluginState.sampleName so the toolbar
        // can show which IR/sample is loaded. Both are additive: leaving them
        // unset preserves the previous no-op behaviour.
        std::function<juce::String (const juce::File&)> loadSampleFile;
        std::function<juce::String()> sampleName;

        // Optional reorderable-chain bridge. When set, getState() reports the
        // current order as `chainOrder` and the setChainOrder native function
        // routes through setChainOrder (which persists it on the state tree).
        std::function<juce::var()> getChainOrder;
        std::function<void (const juce::StringArray&)> setChainOrder;

        // Optional Console B faceplate. When `panel` is set (a key of the console-ui
        // `panels` registry, e.g. "delay") the page mounts that panel instead of the
        // generic module UI. The panel addresses controls by its own stable keys;
        // `panelMap` says which native parameter id backs each key. A key that is not
        // listed is simply not drawn, so the panel never shows a control whose DSP
        // does not exist. Ranges, skews, choices and defaults come from the APVTS
        // (see buildParam), never from the panel's guesses.
        juce::String panel;
        std::vector<std::pair<juce::String, juce::String>> panelMap;   // panel key -> param id

        // One-shot panel actions (tap tempo, clear, dice...). Only actions that have a
        // handler here are reported to the page, so the panel hides the rest.
        std::map<juce::String, std::function<void()>> panelActions;

        // Optional plugin data that is not a parameter (drawn curves, patterns...).
        // getExtra's result is reported as PluginState.extra; the page writes back
        // through the setExtra native function (key, value), which calls setExtra
        // and returns the new state. When getExtra is set, the editor also watches
        // the processor state tree, so undo/redo, preset loads and session recall
        // of that data are pushed to the page like parameter changes.
        std::function<juce::var()> getExtra;
        std::function<void (const juce::String& key, const juce::var& value)> setExtra;
    };

    // Editor-side bridge for the bundled React UI.
    //
    // Parameter writes from the page are wrapped in begin/endChangeGesture so
    // the host records them as automation. Consecutive writes to the same
    // parameter (a knob drag) are coalesced into a single gesture, and each
    // gesture opens one transaction on the APVTS UndoManager when one is bound.
    //
    // Host-side automation is reported back to the page through the
    // "paramsChanged" WebBrowser event (an APVTS parameter listener feeds an
    // AsyncUpdater so the push always lands on the message thread). Note that
    // the current ui/ bundle only pulls getState() once and does not yet
    // subscribe to that event; see reports for the follow-up.
    class WebEditorBase : public juce::AudioProcessorEditor,
                          private juce::AudioProcessorValueTreeState::Listener,
                          private juce::ValueTree::Listener,
                          private juce::AsyncUpdater,
                          private juce::Timer
    {
    public:
        WebEditorBase (juce::AudioProcessor& processor,
                       juce::AudioProcessorValueTreeState& state,
                       WebEditorConfig config);
        ~WebEditorBase() override;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        juce::var buildState();
        juce::var buildParam (const juce::AudioProcessorParameter&) const;
        juce::var buildPresets();
        juce::var buildViz();
        void setParamValue (const juce::String& id, double value);
        // Explicit gesture brackets from the UI (pointer down/up). While a
        // gesture is held explicitly, the idle timer never closes it, so a
        // drag that pauses mid-move stays ONE automation gesture / undo step.
        void beginGesture (const juce::String& id);
        void endGesture (const juce::String& id);

        void parameterChanged (const juce::String& parameterID, float newValue) override;
        // State-tree changes (only watched when cfg.getExtra is set).
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { triggerAsyncUpdate(); }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { triggerAsyncUpdate(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { triggerAsyncUpdate(); }
        void valueTreeRedirected (juce::ValueTree&) override { triggerAsyncUpdate(); }
        void handleAsyncUpdate() override;
        void timerCallback() override;
        void endAllGestures();

        juce::WebBrowserComponent::Options buildWebOptions();

        std::optional<juce::WebBrowserComponent::Resource>
            getWebResource (const juce::String& path) const;

        juce::AudioProcessor& proc;
        juce::AudioProcessorValueTreeState& apvts;
        WebEditorConfig cfg;
        std::unique_ptr<juce::WebBrowserComponent> webView;
        std::unique_ptr<juce::FileChooser> fileChooser;

        // Coalesces a drag into one gesture / undo transaction per parameter.
        std::map<juce::String, juce::uint32> activeGestures;
        std::set<juce::String> heldGestures;   // explicitly begun, awaiting endGesture

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WebEditorBase)
    };
}
