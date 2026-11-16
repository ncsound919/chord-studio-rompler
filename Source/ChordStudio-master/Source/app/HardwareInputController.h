#pragma once

#include <atomic>

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "midi/MidiFeedback.h"
#include "midi/MidiMapper.h"

#include <array>
#include <deque>
#include <functional>

class CompositionController;
class ProgressionLibraryController;
class DrumMachineController;

// Hardware-input controller: the MPD226 control surface, the MIDI learn map
// and the performance state (pad mode, note repeat, banks, held pads). Eighth
// controller extracted out of MainComponent (ROADMAP Phase 1a, step 6a).
//
// Owns the MidiMapper plus the hardware member cluster and installs the mapper
// callbacks itself, so the MIDI plumbing lives in one place. It reaches the
// generators through the controller pointers supplied at construction (pad
// perform needs the progression/settings state; the drum banks need the drum
// controller) and reports UI/audio effects back through Callbacks -- including
// the debounced regenerate, which stays on MainComponent's timer because that
// is where the debounce lives.
class HardwareInputController
{
public:
    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushState;
        std::function<void()> pushTracks;
        std::function<void (int)> playPad;
        std::function<void()> exportMidi;
        std::function<void (const juce::String&, const juce::var&)> emitEvent;
        std::function<void()> markControlDirty;
    };

    HardwareInputController (juce::Component* owner,
                             cs::AudioEngine* engine,
                             CompositionController* composition,
                             ProgressionLibraryController* progression,
                             DrumMachineController* drums,
                             Callbacks callbacks);

    // Feeds the audio engine's MIDI filter. Must run on the MIDI/audio thread.
    bool processMidi (const juce::MidiMessage& message);

    void selectTrack (int index);
    int selectedTrack() const { return currentTrack; }
    int knobBank() const { return knobBankIndex; }

    void setPadMode (int mode);
    // Note repeat rate: 0..6 = 1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T, 1/32T.
    void setNoteRepeatDivision (int division);
    static int noteRepeatStepsPerBeat (int divisionIndex);
    // 16 Levels parameter: 1 velocity, 2 tune, 3 filter, 4 layer, 5 attack, 6 decay.
    void setSixteenLevelsMode (int mode);
    int sixteenLevelsMode() const { return sixteenLevelsModeIndex; }
    // Re-derives the MIDI thread's fast-path flags from message-thread state.
    // Call after anything that changes pad mode, pad perform or the map.
    void refreshFastPath();
    void setKnobBank (int bank);

    // Called when the drum controller triggers a pad programmatically, to keep
    // the selected-pad / last-velocity bookkeeping in one place.
    void notePadTriggered (int pad, float velocity);

    juce::var buildMidiMap() const;
    void applyMidiMapPatch (const juce::var& patch);
    void pushMidiMap();

    // Enable/disable a MIDI input device live (e.g. to silence a virtual port).
    void setInputEnabled (const juce::String& identifier, bool enabled);

    // Reset the mapping to a known preset: "mpd226" (factory) or "soundlab".
    void resetMidiMap (const juce::String& preset);

    // Optional LED feedback: light the pad that was hit on a MIDI output.
    void setLedFeedback (bool enabled);
    void setMidiOutput (const juce::String& identifier);

    void beginLearn (const juce::String& what);
    void cancelLearn();
    juce::String takeLearned() { return mapper.takeLearned(); }

    // Performance state folded into the UI state snapshot.
    int padMode() const { return padModeIndex; }
    bool noteRepeat() const { return noteRepeatOn.load(); }
    bool fullLevel() const { return fullLevelOn.load(); }
    bool sixteenLevel() const { return sixteenLevelOn; }
    int noteRepeatDivision() const { return noteRepeatDivisionIndex; }
    int selectedDrumPad() const { return currentDrumPad; }

    // The controller has 64 pads (banks A-D); page 1 shifts them to E-H so
    // all 128 program pads are playable from hardware.
    void setPadPage (int page) { padOffset = page > 0 ? cs::kHardwarePadCount : 0; }
    int padPage() const { return padOffset.load() > 0 ? 1 : 0; }

    // Message thread, ~30x/s: MPC Erase while playing removes a held pad's
    // hits as the playhead passes them.
    void transportTick();

private:
    void handlePad (int index, float velocity);
    void afterFastPadHit (int pad, float velocity, double hitTimeMs);
    void handlePadRelease (int index);
    void handleFunction (int index);
    void applyTrackFader (int faderIndex, float value);
    void applyKnob (int knobIndex, float value);
    void handleSwitch (int index);
    void handleTransport (int index);

    // --- MIDI monitor (diagnostics for the MPD panel) ---
    //
    // Written on the MIDI thread, read on the message thread. It deliberately
    // holds the raw MidiMessage and nothing else that allocates: MidiMessage is
    // a fixed-size byte array, so pushing one cannot allocate. The human-readable
    // text and the device name are formatted lazily in buildMidiMonitor() on the
    // message thread. Formatting here instead cost two heap allocations and two
    // spinlocks per incoming message (getMidiNoteName, String concatenation, the
    // engine's device-name lock) for a 64-entry diagnostics list.
    struct MidiMonitorEntry
    {
        juce::MidiMessage message;
        double timeStamp = 0.0;          // juce::Time::getMillisecondCounterHiRes
        bool mapped = false;
    };

    static juce::String midiMessageText (const juce::MidiMessage& message);
    void recordMidi (const juce::MidiMessage& message, bool mapped);
    juce::var buildMidiDevices() const;
    juce::var buildMidiMonitor() const;

    static constexpr int kMonitorCapacity = 64;

    mutable juce::SpinLock monitorLock;
    // Fixed-capacity ring, so a push never allocates and never moves a block.
    std::array<MidiMonitorEntry, kMonitorCapacity> monitor {};
    int monitorWrite = 0;

    juce::Component::SafePointer<juce::Component> owner;
    cs::AudioEngine* engine;
    CompositionController* composition;
    ProgressionLibraryController* progression;
    DrumMachineController* drums;
    Callbacks callbacks;

    cs::MidiMapper mapper;
    cs::MidiFeedback feedback;

    int currentTrack = 0;
    int faderBank = 0;
    int knobBankIndex = 0;
    int padModeIndex = 0;                 // 0 = chords, 1 = drums
    // Read on the MIDI thread by the drum fast path.
    std::atomic<bool> noteRepeatOn { false };
    std::atomic<bool> fullLevelOn { false };
    std::atomic<bool> drumFastPath { false };
    std::atomic<int> velocityCurveAtomic { 1 };
    bool sixteenLevelOn = false;
    int sixteenLevelsModeIndex = 1;       // velocity
    int noteRepeatDivisionIndex = 2;      // index into the division table (1/16)
    int currentDrumPad = 0;
    std::array<bool, cs::kDrumPadCount> padHeld {};
    std::array<float, cs::kDrumPadCount> lastPadVelocity {};
    bool eraseModeOn = false;
    std::atomic<int> padOffset { 0 };              // 0 or 64 (read on the MIDI thread)
    std::array<int, cs::kDrumPadCount> eraseLastStep {};
};
