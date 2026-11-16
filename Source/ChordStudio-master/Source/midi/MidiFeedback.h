#pragma once

#include <JuceHeader.h>

#include <utility>
#include <vector>

namespace cs
{
    // Optional visual feedback to a MIDI controller (pad LEDs). Off by default
    // and best-effort: LED conventions are device-specific, so this sends plain
    // note-on for "lit" and note-off for "off", which MPC-style pads (including
    // the MPD226) interpret as pad lighting with the note's velocity as
    // brightness.
    class MidiFeedback
    {
    public:
        MidiFeedback();

        void setEnabled (bool shouldEnable);
        bool isEnabled() const noexcept { return enabled; }

        // identifier from juce::MidiDeviceInfo; empty closes the port.
        void setOutput (const juce::String& identifier);
        juce::String outputIdentifier() const { return currentIdentifier; }

        void setChannel (int channel1Based) { channel = juce::jlimit (1, 16, channel1Based); }

        // Lights `note`, then turns it off after offMs.
        void flash (int note, int onVelocity = 100, int offMs = 140);

        void allOff();

        static juce::Array<juce::MidiDeviceInfo> outputs();

    private:
        struct OffTimer : juce::Timer
        {
            MidiFeedback* owner = nullptr;
            void timerCallback() override { if (owner != nullptr) owner->tickOffs(); }
        };

        void send (bool on, int note, int velocity);
        void tickOffs();

        std::unique_ptr<juce::MidiOutput> out;
        juce::String currentIdentifier;
        std::vector<std::pair<int, juce::uint32>> pending;   // note, off-at ms
        OffTimer offTimer;
        bool enabled = false;
        int channel = 1;
    };
}
