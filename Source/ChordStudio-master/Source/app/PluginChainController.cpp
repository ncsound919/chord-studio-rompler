// PluginChainController: VST3 hosting and the mixer chain, extracted from
// MainComponent. Async host/scan/dialog completions keep the exact behaviour
// of the originals, guarded on owner liveness.
#include "app/PluginChainController.h"
#include "app/MainComponentInternal.h"

#include <cmath>

using namespace csapp;

PluginChainController::PluginChainController (juce::Component* ownerComponent,
                                              cs::AudioEngine* engineToUse,
                                              Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);
}

void PluginChainController::shutdown()
{
    pluginWindows.closeAll();
}

void PluginChainController::pushChainAndState()
{
    if (callbacks.pushTracksAndState)
    {
        callbacks.pushTracksAndState();
        return;
    }

    // Hosts that only wired the older pair still get both events, at the old cost.
    if (callbacks.pushTracks)
        callbacks.pushTracks();

    if (callbacks.pushState)
        callbacks.pushState();
}

void PluginChainController::loadVst3 (int track)
{
    chooser = std::make_unique<juce::FileChooser> ("Load a VST3 into track " + juce::String (track + 1),
                                                   defaultVst3Folder(),
                                                   "*.vst3");

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this, ownerCopy = owner, track] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // Enumeration + instantiation run off the message thread
                              // (AudioEngine::loadPluginFromFileAsync). Doing them inline
                              // here froze every control for the whole load, because the
                              // FileChooser completion is itself delivered on the message
                              // thread and that thread also serves the whole WebView2 bridge.
                              callbacks.notify (true, "Loading " + file.getFileName() + "...");

                              engine->loadPluginFromFileAsync (track, file,
                                  [this, ownerCopy = owner, track, file]
                                  (const juce::String& error)
                                  {
                                      if (ownerCopy.getComponent() == nullptr)
                                          return;

                                      callbacks.pushTracks();

                                      if (error.isNotEmpty())
                                      {
                                          callbacks.notify (false, "Plugin load failed: " + error);
                                          return;
                                      }

                                      // Deliberately NOT opening the plugin's editor here.
                                      // PluginWindowManager::showFor() calls
                                      // createEditorAndMakeActive() -- third-party code that
                                      // commonly opens native windows and scans presets -- on
                                      // the message thread, so auto-opening it re-introduced
                                      // exactly the freeze the async load just removed.
                                      // ChainView's own "Show UI" button is the way in, which
                                      // is also the convention (Ableton and MPC do not pop a
                                      // plugin window on insert).
                                      callbacks.notify (true, "Loaded " + file.getFileName()
                                                            + " on track " + juce::String (track + 1));
                                  });
                          });
}

void PluginChainController::showInstrument (int track)
{
    showSlotUI ("instrument", track, 0);
}

juce::String PluginChainController::slotWindowKey (const juce::String& scope, int trackIndex, int index) const
{
    if (scope == "master")
        return "m" + juce::String (index);

    if (scope == "instrument")
        return "t" + juce::String (trackIndex) + "i";

    if (scope == "submix")
        return "s" + juce::String (trackIndex) + "e" + juce::String (index);

    return "t" + juce::String (trackIndex) + "e" + juce::String (index);
}

void PluginChainController::closeTrackWindows (int trackIndex)
{
    const auto prefix = "t" + juce::String (trackIndex);

    pluginWindows.closeFor (prefix + "i");

    for (int i = 0; i < cs::Track::kMaxInserts; ++i)
        pluginWindows.closeFor (prefix + "e" + juce::String (i));
}

void PluginChainController::closeScopeWindows (const juce::String& scope, int trackIndex)
{
    if (scope == "master")
    {
        for (int i = 0; i < cs::Track::kMaxInserts; ++i)
            pluginWindows.closeFor (slotWindowKey ("master", 0, i));
    }
    else if (scope == "instrument")
    {
        pluginWindows.closeFor (slotWindowKey ("instrument", trackIndex, 0));
    }
    else if (scope == "submix")
    {
        for (int i = 0; i < cs::Track::kMaxInserts; ++i)
            pluginWindows.closeFor (slotWindowKey ("submix", trackIndex, i));
    }
    else
    {
        closeTrackWindows (trackIndex);
    }
}

void PluginChainController::scan()
{
    if (engine->plugins() == nullptr)
    {
        callbacks.notify (false, "Plugin host unavailable.");
        // The UI set its scan latch optimistically; clear it from the
        // authoritative state (no scan-progress event will follow this path).
        callbacks.pushState();
        return;
    }

    callbacks.notify (true, "Scanning VST3 plugins...");
    engine->plugins()->scanVst3Async ([this, ownerCopy = owner] (const juce::String& current, float progress, bool finished)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        auto* o = new juce::DynamicObject();
        o->setProperty ("current", current);
        o->setProperty ("progress", (double) progress);
        o->setProperty ("finished", finished);

        // Only ship the catalogue on the final event. Building it is O(plugins)
        // allocations (a DynamicObject per plugin) and an event fires per scanned
        // file; rebuilding it for every file was the scan's dominant cost. The UI
        // keeps its previous list during the scan and polls the authoritative
        // copy on a 2 s timer, so nothing is lost.
        if (finished && engine->plugins() != nullptr)
            o->setProperty ("catalog", engine->plugins()->catalogToVar());

        callbacks.emitScan (juce::var (o));

        if (finished)
            callbacks.notify (true, "Plugin scan complete.");
    });
}

void PluginChainController::loadInstrumentFromCatalog (int trackIndex, const juce::String& pluginID)
{
    callbacks.notify (true, "Loading instrument...");

    engine->loadInstrumentAsync (trackIndex, pluginID, [this, ownerCopy = owner, trackIndex] (juce::String error)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        if (error.isNotEmpty())
        {
            callbacks.notify (false, "Instrument load failed: " + error);
            return;
        }

        pushChainAndState();
        pluginWindows.showFor (slotWindowKey ("instrument", trackIndex, 0),
                               engine->trackProcessor (trackIndex));
        callbacks.notify (true, "Instrument loaded on track " + juce::String (trackIndex + 1));
    });
}

void PluginChainController::addInsertFromCatalog (int trackIndex, const juce::String& pluginID)
{
    engine->addInsertAsync (trackIndex, pluginID, [this, ownerCopy = owner, trackIndex] (juce::String error)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        if (error.isNotEmpty())
        {
            callbacks.notify (false, "Insert load failed: " + error);
            return;
        }

        pushChainAndState();

        const int last = engine->tracks[(size_t) trackIndex].numInserts() - 1;

        // Only open an editor when there is genuinely a slot to show. A stale
        // index here would open the previously installed plugin's window.
        if (juce::isPositiveAndBelow (last, engine->tracks[(size_t) trackIndex].numInserts()))
            pluginWindows.showFor (slotWindowKey ("insert", trackIndex, last),
                                   engine->insertProcessor (trackIndex, last));

        callbacks.notify (true, "Insert added to track " + juce::String (trackIndex + 1));
    });
}

void PluginChainController::addMasterInsertFromCatalog (const juce::String& pluginID)
{
    engine->addMasterInsertAsync (pluginID, [this, ownerCopy = owner] (juce::String error)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        if (error.isNotEmpty())
        {
            callbacks.notify (false, "Master insert load failed: " + error);
            return;
        }

        pushChainAndState();
        callbacks.notify (true, "Master insert added");
    });
}

void PluginChainController::setChannelRouting (int trackIndex, int sourceChannel, int sourceBus, int outputBus)
{
    engine->setChannelRouting (trackIndex, sourceChannel, sourceBus, outputBus);
    callbacks.pushTracks();
}

void PluginChainController::addSubmixInsertFromCatalog (int submix, const juce::String& pluginID)
{
    engine->addSubmixInsertAsync (submix, pluginID, [this, ownerCopy = owner, submix] (juce::String error)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        if (error.isNotEmpty())
        {
            callbacks.notify (false, "Submix insert load failed: " + error);
            return;
        }

        pushChainAndState();

        const int last = engine->numSubmixInserts (submix) - 1;

        if (juce::isPositiveAndBelow (last, engine->numSubmixInserts (submix)))
            pluginWindows.showFor (slotWindowKey ("submix", submix, last),
                                   engine->submixInsertProcessor (submix, last));

        callbacks.notify (true, "Submix " + juce::String (submix + 1) + " insert added");
    });
}

void PluginChainController::removeSubmixSlot (int submix, int index)
{
    engine->removeSubmixInsert (submix, index);
    // Removing a middle insert shifts the later ones down, so close every
    // window for the submix (a lone closeFor leaves shifted editors orphaned).
    closeScopeWindows ("submix", submix);
    pushChainAndState();
}

void PluginChainController::setSubmixLevel (int submix, double gain, double pan)
{
    if (juce::isPositiveAndBelow (submix, cs::AudioEngine::kNumSubmixes))
    {
        // jlimit lets NaN/Inf through (both comparisons are false), so reject
        // non-finite input instead of writing mix-poisoning state.
        engine->submixGain[(size_t) submix] = std::isfinite (gain) ? (float) juce::jlimit (0.0, 1.5, gain) : 1.0f;
        engine->submixPan[(size_t) submix] = std::isfinite (pan) ? (float) juce::jlimit (0.0, 1.0, pan) : 0.5f;
    }

    callbacks.pushTracks();
}

void PluginChainController::removeSlot (const juce::String& scope, int trackIndex, int index)
{
    if (scope == "master")
    {
        engine->removeMasterInsert (index);
        pluginWindows.closeFor (slotWindowKey ("master", trackIndex, index));
    }
    else if (scope == "instrument")
    {
        if (juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
            engine->tracks[(size_t) trackIndex].clearInstrument();

        pluginWindows.closeFor (slotWindowKey ("instrument", trackIndex, 0));
    }
    else if (scope == "submix")
    {
        // A submix slot must edit the submix chain. Without this branch the
        // call fell through to engine->removeInsert and silently destroyed a
        // plugin on track `trackIndex` instead.
        engine->removeSubmixInsert (trackIndex, index);
        closeScopeWindows ("submix", trackIndex);
    }
    else
    {
        engine->removeInsert (trackIndex, index);
        closeTrackWindows (trackIndex);
    }

    pushChainAndState();
}

void PluginChainController::moveSlot (const juce::String& scope, int trackIndex, int from, int to)
{
    if (scope == "master")
        engine->moveMasterInsert (from, to);
    else if (scope == "submix")
        engine->moveSubmixInsert (trackIndex, from, to);
    else
        engine->moveInsert (trackIndex, from, to);

    closeScopeWindows (scope, trackIndex);
    pushChainAndState();
}

void PluginChainController::setSlotBypass (const juce::String& scope, int trackIndex, int index, bool bypass)
{
    if (scope == "master")
    {
        engine->setMasterInsertBypass (index, bypass);
    }
    else if (scope == "submix")
    {
        engine->setSubmixInsertBypass (trackIndex, index, bypass);
    }
    else if (juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
    {
        if (scope == "instrument")
            engine->tracks[(size_t) trackIndex].setInstrumentBypass (bypass);
        else
            engine->tracks[(size_t) trackIndex].setInsertBypass (index, bypass);
    }

    callbacks.pushTracks();
}

void PluginChainController::showSlotUI (const juce::String& scope, int trackIndex, int index)
{
    juce::AudioProcessor* processor = nullptr;

    if (scope == "master")
        processor = engine->masterInsertProcessor (index);
    else if (scope == "instrument")
        processor = engine->trackProcessor (trackIndex);
    else if (scope == "submix")
        processor = engine->submixInsertProcessor (trackIndex, index);
    else
        processor = engine->insertProcessor (trackIndex, index);

    if (processor == nullptr)
    {
        callbacks.notify (false, "No plugin in that slot.");
        return;
    }

    pluginWindows.showFor (slotWindowKey (scope, trackIndex, index), processor);
}

juce::var PluginChainController::chainState() const
{
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> tracksVar;

    for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
    {
        auto* t = new juce::DynamicObject();
        t->setProperty ("index", i);

        auto* slot = engine->tracks[(size_t) i].instrumentSlot();

        if (slot != nullptr && ! slot->isEmpty())
        {
            auto* inst = new juce::DynamicObject();
            inst->setProperty ("name", slot->name());
            inst->setProperty ("identifier", slot->identifier());
            inst->setProperty ("bypass", slot->isBypassed());
            inst->setProperty ("latency", slot->latencySamples());
            t->setProperty ("instrument", juce::var (inst));
        }
        else
        {
            t->setProperty ("instrument", juce::var());
        }

        juce::Array<juce::var> insertsVar;

        for (int s = 0; s < engine->tracks[(size_t) i].numInserts(); ++s)
        {
            if (auto* ins = engine->tracks[(size_t) i].insertSlot (s))
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("name", ins->name());
                o->setProperty ("identifier", ins->identifier());
                o->setProperty ("bypass", ins->isBypassed());
                o->setProperty ("latency", ins->latencySamples());
                insertsVar.add (juce::var (o));
            }
        }

        t->setProperty ("inserts", juce::var (insertsVar));
        t->setProperty ("sourceChannel", engine->tracks[(size_t) i].sourceChannel.load());
        t->setProperty ("sourceBus", engine->tracks[(size_t) i].sourceBus.load());
        t->setProperty ("outputBus", engine->tracks[(size_t) i].outputBus.load());
        tracksVar.add (juce::var (t));
    }

    root->setProperty ("tracks", juce::var (tracksVar));

    juce::Array<juce::var> masterVar;

    for (int i = 0; i < engine->numMasterInserts(); ++i)
    {
        if (auto* ins = engine->masterInsertSlot (i))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", ins->name());
            o->setProperty ("identifier", ins->identifier());
            o->setProperty ("bypass", ins->isBypassed());
            o->setProperty ("latency", ins->latencySamples());
            masterVar.add (juce::var (o));
        }
    }

    root->setProperty ("master", juce::var (masterVar));

    juce::Array<juce::var> submixVar;

    for (int s = 0; s < cs::AudioEngine::kNumSubmixes; ++s)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("index", s);
        o->setProperty ("gain", (double) engine->submixGain[(size_t) s].load());
        o->setProperty ("pan", (double) engine->submixPan[(size_t) s].load());

        juce::Array<juce::var> inserts;

        for (int i = 0; i < engine->numSubmixInserts (s); ++i)
        {
            if (auto* ins = engine->submixInsertSlot (s, i))
            {
                auto* d = new juce::DynamicObject();
                d->setProperty ("name", ins->name());
                d->setProperty ("identifier", ins->identifier());
                d->setProperty ("bypass", ins->isBypassed());
                d->setProperty ("latency", ins->latencySamples());
                inserts.add (juce::var (d));
            }
        }

        o->setProperty ("inserts", juce::var (inserts));
        submixVar.add (juce::var (o));
    }

    root->setProperty ("submixes", juce::var (submixVar));
    root->setProperty ("masterLatency", 0);

    return juce::var (root);
}
