#pragma once

#include <JuceHeader.h>
#include <array>
#include <map>
#include <vector>

namespace romp
{
    struct BandMemberState
    {
        juce::String instanceId;
        juce::String bandId = "Default";
        juce::String role = "keys";       // keys, bass, pads, lead, guitar, strings, drums
        juce::String instrument = "Rompler";
        bool isLeader = false;
        bool followBand = true;
        double lastSeenMs = 0.0;

        // Shared musical state
        bool hasChord = false;
        int keyRoot = 0;
        int keyScale = 0;
        int styleIndex = 0;
        int currentStep = 0;
        int length = 8;
        juce::String detectedSymbol;
        juce::var progression; // chord snapshot var
    };

    struct BandSnapshot
    {
        juce::String bandId;
        juce::String selfId;
        std::vector<BandMemberState> members;
        bool hasLeader = false;
        BandMemberState leader;
    };

    class BandCoordinator
    {
    public:
        static BandCoordinator& getInstance();

        void registerOrUpdate (const BandMemberState& state);
        void unregister (const juce::String& instanceId);
        BandSnapshot getSnapshot (const juce::String& bandId, const juce::String& selfId) const;
        BandMemberState getLeaderState (const juce::String& bandId) const;
        void setLeader (const juce::String& bandId, const juce::String& instanceId);

    private:
        BandCoordinator() = default;
        mutable juce::CriticalSection lock;
        std::map<juce::String, BandMemberState> members; // instanceId -> state
    };
}