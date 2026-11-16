// MainComponent: the automix bridge.
//
// The TypeScript engine (packages/automix) produces a "chordstudio.overlay-
// session/v1" document; this applies it to the host (loads the Overlay plugins,
// applies their state, sets gain/pan/routing) and reports the mix loudness the
// drive loop feeds back on.
//
// Plugin instantiation is asynchronous, so automixApplySession acknowledges the
// request immediately and delivers the outcome on the `automixResult` event.
#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include "audio/OverlayApplier.h"
#include "audio/OverlaySession.h"
#include "audio/Track.h"

using namespace csapp;

namespace
{
    juce::var stringsToVar (const juce::StringArray& a)
    {
        juce::Array<juce::var> out;

        for (const auto& s : a)
            out.add (s);

        return juce::var (out);
    }

    void failAutomix (juce::WebBrowserComponent::NativeFunctionCompletion& done,
                      std::function<void (bool, const juce::String&)> notify,
                      const juce::String& message)
    {
        if (notify)
            notify (false, "Automix: " + message);

        done (juce::var (false));
    }
}

void MainComponent::automixApplySession (const juce::String& sessionJson,
                                         const juce::var& bindings,
                                         juce::WebBrowserComponent::NativeFunctionCompletion done)
{
    cs::automix::OverlaySession session;
    juce::String error;

    if (! cs::automix::parseOverlaySession (sessionJson, session, error))
    {
        failAutomix (done, [this] (bool ok, const juce::String& m) { notify (ok, m); }, error);
        return;
    }

    // Write the session's audio assets (the Overlay Reverb IRs) and repoint each
    // instance's irPath at what actually landed. A reverb that cannot read its
    // IR passes dry with its mix already applied, so this fails the apply rather
    // than letting the user hear a silently attenuated return.
    juce::StringArray writtenIr;
    cs::automix::OverlaySession& writable = session;

    if (const auto err = cs::automix::materialiseOverlayFiles (writable,
                                                              projectIo.projectAssetRoot(),
                                                              writtenIr);
        err.isNotEmpty())
    {
        failAutomix (done, [this] (bool ok, const juce::String& m) { notify (ok, m); }, err);
        return;
    }

    std::vector<cs::automix::HostTrackBinding> bound;

    if (const auto* arr = bindings.getArray())
        for (const auto& entry : *arr)
            if (auto* o = entry.getDynamicObject())
                bound.push_back ({ o->getProperty ("trackId").toString(),
                                   (int) o->getProperty ("hostTrackIndex"),
                                   o->getProperty ("hostName").toString() });

    auto* host = audio.plugins();

    if (host == nullptr)
    {
        failAutomix (done, [this] (bool ok, const juce::String& m) { notify (ok, m); },
                     "the plugin host is not available.");
        return;
    }

    // Display name -> scanned identifier. The plan verifies the match later
    // (applyAndVerifyInstanceState), so a loose match here is safe. The
    // matching itself (spaceless + the Lo-Fi alias) lives in OverlaySession
    // where ProjectTests pins it: a mismatch here is a silent "not
    // installed" on real binaries.
    const auto resolve = [host] (const juce::String& name) -> juce::String
    {
        juce::StringArray scanned;

        for (const auto& d : host->getTypesSnapshot())
            scanned.add (d.name);

        const auto matched = cs::automix::matchOverlayPluginName (name, scanned);

        if (matched.isEmpty())
            return {};

        for (const auto& d : host->getTypesSnapshot())
            if (d.name == matched)
                return d.createIdentifierString();

        return {};
    };

    cs::automix::OverlayApplyPlan plan;

    if (const auto err = cs::automix::planOverlayApply (session, bound,
                                                        cs::AudioEngine::kNumTracks,
                                                        cs::AudioEngine::kNumSubmixes,
                                                        cs::Track::kMaxInserts,
                                                        resolve, plan);
        err.isNotEmpty())
    {
        failAutomix (done, [this] (bool ok, const juce::String& m) { notify (ok, m); }, err);
        return;
    }

    const auto order = cs::automix::planLoadOrder (plan);

    if (order.empty())
    {
        // Nothing to load: apply straight away (gain/pan/routing only).
        ++automixGeneration;   // cancels any plugin-load chain still in flight
        undoPreviousAutomix();
        automixPlan = plan;
        automixInstances.clear();
        automixHost = std::make_unique<cs::automix::EngineOverlayHost> (audio, std::vector<std::shared_ptr<juce::AudioPluginInstance>> {});
        automixReport = automixHost->apply (automixPlan);
        automixActive = true;
        notify (automixReport.ok(), "Automix applied.");
        done (juce::var (true));
        return;
    }

    automixPlan = plan;
    automixInstances.clear();
    automixIds.clear();
    const int generation = ++automixGeneration;

    for (const auto& id : order)
        automixIds.add (id);

    notify (true, "Automix: loading " + juce::String ((int) order.size()) + " plugin(s)...");
    done (juce::var (true));   // accepted; the outcome arrives on automixResult

    automixInstantiateStep (0, generation);
}

void MainComponent::undoPreviousAutomix()
{
    if (automixActive && automixHost != nullptr)
        cs::automix::revertOverlayApply (automixReport, automixHost->ops());

    automixActive = false;
}

void MainComponent::automixFail (const juce::String& message)
{
    automixIds.clear();
    automixInstances.clear();

    // Always answer the request: the UI waits for automixResult.
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    o->setProperty ("ok", false);
    o->setProperty ("applied", juce::var (juce::Array<juce::var>()));
    o->setProperty ("failed", juce::var (juce::Array<juce::var> { juce::var (message) }));
    o->setProperty ("warnings", juce::var (juce::Array<juce::var>()));
    o->setProperty ("revertible", false);

    if (webView != nullptr)
        webView->emitEventIfBrowserIsVisible ("automixResult", juce::var (o.get()));

    notify (false, message);
}

void MainComponent::automixInstantiateStep (int index, int generation)
{
    if (generation != automixGeneration)
        return;   // a newer apply started; this chain is stale

    if (index >= automixIds.size())
    {
        // A second pass replaces the first: undo it (its inserts and levels)
        // so chains don't stack and the new pass starts from the user's mix.
        undoPreviousAutomix();
        automixHost = std::make_unique<cs::automix::EngineOverlayHost> (audio, std::move (automixInstances));
        automixReport = automixHost->apply (automixPlan);
        automixActive = true;

        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("ok", automixReport.ok());
        o->setProperty ("applied", stringsToVar (automixReport.applied));
        o->setProperty ("failed", stringsToVar (automixReport.failed));
        o->setProperty ("warnings", stringsToVar (automixReport.warnings));
        o->setProperty ("revertible", automixReport.revertible());

        if (webView != nullptr)
            webView->emitEventIfBrowserIsVisible ("automixResult", juce::var (o.get()));

        pushTracks();
        pushState();
        notify (automixReport.ok(),
                automixReport.ok() ? "Automix applied." : "Automix finished with problems (see the log).");
        return;
    }

    auto* host = audio.plugins();

    if (host == nullptr)
    {
        automixFail ("Automix: the plugin host went away mid-apply.");
        return;
    }

    const double sr = audio.sampleRate() > 0.0 ? audio.sampleRate() : 48000.0;
    const auto identifier = automixIds[index];
    juce::Component::SafePointer<MainComponent> safe (this);

    host->instantiateAsync (identifier, sr, 512,
        [this, safe, index, generation] (std::shared_ptr<juce::AudioPluginInstance> instance,
                                         juce::PluginDescription, juce::String error)
        {
            if (safe.getComponent() == nullptr || generation != automixGeneration)
                return;

            if (instance == nullptr)
            {
                automixFail ("Automix: could not load " + automixIds[index] + ": " + error);
                return;
            }

            automixInstances.push_back (std::move (instance));
            automixInstantiateStep (index + 1, generation);
        });
}

void MainComponent::automixMeasure (juce::WebBrowserComponent::NativeFunctionCompletion done)
{
    juce::Component::SafePointer<MainComponent> safe (this);

    projectIo.measureMixLufs ([safe] (bool ok, double lufs, const juce::String& message)
    {
        // Called on the export worker: marshal back before touching the WebView.
        juce::MessageManager::callAsync ([safe, ok, lufs, message]
        {
            if (safe.getComponent() == nullptr)
                return;

            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            o->setProperty ("ok", ok);
            o->setProperty ("lufs", ok ? lufs : 0.0);
            o->setProperty ("message", message);
            safe->webView->emitEventIfBrowserIsVisible ("automixMeasured", juce::var (o.get()));
        });
    });

    done (juce::var (true));   // accepted; the reading arrives on automixMeasured
}

void MainComponent::automixCaptureStems (double maxSeconds,
                                         juce::WebBrowserComponent::NativeFunctionCompletion done)
{
    // Stems are post-fader: capture the user's mix, not the last automix pass.
    if (automixActive)
    {
        undoPreviousAutomix();
        pushTracks();
        pushState();
    }

    juce::Component::SafePointer<MainComponent> safe (this);

    // 24 kHz mono 16-bit: the engine's analysis tops out below 11 kHz (the
    // de-esser band), and 60 s of representative windows stays ~3.8 MB of
    // base64 per stem event. Stems skip the master chain (see RenderOptions).
    constexpr double kStemRate = 24000.0;

    // Every callback runs on the export worker: marshal each to the message
    // thread and emit it there. Stems are sent as they finish, so neither side
    // holds more than one encoded stem for long.
    const auto emit = [safe] (const juce::String& id, juce::DynamicObject::Ptr o)
    {
        juce::MessageManager::callAsync ([safe, id, o]
        {
            if (safe.getComponent() != nullptr && safe->webView != nullptr)
                safe->webView->emitEventIfBrowserIsVisible (id, juce::var (o.get()));
        });
    };

    ProjectIoController::AutomixCaptureCallbacks callbacks;

    callbacks.progress = [emit] (int index, int count, const juce::String& name)
    {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("index", index);
        o->setProperty ("count", count);
        o->setProperty ("name", name);
        emit ("automixProgress", o);
    };

    callbacks.stem = [emit] (ProjectIoController::AutomixStem st, int index, int count)
    {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("index", index);
        o->setProperty ("count", count);
        o->setProperty ("hostTrack", st.hostTrack);
        o->setProperty ("isDrums", st.drumChannel >= 0);
        o->setProperty ("drumChannel", st.drumChannel);
        o->setProperty ("name", st.name);
        o->setProperty ("roleHint", st.roleHint);
        o->setProperty ("gain", st.gain);
        o->setProperty ("sampleRate", st.pcm.sampleRate);
        o->setProperty ("frames", st.pcm.frames);
        o->setProperty ("pcm16", st.pcm.pcm16Base64);
        emit ("automixStem", o);
    };

    callbacks.done = [emit] (ProjectIoController::AutomixCapture c)
    {
        juce::DynamicObject::Ptr summary = new juce::DynamicObject();
        summary->setProperty ("ok", c.ok);
        summary->setProperty ("cancelled", c.cancelled);
        summary->setProperty ("message", c.message);
        summary->setProperty ("count", c.stemCount);
        summary->setProperty ("bpm", c.bpm);
        summary->setProperty ("hostSampleRate", c.hostSampleRate);
        summary->setProperty ("masterGain", c.masterGain);
        summary->setProperty ("userMasterGain", c.userMasterGain);
        summary->setProperty ("seconds", c.seconds);
        summary->setProperty ("songSeconds", c.songSeconds);
        summary->setProperty ("windows", c.windows);
        emit ("automixCaptured", summary);
    };

    projectIo.captureAutomixStems (maxSeconds, kStemRate, std::move (callbacks));

    done (juce::var (true));   // accepted; stems arrive on automixStem / automixCaptured
}

void MainComponent::automixCancelCapture (juce::WebBrowserComponent::NativeFunctionCompletion done)
{
    projectIo.cancelAutomixCapture();
    done (juce::var (true));   // the capture answers on automixCaptured (cancelled)
}

void MainComponent::automixRevert (juce::WebBrowserComponent::NativeFunctionCompletion done)
{
    if (! automixActive || automixHost == nullptr)
    {
        notify (false, "Automix: nothing to revert.");
        done (juce::var (false));
        return;
    }

    const auto err = cs::automix::revertOverlayApply (automixReport, automixHost->ops());

    if (err.isEmpty())
    {
        automixActive = false;
        pushTracks();
        pushState();
    }

    notify (err.isEmpty(), err.isEmpty() ? "Automix reverted." : "Automix: " + err);
    done (juce::var (err.isEmpty()));
}
