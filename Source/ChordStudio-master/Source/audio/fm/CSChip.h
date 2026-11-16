#pragma once

#include "FMPatch.h"
#include "ModEngine.h"

#include <array>

namespace cs::fm
{
    // Monophonic CS-6 voice. One instance is a single key; FMSynth owns a pool.
    // Original phase-modulation core: six operators with single-input routing,
    // four-segment envelopes, per-operator waveforms (PolyBLEP saw/square), a
    // global LFO and a pitch envelope.
    class CSChip
    {
    public:
        void prepare (double newSampleRate);
        void reset();

        void noteOn (const FMPatch& newPatch, int midiNote, int velocity);
        void noteOff();
        // Re-applies a patch to a live voice without retriggering envelopes.
        void updatePatch (const FMPatch& newPatch);

        bool isPlaying() const { return active; }

        // Overwrites `out` with `numSamples` mono samples. `mod` may be null.
        void render (float* out, int numSamples, const OpModulation* mod, float masterTuneSemis);

    private:
        enum EnvStage { Attack = 0, Decay1, Decay2, Sustain, Release, Idle };

        struct EnvState
        {
            int stage = Idle;
            float level = 0.0f;
            float segStart = 0.0f;
            float segElapsed = 0.0f;
            float segTime = 1.0f; // seconds
        };

        void rebuildDerived (bool resetPhases);
        double operatorFrequency (int op, double baseHz, const OpModulation* mod) const;
        // Advances one envelope; `times` are seconds and `levels` are 0..1.
        static float advanceEnv (EnvState& env, const float* times, const float* levels, float dt);
        static float rateToSeconds (int rate, double rateScaleFactor);
        static float oscillator (int wave, double phase, double phaseInc);

        FMPatch patch;
        double sampleRate = 44100.0;
        int midiNote = -1;
        float velocity01 = 1.0f;

        std::array<int, kNumOperators> inputFrom {};
        std::array<bool, kNumOperators> isCarrier {};
        // 1 / sqrt(carrier count): parallel-carrier algorithms (up to six
        // outputs) were up to ~8 dB hotter than single-carrier ones at the same
        // operator levels, so organ/string patches saturated first.
        double carrierNorm = 1.0;
        std::array<bool, kNumOperators> hasFeedback {};

        std::array<double, kNumOperators> ratio {};
        std::array<double, kNumOperators> fixedHz {};
        std::array<double, kNumOperators> detuneFactor {};
        std::array<double, kNumOperators> levelGain {};
        std::array<double, kNumOperators> keyScale {};
        std::array<bool, kNumOperators> opSilent {};   // level * key scale == 0
        std::array<double, kNumOperators> ampSens {};
        std::array<double, kNumOperators> rateScaleFactor {};

        std::array<std::array<float, 4>, kNumOperators> opTimes {};
        std::array<std::array<float, 4>, kNumOperators> opLevels {};
        std::array<float, 4> pitchTimes {};
        std::array<float, 4> pitchLevels {};

        std::array<double, kNumOperators> phase {};
        std::array<double, kNumOperators> lastOut {};
        std::array<float, kNumOperators> feedbackMem {};
        std::array<float, kNumOperators> feedbackMemPrev {};
        std::array<EnvState, kNumOperators> env {};
        EnvState pitchEnvState;

        double baseNoteHz = 440.0;
        double lfoPhase = 0.0;
        double lfoElapsed = 0.0;

        uint32_t rng = 0x9E3779B9u;
        bool gate = false;
        bool active = false;
    };
}
