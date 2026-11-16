#pragma once

#include "FMPatch.h"
#include "ModEngine.h"

#include <array>

namespace cs::fm
{
    // Monophonic subtractive voice (the "Analog" chip). Two models share the
    // architecture: Juno (clean 4-pole filter, sub oscillator) and Moog (driven
    // saturating ladder). Two/three PolyBLEP oscillators, PWM, noise, filter and
    // amplitude ADSRs, an LFO and glide.
    class AnalogChip
    {
    public:
        void prepare (double newSampleRate);
        void reset();

        void noteOn (const FMPatch& newPatch, int midiNote, int velocity);
        void noteOff();
        void updatePatch (const FMPatch& newPatch);

        bool isPlaying() const { return active; }
        int note() const { return midiNote; }

        // Overwrites `out` with `numSamples` mono samples. The optional
        // arguments are modulation-matrix offsets (cutoff in octaves).
        void render (float* out, int numSamples, float masterTuneSemis,
                     float cutoffMod = 0.0f, float resMod = 0.0f, float pwmMod = 0.0f);

    private:
        struct Adsr
        {
            int stage = 0; // 0 idle, 1 attack, 2 decay, 3 sustain, 4 release
            float level = 0.0f;
            float time = 0.0f;
            float releaseStart = 0.0f;

            void noteOn() { stage = 1; time = 0.0f; }
            void noteOff()
            {
                if (stage != 0) { stage = 4; time = 0.0f; releaseStart = level; }
            }

            bool active() const { return stage != 0; }
            float tick (float dt, float a, float d, float s, float r);
        };

        float oscillator (int wave, double phase, double inc, double width) const;
        float nextNoise() const;

        FMPatch patch;
        double sampleRate = 44100.0;
        int midiNote = -1;
        float velocity01 = 1.0f;

        std::array<double, 3> phase {};
        double subPhase = 0.0;
        double currentNote = 0.0;

        Adsr filterEnv;
        Adsr ampEnv;

        std::array<double, 4> ladderZ {};
        double ladderY4 = 0.0;

        double lfoPhase = 0.0;

        mutable uint32_t rng = 0x1234567u;
        bool gate = false;
        bool active = false;
    };
}
