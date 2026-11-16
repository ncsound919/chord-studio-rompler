#pragma once

#include <JuceHeader.h>

#include <memory>
#include <vector>

#include "audio/OverlaySession.h"

namespace cs { class AudioEngine; }

namespace cs::automix
{
    // Binds the plan executor to a live AudioEngine.
    //
    // The caller instantiates the plan's plugins first (see planLoadOrder /
    // PluginHost::instantiateAsync) and hands them over in that order; apply()
    // then walks the plan: adds each insert, applies and verifies its state,
    // pushes the track identity, and sets gain/pan/routing.
    //
    // captureState/restoreState snapshot the mixer state (track gain, pan,
    // output bus, submix gain/pan, master gain), and removeAddedInserts unloads
    // exactly the inserts this host added (found by processor, wherever they
    // sit now), so a revert undoes the whole apply and a re-apply does not
    // stack a second chain on top of the first.
    class EngineOverlayHost
    {
    public:
        EngineOverlayHost (cs::AudioEngine& engine,
                           std::vector<std::shared_ptr<juce::AudioPluginInstance>> instances);

        // The host operations bound to this engine. Exposed so a caller can hold
        // them for a later revertOverlayApply(report, ops).
        OverlayHostOps ops();

        OverlayApplyReport apply (const OverlayApplyPlan& plan);

    private:
        std::shared_ptr<juce::AudioPluginInstance> takeInstance();
        juce::String removeAdded();

        // Inserts added by this host: -1 = master, -2 - n = submix n, >= 0 = track.
        struct Added { int where; const juce::AudioProcessor* processor; };
        std::vector<Added> added;

        cs::AudioEngine& engine;
        std::vector<std::shared_ptr<juce::AudioPluginInstance>> instances;
        size_t cursor = 0;
    };
}
