#include "audio/OverlayApplier.h"

#include "audio/AudioEngine.h"
#include "audio/Track.h"

namespace cs::automix
{
    EngineOverlayHost::EngineOverlayHost (cs::AudioEngine& engineToUse,
                                          std::vector<std::shared_ptr<juce::AudioPluginInstance>> instancesToUse)
        : engine (engineToUse), instances (std::move (instancesToUse))
    {
    }

    std::shared_ptr<juce::AudioPluginInstance> EngineOverlayHost::takeInstance()
    {
        if (cursor < instances.size())
            return instances[cursor++];

        return nullptr;
    }

    OverlayHostOps EngineOverlayHost::ops()
    {
        OverlayHostOps ops;

        ops.addTrackInsert = [this] (int trackIndex, const juce::String&, const OverlayInstance&,
                                     const OverlayHostOps::ConfigureInsert& configure,
                                     juce::AudioProcessor*& out) -> juce::String
        {
            out = nullptr;
            auto instance = takeInstance();

            if (instance == nullptr)
                return "no instance supplied for this load op";

            juce::PluginDescription desc;
            instance->fillInPluginDescription (desc);

            // Settings + identity land before the audio thread can see the plugin.
            if (configure)
                configure (*instance);

            if (const auto err = engine.addTrackInsertInstance (trackIndex, instance, desc); err.isNotEmpty())
                return err;

            out = engine.insertProcessor (trackIndex, engine.tracks[(size_t) trackIndex].numInserts() - 1);
            added.push_back ({ trackIndex, out });
            return {};
        };

        ops.addSubmixInsert = [this] (int submix, const juce::String&, const OverlayInstance&,
                                      const OverlayHostOps::ConfigureInsert& configure,
                                      juce::AudioProcessor*& out) -> juce::String
        {
            out = nullptr;
            auto instance = takeInstance();

            if (instance == nullptr)
                return "no instance supplied for this load op";

            juce::PluginDescription desc;
            instance->fillInPluginDescription (desc);

            // Settings + identity land before the audio thread can see the plugin.
            if (configure)
                configure (*instance);

            if (! engine.addSubmixInsertForTest (submix, instance, desc))
                return "submix insert rejected (index or chain full)";

            out = engine.submixInsertProcessor (submix, engine.numSubmixInserts (submix) - 1);
            added.push_back ({ -2 - submix, out });
            return {};
        };

        ops.addMasterInsert = [this] (const juce::String&, const OverlayInstance&,
                                      const OverlayHostOps::ConfigureInsert& configure,
                                      juce::AudioProcessor*& out) -> juce::String
        {
            out = nullptr;
            auto instance = takeInstance();

            if (instance == nullptr)
                return "no instance supplied for this load op";

            juce::PluginDescription desc;
            instance->fillInPluginDescription (desc);

            // Settings + identity land before the audio thread can see the plugin.
            if (configure)
                configure (*instance);

            if (! engine.addMasterInsertForTest (instance, desc))
                return "master insert rejected (chain full)";

            // The insert is appended at the end of the chain, so the new
            // processor is the last slot, not slot 0 (slot 0 is whatever was
            // already there, e.g. the ChannelStrip this plan added first).
            out = engine.masterInsertProcessor (engine.numMasterInserts() - 1);
            added.push_back ({ -1, out });
            return out != nullptr ? juce::String() : juce::String ("master insert added but not found");
        };

        ops.setTrackGainPan = [this] (int trackIndex, double gainLinear, double pan01)
        {
            if (! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
                return;

            auto& t = engine.tracks[(size_t) trackIndex];
            t.gain = (float) juce::jlimit (0.0, 1.5, gainLinear);
            t.pan = (float) juce::jlimit (0.0, 1.0, pan01);
        };

        ops.setTrackRouting = [this] (int trackIndex, int outputSubmix)
        {
            if (! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
                return;

            engine.tracks[(size_t) trackIndex].outputBus =
                (outputSubmix >= 0 && outputSubmix < cs::AudioEngine::kNumSubmixes) ? outputSubmix : -1;
        };

        ops.setSubmixGainPan = [this] (int submix, double gainLinear, double pan01)
        {
            if (! juce::isPositiveAndBelow (submix, cs::AudioEngine::kNumSubmixes))
                return;

            engine.submixGain[(size_t) submix] = (float) juce::jlimit (0.0, 1.5, gainLinear);
            engine.submixPan[(size_t) submix] = (float) juce::jlimit (0.0, 1.0, pan01);
        };

        ops.setTrackDuck = [this] (int trackIndex, const cs::DuckSettings& d)
        {
            if (juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
                engine.tracks[(size_t) trackIndex].setDuck (d);
        };

        ops.setDrumChannels = [this] (const std::vector<OverlayDrumChannel>& channels)
        {
            // One program edit: one drum undo step, one snapshot to the audio thread.
            auto program = engine.drums().programCopy();

            for (const auto& dc : channels)
            {
                if (! juce::isPositiveAndBelow (dc.channel, cs::kDrumChannelCount))
                    continue;

                program.channels[dc.channel].volume = (float) juce::jlimit (0.0, 2.0, dc.gainLinear);
                program.channels[dc.channel].pan = (float) juce::jlimit (0.0, 1.0, dc.pan01);
                program.channels[dc.channel].outputSubmix =
                    (dc.outputSubmix >= 0 && dc.outputSubmix < cs::AudioEngine::kNumSubmixes)
                        ? dc.outputSubmix : -1;
            }

            engine.drums().setProgram (program);
        };

        ops.setMasterGain = [this] (double gainLinear)
        {
            engine.masterGain = (float) juce::jlimit (0.0, 2.0, gainLinear);
        };

        ops.removeAddedInserts = [this]() { return removeAdded(); };

        ops.captureState = [this] () -> juce::var
        {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            juce::Array<juce::var> gains, pans, buses;

            for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
            {
                gains.add (engine.tracks[(size_t) i].gain.load());
                pans.add (engine.tracks[(size_t) i].pan.load());
                buses.add (engine.tracks[(size_t) i].outputBus.load());
            }

            juce::Array<juce::var> subGains, subPans;

            for (int s = 0; s < cs::AudioEngine::kNumSubmixes; ++s)
            {
                subGains.add (engine.submixGain[(size_t) s].load());
                subPans.add (engine.submixPan[(size_t) s].load());
            }

            o->setProperty ("gains", gains);
            o->setProperty ("pans", pans);
            o->setProperty ("buses", buses);
            o->setProperty ("submixGains", subGains);
            o->setProperty ("submixPans", subPans);
            o->setProperty ("masterGain", engine.masterGain.load());

            // Ducking per track: [key, depth, threshold, attack, release], plus
            // the track key beside it (a separate array so older readers of
            // "ducks" keep working).
            juce::Array<juce::var> ducks, duckTracks;

            for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
            {
                const auto d = engine.tracks[(size_t) i].duckSettings();
                ducks.add (juce::var (juce::Array<juce::var> { d.keyChannel, d.depthDb, d.thresholdDb, d.attackMs, d.releaseMs }));
                duckTracks.add (d.keyTrack);
            }

            o->setProperty ("ducks", ducks);
            o->setProperty ("duckTracks", duckTracks);

            const auto program = engine.drums().programCopy();
            juce::Array<juce::var> drumVolumes, drumPans, drumRoutes;

            for (int c = 0; c < cs::kDrumChannelCount; ++c)
            {
                drumVolumes.add (program.channels[c].volume);
                drumPans.add (program.channels[c].pan);
                drumRoutes.add (program.channels[c].outputSubmix);
            }

            o->setProperty ("drumVolumes", drumVolumes);
            o->setProperty ("drumPans", drumPans);
            o->setProperty ("drumRoutes", drumRoutes);
            return juce::var (o.get());
        };

        ops.restoreState = [this] (const juce::var& snapshot)
        {
            auto* o = snapshot.getDynamicObject();

            if (o == nullptr)
                return;

            const auto* gains = o->getProperty ("gains").getArray();
            const auto* pans = o->getProperty ("pans").getArray();
            const auto* buses = o->getProperty ("buses").getArray();

            for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
            {
                auto& t = engine.tracks[(size_t) i];

                if (gains != nullptr && i < gains->size()) t.gain = (float) (double) (*gains)[i];
                if (pans != nullptr && i < pans->size()) t.pan = (float) (double) (*pans)[i];
                if (buses != nullptr && i < buses->size()) t.outputBus = (int) (*buses)[i];
            }

            const auto* subGains = o->getProperty ("submixGains").getArray();
            const auto* subPans = o->getProperty ("submixPans").getArray();

            for (int s = 0; s < cs::AudioEngine::kNumSubmixes; ++s)
            {
                if (subGains != nullptr && s < subGains->size()) engine.submixGain[(size_t) s] = (float) (double) (*subGains)[s];
                if (subPans != nullptr && s < subPans->size()) engine.submixPan[(size_t) s] = (float) (double) (*subPans)[s];
            }

            if (o->hasProperty ("masterGain"))
                engine.masterGain = (float) (double) o->getProperty ("masterGain");

            const auto* duckTracks = o->getProperty ("duckTracks").getArray();

            if (const auto* ducks = o->getProperty ("ducks").getArray())
                for (int i = 0; i < cs::AudioEngine::kNumTracks && i < ducks->size(); ++i)
                    if (const auto* d = (*ducks)[i].getArray(); d != nullptr && d->size() == 5)
                    {
                        cs::DuckSettings s;
                        s.keyChannel = (int) (*d)[0];
                        s.depthDb = (float) (double) (*d)[1];
                        s.thresholdDb = (float) (double) (*d)[2];
                        s.attackMs = (float) (double) (*d)[3];
                        s.releaseMs = (float) (double) (*d)[4];

                        if (duckTracks != nullptr && i < duckTracks->size())
                            s.keyTrack = (int) (*duckTracks)[i];

                        engine.tracks[(size_t) i].setDuck (s);
                    }

            const auto* drumVolumes = o->getProperty ("drumVolumes").getArray();
            const auto* drumPans = o->getProperty ("drumPans").getArray();
            const auto* drumRoutes = o->getProperty ("drumRoutes").getArray();

            if (drumVolumes != nullptr && drumPans != nullptr)
            {
                auto program = engine.drums().programCopy();
                bool changed = false;

                for (int c = 0; c < cs::kDrumChannelCount && c < drumVolumes->size() && c < drumPans->size(); ++c)
                {
                    const auto v = (float) (double) (*drumVolumes)[c];
                    const auto p = (float) (double) (*drumPans)[c];
                    const auto r = drumRoutes != nullptr && c < drumRoutes->size()
                                       ? (int) (*drumRoutes)[c] : -1;
                    const auto route = (r >= 0 && r < cs::AudioEngine::kNumSubmixes) ? r : -1;
                    changed = changed || v != program.channels[c].volume || p != program.channels[c].pan
                              || route != program.channels[c].outputSubmix;
                    program.channels[c].volume = v;
                    program.channels[c].pan = p;
                    program.channels[c].outputSubmix = route;
                }

                if (changed)
                    engine.drums().setProgram (program);
            }
        };

        return ops;
    }

    juce::String EngineOverlayHost::removeAdded()
    {
        // Found by processor, not slot: the user may have reordered or removed
        // some since. One already removed by hand is simply gone.
        for (auto it = added.rbegin(); it != added.rend(); ++it)
        {
            if (it->processor == nullptr)
                continue;

            if (it->where >= 0)
            {
                for (int i = engine.tracks[(size_t) it->where].numInserts(); --i >= 0;)
                    if (engine.insertProcessor (it->where, i) == it->processor)
                    { engine.removeInsert (it->where, i); break; }
            }
            else if (it->where == -1)
            {
                for (int i = engine.numMasterInserts(); --i >= 0;)
                    if (engine.masterInsertProcessor (i) == it->processor)
                    { engine.removeMasterInsert (i); break; }
            }
            else
            {
                const int submix = -2 - it->where;

                for (int i = engine.numSubmixInserts (submix); --i >= 0;)
                    if (engine.submixInsertProcessor (submix, i) == it->processor)
                    { engine.removeSubmixInsert (submix, i); break; }
            }
        }

        added.clear();
        return {};
    }

    OverlayApplyReport EngineOverlayHost::apply (const OverlayApplyPlan& plan)
    {
        return executeOverlayApply (plan, ops());
    }
}
