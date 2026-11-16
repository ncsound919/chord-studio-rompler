#pragma once

#include <JuceHeader.h>
#include "Sample.h"
#include "drums/DrumTypes.h"
#include <array>
#include <cstdint>

namespace cs
{
    // Per-hit modifiers the drum engine resolves before a voice starts: the
    // incoming MIDI note (keytrack), 16 Levels offsets, and a forced layer.
    struct VoiceMods
    {
        int note = -1;             // MIDI note that fired the pad; -1 = the pad's own note
        float tuneSemis = 0.0f;    // 16 Levels "Tune"
        float cutoffOffset = 0.0f; // 16 Levels "Filter" (0..1 cutoff units)
        float attackScale = 1.0f;  // 16 Levels "Attack"
        float decayScale = 1.0f;   // 16 Levels "Decay"
        double tempoBpm = 120.0;   // for tempo-synced LFOs
    };

    // Renders drum voices from decoded Samples into per-output-channel stereo
    // buffers. No allocation or locking on the audio thread.
    //
    // What a voice renders (MPC Program Edit parity):
    //   - band-limited resampling (bandlimited::read) at the pad/layer tuning,
    //     keytrack, velocity->pitch, pitch randomisation, 16 Levels tune,
    //     the pitch envelope (808 drop/rise) and the LFO's pitch depth;
    //   - a linear 4-segment amp envelope (attack, hold, decay, sustain;
    //     release from the current level), with velocity->attack and
    //     attack/decay randomisation;
    //   - a stereo Chamberlin SVF (LP2/LP4/BP/HP/BR) with filter envelope,
    //     velocity->filter, velocity->filter-envelope, keytrack, randomisation
    //     and LFO cutoff depth;
    //   - velocity sensitivity, volume randomisation and LFO tremolo;
    //   - one pan law: constant-power for mono sources, balance for stereo,
    //     with velocity->pan, pan randomisation and LFO pan;
    //   - sample start = region start + MPC Offset + velocity->start + offset
    //     randomisation;
    //   - two post-level sends (pad Send 1/2) into caller-supplied buses;
    //   - mono legato glide (glideTo) for 808-style slides.
    class Sampler
    {
    public:
        static constexpr int kMaxVoices = kDrumMaxVoices;
        // Full-scale pitch envelope depth: PitchEnvAmount 0 / 0.5 / 1 = -24 / 0 / +24 semitones.
        static constexpr double kPitchEnvRangeSemis = 24.0;
        // Velocity->Pitch at 1.0 adds up to this many semitones at full velocity.
        static constexpr double kVelocityPitchSemis = 12.0;
        // Randomisation ranges at amount 1.0 (x RandomizationScale).
        static constexpr double kPitchRandomSemis = 2.0;
        static constexpr double kOffsetRandomMs = 20.0;
        // LFO depth 100 -> this many semitones / cutoff units / pan units.
        static constexpr double kLfoPitchSemis = 12.0;
        // A choke (mute group / mute target) fades a voice over at most this.
        static constexpr double kChokeFadeMs = 6.0;

        void prepare (double outputSampleRate);
        void reset();

        // Takes a share in the sample's lifetime. `layer` is the velocity layer
        // the caller resolved and must be the layer `sample` belongs to.
        void startVoice (int voice, int pad, const DrumPad& padSettings, const DrumLayer& layer,
                         SamplePtr sample, float velocity, double outputSampleRate,
                         int startDelaySamples = 0, const VoiceMods& mods = {});

        // Pitch (semitones, excluding envelope/LFO/random) a hit would play at.
        static double basePitchSemis (const DrumPad& padSettings, const DrumLayer& layer,
                                      float velocity, const VoiceMods& mods) noexcept;

        // Mono legato: slide a sounding voice to a new pitch over glideMs
        // without retriggering its envelope or position, starting after
        // delaySamples.
        void glideTo (int voice, double targetSemis, double glideMs, int delaySamples) noexcept;

        void releaseVoice (int voice);
        // Releases after `delaySamples` of this block. `choke` fades over at
        // most kChokeFadeMs instead of the pad's release time.
        void releaseVoiceAt (int voice, int delaySamples, bool choke);

        bool isActive (int voice) const noexcept;
        // True once a voice has started (or is scheduled to start) its release.
        // Such a voice is on its way out, so it does not count against a pad's
        // polyphony limit.
        bool isReleasing (int voice) const noexcept;
        int padOf (int voice) const noexcept;

        // `sends` (optional) receives Send 1 / Send 2 as two stereo buffers.
        void render (std::array<juce::AudioBuffer<float>, kDrumChannelCount>& channelBuffers,
                     int numSamples,
                     std::array<juce::AudioBuffer<float>, 2>* sends = nullptr);

        // --- message thread ---
        void collectFinishedSamples();

    private:
        struct Env
        {
            enum class Stage { Attack, Hold, Decay, Sustain, Release };

            float level = 0.0f;
            float attackDelta = 1.0f;
            float decayDelta = 0.0f;
            float sustain = 1.0f;
            float releaseDelta = 1.0f;
            float releaseSamples = 1.0f;
            int holdSamples = 0;
            Stage stage = Stage::Attack;
            bool releasing = false;
        };

        struct Svf
        {
            float low = 0.0f;
            float band = 0.0f;
        };

        struct Voice
        {
            SamplePtr sample;
            double position = 0.0;
            double srRatio = 1.0;       // source rate / output rate
            double rate = 1.0;          // current read rate (control-rate)
            double pitchSemis = 0.0;    // base pitch incl. random
            double glideFrom = 0.0;
            double glideTo = 0.0;
            int glideSamples = 0;
            int glidePos = 0;
            int glideDelay = 0;
            float gain = 0.0f;
            float panL = 0.7071f;
            float panR = 0.7071f;
            float basePan = 0.5f;
            bool stereoSource = false;
            Env amp;
            Env filt;
            Env pitchEnv;
            double pitchEnvSemis = 0.0;
            int startSample = 0;
            int endSample = 0;
            int loopStart = 0;
            int loopEnd = 0;
            int pad = -1;
            int channel = 0;
            int startDelay = 0;
            int releaseIn = -1;         // samples until a scheduled release
            bool releaseIsChoke = false;
            bool reverse = false;
            bool loop = false;
            bool inLoop = false;        // has entered [loopStart, loopEnd); until then the
                                        // head (start..loopStart) plays through once
            bool pingPong = false;
            bool forward = true;
            int crossfade = 0;
            bool active = false;
            float send1 = 0.0f;
            float send2 = 0.0f;

            // LFO
            int lfoType = 0;
            double lfoPhase = 0.0;
            double lfoInc = 0.0;
            double lfoPitchSemis = 0.0;
            float lfoCutoff = 0.0f;
            float lfoVolume = 0.0f;
            float lfoPan = 0.0f;
            float lfoValue = 0.0f;
            float lfoHold = 0.0f;
            bool lfoActive = false;

            // Filter
            bool filterActive = false;
            int filterShape = 0;
            float filterF = 0.0f;
            float filterQ = 1.0f;
            float filterEnvAmount = 0.0f;
            float filterBaseHz = 20.0f;
            float filterRangeHz = 0.0f;
            float filterMinHz = 20.0f;
            float filterMaxHz = 20000.0f;
            std::array<Svf, 2> svfL;
            std::array<Svf, 2> svfR;

            int controlCountdown = 0;
            float tremolo = 1.0f;
        };

        static void setupEnv (Env& e, const DrumEnvelope& src, double sampleRate,
                              double attackScale = 1.0, double decayScale = 1.0) noexcept;
        static void advanceEnv (Env& e) noexcept;
        static float svfProcess (float in, float f, float q, Svf& s, int shape) noexcept;
        void updateControl (Voice& v) noexcept;
        void beginRelease (Voice& v, bool choke) noexcept;
        float random01() noexcept;       // xorshift, audio-thread safe
        float randomBipolar() noexcept { return 2.0f * random01() - 1.0f; }

        bool retireSample (SamplePtr& sample) noexcept;

        std::array<Voice, kMaxVoices> voices;
        double sr = 44100.0;
        std::uint64_t sampleClock = 0;   // for free-running LFO phase
        std::uint32_t rngState = 0x9E3779B9u;

        static constexpr int kControlInterval = 16;

        static constexpr int kRetireCapacity = kMaxVoices * 8;
        std::array<SamplePtr, kRetireCapacity> retiredSamples;
        juce::AbstractFifo retireFifo { kRetireCapacity };
    };
}
