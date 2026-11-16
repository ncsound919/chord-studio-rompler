#pragma once

// Uniform "Sync" section for the overlay FX family.
//
// Every tempo-dependent plugin adds the same three parameters and asks the same
// section for its clock, so the family behaves identically wherever it is used:
//
//   Sync Group   Off, or 1..8. Instances sharing a group share one clock.
//   Sync Source  Host     — the plugin follows the host playhead (default).
//                Linked   — the plugin follows the group leader over ChordSync.
//                Internal — a fixed tempo, for hosts with no playhead at all.
//   Sync Tempo   the internal tempo (20..300 BPM).
//
// "Linked" is what makes several instances move together: one of them (the one
// that joined the group first) publishes tempo and musical position, the rest
// read it. There is no extra sync plugin to load and nothing to configure on the
// host side.

#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>

#include "chordsync/ChordSync.h"
#include "fx/Params.h"

namespace fx::sync
{
    inline constexpr const char* groupId  = "syncGroup";
    inline constexpr const char* sourceId = "syncSource";
    inline constexpr const char* tempoId  = "syncTempo";

    inline juce::StringArray groupNames()
    {
        juce::StringArray names { "Off" };

        for (int g = 0; g < chordsync::maxGroups; ++g)
            names.add ("Group " + juce::String (g + 1));

        return names;
    }

    inline juce::StringArray sourceNames()
    {
        return { "Host", "Linked", "Internal" };
    }

    // Appends the three parameters. Append-only, like every other section.
    inline void addParameters (juce::AudioProcessorValueTreeState::ParameterLayout& layout)
    {
        params::makeChoice (layout, groupId, "Sync Group", groupNames(), 0);
        params::makeChoice (layout, sourceId, "Sync Source", sourceNames(), 0);
        params::makeFloat  (layout, tempoId, "Sync Tempo", 20.0f, 300.0f, 120.0f, 1.0f, "BPM");
    }

    // 0 = Off, 1..maxGroups = group index + 1.
    inline int groupIndex (float paramValue) noexcept
    {
        const int v = (int) std::lround (paramValue);
        return juce::jlimit (0, chordsync::maxGroups, v);
    }

    inline chordsync::Source source (float paramValue) noexcept
    {
        switch ((int) std::lround (paramValue))
        {
            case 1:  return chordsync::Source::shared;
            case 2:  return chordsync::Source::internal;
            default: return chordsync::Source::host;
        }
    }

    // One per processor. Holds no allocation and does no I/O on the audio thread
    // once the group is attached.
    class Section
    {
    public:
        void prepare (double sampleRate) noexcept
        {
            sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        }

        // Call at the top of processBlock, before reading bpm()/ppq().
        void beginBlock (juce::AudioProcessor& processor,
                         int groupParamValue,
                         chordsync::Source sourceMode,
                         double internalBpm) noexcept
        {
            // Cheap when the group has not changed; attaches/detaches when it has,
            // so the parameter can be automated without a restart.
            clock.prepare (sr, groupParamValue - 1);
            clock.update (chordsync::readHostTransport (processor, sr), sourceMode, internalBpm);
        }

        // Call once at the end of the block.
        void endBlock (int numSamples) noexcept { clock.advance (numSamples); }

        double bpm() const noexcept { return clock.bpm(); }
        double ppq() const noexcept { return clock.ppq(); }
        bool playing() const noexcept { return clock.playing(); }

        bool linked() const noexcept { return clock.linked(); }
        bool leading() const noexcept { return clock.isLeader(); }
        int participants() const noexcept { return clock.participantCount(); }
        int group() const noexcept { return clock.group(); }

        // Musical helpers, so every plugin converts note values the same way.
        double samplesPerBeat() const noexcept { return sr * 60.0 / (bpm() > 1.0 ? bpm() : 120.0); }
        double beatsToSamples (double beats) const noexcept { return beats * samplesPerBeat(); }
        double secondsPerBeat() const noexcept { return 60.0 / (bpm() > 1.0 ? bpm() : 120.0); }

        const chordsync::Clock& clockRef() const noexcept { return clock; }

    private:
        chordsync::Clock clock;
        double sr { 48000.0 };
    };
}
