#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <vector>

namespace romp
{
    struct ChordQuality
    {
        const char* id;
        const char* label;
        std::vector<int> intervals; // semitones from root, may include octave extensions
    };

    const std::vector<ChordQuality>& chordQualities();
    int chordQualityIndex (const juce::String& id);
    juce::String chordQualityId (int index);

    struct ChordStep
    {
        int root = 0;        // 0=C..11=B
        int quality = 0;     // index into chordQualities()
        int octave = 3;      // base octave, MIDI octave where C4=60
        int inversion = 0;   // 0-3
        bool enabled = true;
        int velocity = 100;  // 1-127
        int probability = 100; // 0-100
        bool accent = false;
    };

    constexpr int kChordSteps = 8;

    enum class ChordMode
    {
        off = 0,
        trigger = 1,   // play selected/triggered step as a chord
        sequence = 2   // step through progression on host/clock
    };

    enum class ChordInputMode
    {
        off = 0,            // no MIDI remap; incoming MIDI passes through
        noteMap = 1,        // MIDI notes map to progression steps (C2.. = steps)
        rootTranspose = 2,  // incoming note transposes progression/chord to that root
        chordTrigger = 3,   // incoming single note triggers current/nearest step chord
        followDetected = 4  // detected live MIDI chord is voiced/followed by the engine
    };

    struct ChordStyle
    {
        juce::String id;
        juce::String name;
        juce::String genre;
        juce::String feel;       // straight, swung, syncopated, laid-back...
        juce::String archetype;  // abstracted style archetype
        juce::String description;
        // Generation weights/hints
        std::vector<int> degreePool;        // scale degrees 0-6 to prefer
        std::vector<int> qualityByDegree;   // quality index per degree (size 7), -1 = default
        bool allowBorrowed = false;
        bool preferSevenths = false;
        // Musicianship
        float swing = 0.0f;        // 0..1
        float humanizeMs = 0.0f;   // timing humanize amount
        float humanizeVel = 0.0f;  // 0..1
        int strumMs = 0;           // chord strum spread
        int velAccent = 100;       // base velocity 1-127
        juce::String defaultRole = "keys";
    };

    const std::vector<ChordStyle>& chordStyles();
    int chordStyleIndex (const juce::String& id);

    struct ChordSnapshot
    {
        bool enabled = false;
        int mode = 0;           // ChordMode
        int inputMode = 0;      // ChordInputMode
        int length = 8;
        int currentStep = 0;
        int rateIndex = 2;      // 0=1/4,1=1/8,2=1/16,3=1/32
        bool latch = false;
        int keyRoot = 0;        // 0=C..11=B
        int keyScale = 0;       // 0=major,1=minor
        int styleIndex = 0;
        int genSeed = 1;
        int remapVelocity = 100; // 1-127, 0=use input velocity
        float gate = 0.92f;      // 0.1..1.5, relative to step length
        int strumMs = 0;         // 0..120
        float humanize = 0.12f;  // 0..1
        int playMode = 0;        // 0=block,1=strum,2=arp-up,3=arp-down
        bool bassSplit = false;
        float swing = 0.0f;      // 0..0.6
        int velCurve = 0;        // 0=flat,1=down,2=up,3=accent
        int timingHumanizeMs = 6; // 0..30
        std::array<ChordStep, kChordSteps> steps {};
    };

    struct DetectedChord
    {
        bool valid = false;
        int rootPc = 0;
        juce::String symbol;
        juce::String quality;
        juce::String bass;
        std::vector<int> pitchClasses;
        int noteCount = 0;
    };

    struct ChordMidiEvent
    {
        int sampleOffset = 0;
        int note = 60;
        int velocity = 100;
        bool noteOn = true;
    };

    class ChordProgression
    {
    public:
        ChordProgression();

        ChordSnapshot getSnapshot() const;
        void setSnapshot (const ChordSnapshot& s);

        void setEnabled (bool v);
        void setMode (int mode);
        void setInputMode (int mode);
        void setLength (int len);
        void setCurrentStep (int step);
        void setRateIndex (int idx);
        void setLatch (bool v);
        void setKeyRoot (int root);
        void setKeyScale (int scale);
        void setStyleIndex (int idx);
        void setGenSeed (int seed);
        void setRemapVelocity (int v);
        void setArticulation (float gate, int strumMs, float humanize, int playMode, bool bassSplit,
                              float swing = 0.0f, int velCurve = 0, int timingHumanizeMs = 6);
        void setStep (int index, const ChordStep& step);

        // UI trigger: queue note on/off for a step.
        void triggerStep (int index, float velocity, bool noteOn);
        void triggerNotes (const std::vector<int>& notes, float velocity, bool noteOn, int sampleOffset = 0);

        // Audio thread: drain queued UI events.
        void drainTriggerEvents (juce::MidiBuffer& out, int numSamples);

        // Audio thread: generate progression sequencing events.
        void processSequencer (juce::MidiBuffer& midi, int numSamples,
                               double sampleRate, const juce::AudioPlayHead* playHead);

        // Audio thread: detect held notes and optionally remap incoming MIDI.
        // Returns a MIDI buffer containing events to pass to the synth.
        void processInputMidi (const juce::MidiBuffer& input, juce::MidiBuffer& output, int numSamples);

        // Generate a progression into current steps.
        void generateProgression (int styleIndex, int keyRoot, int keyScale, int seed, int length);

        // Suggestion: generate without committing? We commit and return state.
        juce::var suggestProgression (int styleIndex, int keyRoot, int keyScale, int seed, int length);

        // Randomize existing progression while keeping musical coherence.
        void randomizeProgression (float amount, bool keepKey, int seed);

        DetectedChord getDetectedChord() const;

        // Returns MIDI notes for a chord step (no bass duplication handling beyond intervals).
        static std::vector<int> notesForStep (const ChordStep& step, int transposeSemitones = 0);

        static DetectedChord detectChord (const std::vector<int>& midiNotes);
        static juce::String noteName (int pc);
        static juce::String stepLabel (const ChordStep& step);

        juce::var toVar() const;
        void fromVar (const juce::var& v);

    private:
        void pushEvent (const ChordMidiEvent& e);
        void releaseRemapNotes (juce::MidiBuffer& out, int sampleOffset);
        std::vector<int> mapNoteToChord (int midiNote, int velocity, const ChordSnapshot& snap) const;

        mutable juce::CriticalSection lock;
        ChordSnapshot state;

        // UI-triggered events, consumed on audio thread.
        static constexpr int kQueueSize = 512;
        std::array<ChordMidiEvent, kQueueSize> queue {};
        std::atomic<int> queueWrite { 0 };
        std::atomic<int> queueRead { 0 };

        // Sequencer state (audio thread only)
        double seqPhasePpq = -1.0;
        int seqLastStep = -1;
        std::vector<int> seqActiveNotes;
        bool seqWasPlaying = false;

        // MIDI input/remap state (audio thread only)
        std::array<bool, 128> heldInputNotes {};
        std::vector<int> remapActiveNotes;
        int remapSourceNote = -1;
        DetectedChord lastDetected;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordProgression)
    };
}