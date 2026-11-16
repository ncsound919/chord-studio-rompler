#pragma once

#include <JuceHeader.h>
#include "MidiMapData.h"
#include <atomic>
#include <functional>

namespace cs
{
    // Turns raw MPD226 (or any) MIDI into app-level control events, and supports
    // per-control learn. Callbacks fire on the MIDI input thread -- callers must
    // marshal to the message thread.
    class MidiMapper
    {
    public:
        MidiMapper() = default;

        // Returns true if the message was consumed as a mapped control.
        bool process (const juce::MidiMessage& message);

        std::function<void (int, float)> onPad;   // index, velocity 0..1
        std::function<void (int)> onPadRelease;
        std::function<void (int, float)> onFader;
        std::function<void (int, float)> onKnob;
        std::function<void (int)> onSwitch;
        std::function<void (int)> onTransport;
        std::function<void (int)> onFunction;     // note repeat, full level, ...

        // Message thread: read the map (the message thread is its only writer).
        const MidiMapData& map() const { return data; }

        // Message thread: change the map. The MIDI thread reads a copy taken
        // under dataLock, so an edit (or a learn) can never tear a lookup that
        // is in flight -- the old code wrote the arrays in place while
        // process() read them.
        template <typename Fn>
        void edit (Fn&& fn)
        {
            MidiMapData next = data;
            fn (next);
            const juce::SpinLock::ScopedLockType sl (dataLock);
            data = next;
        }

        void load();
        void save();

        // target examples: "pad3", "fader1", "knob0", "switch2", "transport0", "channel"
        //
        // Learn is driven from the message thread but resolved on the MIDI
        // thread. Only the captured message crosses between them -- the map
        // itself is never written from the MIDI thread, because the message
        // thread reads it (buildMidiMap) and saving it is file I/O.
        void startLearn (const juce::String& target);
        void cancelLearn();
        bool isLearning() const { return learning.load(); }

        // Message thread: applies a captured learn message to the map, saves it,
        // and returns the target that was learned (empty if nothing is pending).
        // Call this from a timer -- MainComponent already polls takeLearned().
        juce::String takeLearned();

    private:
        static bool applyLearn (MidiMapData& data, const juce::String& target, const juce::MidiMessage& message);
        juce::File file() const;

        MidiMapData data;
        juce::SpinLock dataLock;   // guards `data` against the MIDI thread's copy

        // Written by the message thread, read by the MIDI thread.
        std::atomic<bool> learning { false };

        // The MIDI thread publishes the captured message here and flips
        // `captured`; the message thread consumes it. A single slot is enough:
        // learn ends at the first matching message.
        juce::MidiMessage capturedMessage;
        std::atomic<bool> captured { false };

        // Message thread only.
        juce::String learnTarget;
    };
}
