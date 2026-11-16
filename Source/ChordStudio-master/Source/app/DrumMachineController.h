#pragma once

#include "audio/SampleChopper.h"

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "audio/SampleLibrary.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>

// Drum machine controller: the MPC-style drum program, per-pad/per-channel
// settings, the step sequencer and the kit/program/MIDI file interchange.
// Seventh controller extracted out of MainComponent (ROADMAP Phase 1a, step 5,
// the biggest single block).
//
// The kit and pattern data already live in the AudioEngine's DrumEngine, so
// this controller owns the drum behaviour and file state rather than a second
// copy of the data: it operates on the engine supplied at construction and
// reads the sample library through the pointer supplied at construction (the
// two settled access patterns). Everything UI-ish (toasts, the drumsChanged /
// drumStep events, the state push after a load) comes back through Callbacks.
//
// Hardware-only bookkeeping (the selected pad and its last velocity) is not
// owned here -- the controller reports pad triggers back through
// onPadTriggered so the not-yet-extracted hardware handler can update its own
// state, exactly as the original triggerDrumPad did.
class DrumMachineController
{
public:
    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushState;
        std::function<void (const juce::var&)> emitDrums;
        std::function<void (int step)> emitDrumStep;
        std::function<void (int pad, float velocity)> onPadTriggered;
        std::function<double()> tempo;
        // Sampler input status/levels ("inputSampler" event). Optional.
        std::function<void (const juce::var&)> emitInput;
    };

    DrumMachineController (juce::Component* owner,
                           cs::AudioEngine* engine,
                           cs::SampleLibrary* library,
                           Callbacks callbacks);
    ~DrumMachineController();

    juce::var state() const;
    void push();

    // MPC drum program (.xpm) import/export.
    void importProgram();
    void exportProgram();

    void triggerPad (int pad, float velocity);
    // UI/hardware live hit: timestamped so the audio thread places it by
    // arrival time (constant one-buffer latency, no jitter).
    void triggerPadLive (int pad, float velocity);
    // Pad up from the UI: ends Gate-mode voices (UI pads never released).
    void releasePad (int pad);
    void releasePadLive (int pad);
    // Note repeat from the UI: hold re-fires the pad on `stepsPerBeat`.
    void holdRepeat (int pad, float velocity, int stepsPerBeat);
    void releaseRepeat (int pad);
    void setStepLength (int pad, int step, int ticks);
    void setStepProbability (int pad, int step, int percent);
    void setStepRatchet (int pad, int step, int count);
    // layer: 0 = primary, 1..3 = velocity layers 2..4.
    void loadSampleIntoPad (int pad, int layer);
    void uploadSample (int pad, const juce::String& name, const juce::String& base64, int layer);
    void setPad (int pad, const juce::var& patch);
    void setChannel (int channel, const juce::var& patch);
    void clearPad (int pad);
    juce::var peaks (int pad, int buckets, int layer) const;

    // Step sequencer.
    void play();
    void stop();
    void record (bool recording);
    void toggleStep (int pad, int step);
    void clearPattern();
    void setSwing (double amount);
    // MPC Time Correct grid (2, 3, 4, 6, 8, 12 steps per beat), swing grid
    // (8 or 16) and per-step Shift Timing in ticks (960 PPQ).
    void setPatternGrid (int stepsPerBeat);
    void setSwingDivision (int division);
    // Time signature numerator (bar = grid beats; denominator is the quarter note).
    void setBeatsPerBar (int beats);
    // Per-row mute for the current pattern.
    void setRowMute (int pad, bool muted);
    void setStepNudge (int pad, int step, int ticks);
    void setPatternLength (int steps);
    void setStep (int pad, int step, bool on, float velocity);
    void selectPattern (int index);
    void setChain (const juce::var& patternIndices);
    // Repeat count per chain entry (song mode).
    void setChainRepeats (const juce::var& repeats);
    void setChainMode (bool enabled);
    void setQuantize (int steps);
    void editSample (int pad, const juce::var& options);
    void undoEdit();

    // Chop (MPC Chop Mode, amplitude-threshold): slice the sample on `pad` into
    // regions and (optionally) assign them to sequential pads.
    juce::var chopDrumSample (int pad, float threshold01, int minGapSamples);
    void assignDrumSlices (int sourcePad, int firstPad, float threshold01, int minGapSamples);
    // MPC Chop Mode with options {mode: threshold|regions|bpm|manual,
    // threshold, minLength, regions, bpm, sliceBeats, markers, snapToZero}.
    juce::var chopDrumSampleWith (int pad, const juce::var& options);
    void assignDrumSlicesWith (int sourcePad, int firstPad, const juce::var& options);
    static cs::ChopOptions chopOptionsFrom (const juce::var& options);
    void transportTick();
    void exportMidi();

    // Kit persistence and MIDI/resolve interchange.
    void resolveKitSamples();
    void saveKitFile();
    // File-level kit I/O without a chooser (the project file uses these).
    bool saveKitTo (const juce::File& file, juce::String& error);
    bool loadKitFrom (const juce::File& file, juce::String& error, int& loaded);
    void loadKitFile();
    void importMidi();

    // Back to the factory kit: every pad, channel and pattern to its default.
    // Loading a v1 project needs this, because v1 saved no kit -- without it the
    // kit from the previously open project stays loaded and silently mixes with
    // the new project's mixer.
    void resetKit();

    // --- sampler input (Record mode) ---
    juce::var inputState() const;
    juce::var setInputEnabled (bool enabled);
    // Arms recording into pad/layer: starts when the source crosses the threshold.
    juce::var armInput (int pad, int layer, bool armed);
    juce::var stopInput();
    // { source: index into inputState().sources, thresholdDb, monitor }
    juce::var setInputOptions (const juce::var& options);
    // Level events while the Record screen is showing.
    void setInputMetering (bool on) { inputMetering = on; }
    // Message-thread poll (transport clock): collects a finished take, emits levels.
    void inputTick();
    // Folder takes are written to (Music/ChordStudio/Recordings); tests override it.
    juce::File recordingsFolder;

private:
    bool finishTake();

    // " (...only the start was loaded)" when that layer's file hit the length cap.
    juce::String truncationNote (int pad, int layer) const;

    // Kit saves copy non-file samples into <kit>_[KitData]. Samples are
    // immutable, so a sample already written to the same file (and still
    // there, same size) is not rewritten: autosave used to rewrite every
    // dropped/edited sample on every pass.
    struct WrittenSample { std::weak_ptr<const cs::Sample> sample; juce::int64 bytes = 0; };
    std::map<juce::String, WrittenSample> writtenKitSamples;
    int inputPad = 0, inputLayer = 0;
    bool inputMetering = false;
    int lastInputState = -1;

    // Guards the async dialog hops: completions are skipped once the owner is
    // gone. Owner-alive also implies this controller, the engine and the
    // library are alive.
    juce::Component::SafePointer<juce::Component> owner;
    cs::AudioEngine* engine;
    cs::SampleLibrary* library;
    Callbacks callbacks;

    std::unique_ptr<juce::FileChooser> chooser;

    // Finished takes are written and decoded off the message thread (a long
    // take's WAV write + decode was a visible UI stall). One at a time; the
    // program update lands back on the message thread.
    std::unique_ptr<juce::ThreadPool> ioPool;
    std::atomic<bool> takeFinalizing { false };
};
