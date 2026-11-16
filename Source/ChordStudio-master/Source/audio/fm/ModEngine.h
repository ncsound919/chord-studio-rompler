#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

namespace cs::fm
{
    inline constexpr int kMaxModSlots = 32;
    inline constexpr int kNumMacros = 4;
    inline constexpr int kNumModLfos = 2;
    inline constexpr int kNumModEnvs = 2;

    enum ModSource
    {
        MS_None = 0,
        MS_Macro1, MS_Macro2, MS_Macro3, MS_Macro4,
        MS_Lfo1, MS_Lfo2,
        MS_Env1, MS_Env2,
        MS_Velocity, MS_ModWheel, MS_Aftertouch, MS_KeyTrack, MS_Random,
        MS_Count
    };

    enum ModDest
    {
        MD_None = 0,
        MD_Pitch, MD_Amp,
        MD_Op1Level, MD_Op2Level, MD_Op3Level, MD_Op4Level, MD_Op5Level, MD_Op6Level,
        MD_Op1Ratio, MD_Op2Ratio, MD_Op3Ratio, MD_Op4Ratio, MD_Op5Ratio, MD_Op6Ratio,
        MD_Cutoff, MD_Resonance, MD_Pwm,
        MD_Count
    };

    struct ModLfoConfig
    {
        int wave = 0;          // 0 sine, 1 triangle, 2 saw down, 3 saw up, 4 square, 5 S&H
        float rateHz = 4.0f;
        float depth = 1.0f;
        float delay = 0.0f;    // seconds before the LFO starts
        float fade = 0.0f;     // seconds to ramp in after the delay
        bool sync = false;
    };

    struct ModEnvConfig
    {
        float attack = 0.01f;
        float decay = 0.20f;
        float sustain = 0.7f;
        float release = 0.30f;
    };

    struct ModSlot
    {
        int source = MS_None;
        int dest = MD_None;
        float amount = 0.0f;   // -1 .. 1
    };

    struct ModConfig
    {
        std::array<float, kNumMacros> macros { 0.0f, 0.0f, 0.0f, 0.0f };
        std::array<ModLfoConfig, kNumModLfos> lfos {};
        std::array<ModEnvConfig, kNumModEnvs> envs {};
        std::array<ModSlot, kMaxModSlots> slots {};
        int numSlots = 0;

        void reset();

        // Stable, project-persistable text form. Round-trips through deserialize.
        std::string serialize() const;
        bool deserialize (const std::string& text);
    };

    // Live multipliers the modulation matrix applies to one voice. All default
    // to unity (1.0) / no detune (0 semitones).
    struct OpModulation
    {
        std::array<float, 6> opLevel { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
        std::array<float, 6> opRatio { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    };

    struct ModOutput
    {
        OpModulation ops {};         // per-operator level/ratio multipliers
        float masterTune = 0.0f;     // semitone offset applied to the voice
        float ampGain = 1.0f;        // applied to the synth's summed output
        float cutoff = 0.0f;         // analog filter cutoff offset (octaves)
        float resonance = 0.0f;      // analog filter resonance offset
        float pwm = 0.0f;            // analog pulse-width offset
    };

    class ModEngine
    {
    public:
        ModEngine();

        void prepare (double sampleRate);
        void reset();

        void setConfig (const ModConfig& newConfig);
        const ModConfig& config() const { return publishedConfig; }

        void setMacro (int index, float value);
        void setModWheel (float value);
        void setAftertouch (float value);

        void noteOn (float velocity01, int midiNote);
        void noteOff();

        // Advances all sources by numSamples and fills `out`.
        void processFrame (int numSamples, ModOutput& out);

    private:
        float sourceValue (int source, const ModConfig& cfg) const;
        float advanceLfo (int index, float dt, const ModConfig& cfg);
        float advanceEnv (int index, float dt, bool gate, const ModConfig& cfg);

        double sr = 44100.0;

        // The render reads the active buffer while the message thread publishes
        // into a free one; three slots guarantee the reader's slot is never
        // overwritten even if two edits land within one callback.
        ModConfig publishedConfig;
        std::array<ModConfig, 3> cfgBuffers {};
        std::atomic<int> cfgActive { 0 };
        std::atomic<int> cfgPending { 0 };
        std::atomic<bool> cfgPendingFlag { false };
        int cfgLastPending = -1; // message thread only

        std::array<float, kNumModLfos> lfoPhase {};
        std::array<float, kNumModLfos> lfoSampleHold {};
        std::array<float, kNumModLfos> lfoElapsed {};
        std::array<float, kNumModLfos> lfoValue {};
        std::array<float, kNumModEnvs> envValue {};
        std::array<int, kNumModEnvs> envStage {};   // 0 idle, 1 attack, 2 decay, 3 sustain, 4 release
        std::array<float, kNumModEnvs> envLevel {};
        bool gate = false;

        float velocity = 0.0f;
        float keyTrack = 0.0f;
        float randomValue = 0.0f;
        float modWheel = 0.0f;
        float aftertouch = 0.0f;

        std::array<float, 6> smoothedOpLevel {};
        std::array<float, 6> smoothedOpRatio {};
        float smoothedAmp = 1.0f;

        uint32_t rng = 0x1234567u;
    };
}
