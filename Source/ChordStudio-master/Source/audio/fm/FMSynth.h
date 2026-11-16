#pragma once

#include "AnalogChip.h"
#include "CSChip.h"
#include "FMPatch.h"
#include "ModEngine.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace cs::fm
{
    // Polyphonic instrument hosting both chips. `patch.engine` selects the
    // CS-6 FM core or the Analog subtractive core per voice. Pure C++ (no JUCE)
    // so it renders and unit-tests headlessly.
    class FMSynth
    {
    public:
        static constexpr int kMaxVoices = 32;
        static constexpr int kOversample = 2;
        static constexpr int kDecimTaps = 96;   // decimation FIR length (see Decimator)
        static constexpr int kMaxUnison = 4;    // stacked voices per key (patch.unison)

        FMSynth();
        ~FMSynth();

        FMSynth (const FMSynth&) = delete;
        FMSynth& operator= (const FMSynth&) = delete;

        void prepare (double newSampleRate);
        void reset();

        // Message thread. Publishes the patch lock-free; live voices are
        // retuned on the next render.
        void setPatch (const FMPatch& newPatch);
        FMPatch patch() const { return publishedPatch; }

        // Audio thread (events are applied immediately, before render).
        void noteOn (int midiNote, float velocity);
        void noteOff (int midiNote);
        void allNotesOff();
        void setSustain (bool down);
        void setPitchBend (float normalized); // -1 .. 1
        void setModWheel (float normalized);   //  0 .. 1

        // --- modulation matrix (see ModEngine) ---
        void setModConfig (const ModConfig& config) { modEngine.setConfig (config); }
        const ModConfig& modConfig() const { return modEngine.config(); }
        void setMacro (int index, float value) { modEngine.setMacro (index, value); }
        void setAftertouch (float normalized) { modEngine.setAftertouch (normalized); }

        // Renders into `output`. Channel 1 differs from channel 0 only when the
        // patch spreads voices (patch.spread) or uses the Analog chorus; extra
        // channels beyond two receive a copy of channel 0.
        void render (float* const* output, int numChannels, int numSamples);

        bool isActive() const;

        // Test accessor: which MIDI note a voice currently carries (-1 = free).
        // Lets a regression check assert voice STATE instead of inferring it
        // from a spectrum, where a rectangular window leaks and hides the note.
        int voiceNoteForTest (int i) const { return voices[(size_t) i].midiNote; }

        // Peak of the most recent rendered block (0..1), for UI metering.
        float lastOutputPeak() const { return outputPeak.load (std::memory_order_relaxed); }

    private:
        // Kaiser-windowed FIR decimator (kOversample:1). The chip runs at 2x;
        // 96 taps replace the old 31-tap half-band, whose cutoff sat *at* the
        // host Nyquist (-6 dB there). The cutoff is 0.90 of the host Nyquist, so
        // the passband is flat to ~21 kHz at 48 kHz with a steeper band edge.
        struct Decimator
        {
            std::array<float, 2 * kDecimTaps> x {};   // mirrored ring: contiguous reads
            int pos = 0;

            void reset() { x.fill (0.0f); pos = 0; }
            float process (const float* in);          // kOversample input samples -> 1
        };

        struct Voice
        {
            CSChip chip;
            AnalogChip analog;
            int engine = FMPatch::kEngineCS6;
            int stackIndex = 0;      // position in this key's unison stack
            int stackSize = 1;
            float detuneSemis = 0.0f;
            float glideSemis = 0.0f; // remaining portamento offset, decays to 0
            float panL = 1.0f, panR = 1.0f;
            float gain = 1.0f;       // 1/sqrt(stackSize)
            int midiNote = -1;
            int velocity = 0;
            int ramp = 0;      // declick fade-in counter
            int fadeOut = 0;   // >0: a ghost copy fading out after a retrigger/steal
            uint32_t seq = 0;
            bool keydown = false;
            bool sustained = false;
            bool live = false;
        };

        // Stereo Juno-style chorus (two modulated delay taps).
        struct Chorus
        {
            void prepare (double sr);
            void reset();
            // Writes `x` once and returns the two modulated (wet) taps.
            void process (float x, double rateHz, float depth01,
                          float& wetL, float& wetR);

            std::vector<float> buffer;
            size_t write = 0;
            double phase = 0.0;
            double sampleRate = 44100.0;
        };

        int findVoiceForNoteOn (int midiNote);
        // Audio thread: adopts a patch published by setPatch, retuning voices.
        void adoptPendingPatch();
        // Recomputes a voice's unison detune, pan and gain from the patch.
        static void applyStack (Voice& v, const FMPatch& patch);

        std::array<Voice, kMaxVoices> voices;

        // Triple-buffered patch. The message thread only ever writes a slot that
        // is neither the one the audio thread is reading nor the one it is about
        // to adopt, so publishing is lock-free and cannot tear even when two
        // edits land within one render callback.
        std::array<FMPatch, 3> patchBuffers {};
        std::atomic<int> activePatchIndex { 0 };
        std::atomic<int> pendingPatchIndex { 0 };
        std::atomic<bool> patchPending { false };
        int lastPendingIndex = -1; // message thread only
        FMPatch publishedPatch;

        ModEngine modEngine;
        Chorus chorus;
        // One decimator per output channel, run on the oversampled voice sum
        // (the FIR is linear, so this equals decimating each voice, at a
        // fraction of the cost: 2 filters instead of up to 32).
        Decimator decimL, decimR;
        std::vector<float> mixL, mixR; // oversampled sums, one sub-block

        std::vector<float> oversample;
        std::atomic<float> outputPeak { 0.0f };
        double sampleRate = 44100.0;
        float pitchBendNormalized = 0.0f;
        uint32_t nextSeq = 0;
        // Most recent keys struck (ring, -1 = empty). A gliding note starts
        // from the nearest of these, so lines glide from the previous note and
        // chord changes glide voice by voice to the closest previous tone.
        std::array<int, 8> recentNotes { -1, -1, -1, -1, -1, -1, -1, -1 };
        int recentPos = 0;
        bool sustainDown = false;
        bool prepared = false;
    };
}
