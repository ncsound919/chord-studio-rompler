#pragma once

#include <array>
#include <string>

namespace cs
{
    // MPC-style drum program model. Real MPC drum programs carry 128 pads
    // (8 banks x 16) x 4 velocity layers; this model is a faithful superset.
    // MPD-class hardware (MPD226) still exposes 64 pads, so the hardware path
    // uses kHardwarePadCount while the program model uses kDrumPadCount.
    constexpr int kDrumPadCount = 128;
    constexpr int kHardwarePadCount = 64;      // MPD226-class pads (4 banks x 16)
    constexpr int kDrumChannelCount = 24;
    constexpr int kDrumBankCount = 8;
    constexpr int kDrumPadsPerBank = 16;
    constexpr int kDrumMaxVoices = 48;
    constexpr int kDrumPatternCount = 8;
    // MPC drum pads carry up to four velocity layers. `layer` is layer 1
    // (the primary, edited in the UI); `altLayers` holds 2..4 so a program
    // round-trips through .xpm/.csk without discarding them.
    constexpr int kDrumLayerCount = 4;
    // Upper bounds for fields read out of an .xpm, which is untrusted input.
    // Polyphony above the voice pool is meaningless; MPC mute groups are 1-32.
    constexpr int kDrumMaxPolyphony = kDrumMaxVoices;
    constexpr int kDrumMaxMuteGroup = 32;

    enum class DrumTriggerMode { OneShot = 0, Gate = 1 };

    // MPC's amp/filter/pitch envelopes, stored in milliseconds for the DSP
    // (the .xpm writes segment times in a 0..1 seconds-ish range). The curve
    // percents and the decay-type/AD flags are import-preserved passthrough:
    // they round-trip through .xpm/.csk so a kit visiting MPC hardware comes
    // back intact, but the sampler renders a linear 4-segment envelope and
    // never reads them. See docs/data-formats.md.
    struct DrumEnvelope
    {
        // 0, as on the MPC: a new pad plays its sample's own transient. The
        // old 1.5 ms default faded in the first 72 samples of every hit.
        double attackMs = 0.0;
        double decayMs = 0.0;
        double sustain = 1.0;
        double releaseMs = 6.0;
        double holdMs = 0.0;
        double attackCurve = 0.375;
        double decayCurve = 0.375;
        double releaseCurve = 0.375;
        bool decayType = true;
        bool adEnvelope = true;
    };

    struct DrumLayer
    {
        bool active = false;
        std::string sampleName;   // MPC references samples by name
        std::string samplePath;   // resolved absolute path on this machine
        float volume = 1.0f;
        float pan = 0.5f;
        int tuneCoarse = 0;       // semitones
        float tuneFine = 0.0f;    // cents
        int velStart = 0;
        int velEnd = 127;
        int direction = 0;        // 0 = forward, 1 = reverse
        int sampleStart = 0;
        int sampleEnd = -1;       // -1 = to end of sample
        int loopStart = 0;
        int loopEnd = -1;
        bool loop = false;
        // Loop behaviour + amp envelope (MPC: LoopModeType, LoopCrossfadeLength,
        // VolumeAttack/VolumeRelease).
        int loopMode = 0;              // 0 = forward, 1 = ping-pong
        int loopCrossfadeSamples = 0;  // equal-power blend at the loop seam; 0 = off
        double attackMs = 0.0;         // legacy ChordStudio amp env (see DrumEnvelope)
        double releaseMs = 6.0;
        int rootNote = 60;
        bool keyTrack = false;

        // MPC stores the playable region in the Slice fields (SliceStart/SliceEnd
        // are the authoritative sample extents; SampleStart/SampleEnd are 0 in
        // genuine MPC one-shots). Import uses SliceStart/SliceEnd when the
        // Sample fields are 0, and the sampler plays the slice region.
        int sliceStart = 0;
        int sliceEnd = -1;             // -1 = to end of sample
        int sliceIndex = 129;          // 129 = not a slice (MPC convention)
        int sliceLoop = 0;             // 0 = one-shot, 1 = forward, 3 = reversed
        int sliceLoopCrossfadeSamples = 0;
        int offset = 0;                // MPC "Offset": samples skipped at trigger (rendered)

        // Per-layer randomization, rendered per hit (x the pad's
        // randomizationScale): pitch +-2 st, volume cut, pan, start offset
        // up to 20 ms.
        float pitchRandom = 0.0f;
        float volumeRandom = 0.0f;
        float panRandom = 0.0f;
        float offsetRandom = 0.0f;
    };

    struct DrumPad
    {
        int padNote = 36;                 // MIDI note this pad responds to
        int outputChannel = 0;            // 0..kDrumChannelCount-1
        // -6 dB: a full-scale sample on a new pad peaked at the clip point on
        // its own, and a default beat under a default song reached +1.5..+3
        // dBFS (J13 soak). Samplers leave this headroom by default (Ableton's
        // Simpler starts at -12 dB); the slider still reaches +6 dB (2.0).
        float volume = 0.5f;
        float pan = 0.5f;
        int pitch = 0;                    // semitones
        bool mute = false;
        bool solo = false;
        bool mono = false;
        int polyphony = 0;                // 0 = engine default
        int muteGroup = 0;                // MPC "Mute Group"; 0 = none
        DrumTriggerMode triggerMode = DrumTriggerMode::OneShot;
        // MPC pad sends (0..1, post pad level). Send 1 feeds submix bus 1 and
        // Send 2 feeds submix bus 2, so an insert on those submixes is the
        // pad FX return.
        float send1 = 0.0f;
        float send2 = 0.0f;
        // Mono legato glide (ChordStudio; MPC keygroup "Portamento"). With
        // `mono` on and glideMs > 0, a new hit on a sounding pad slides the
        // existing voice to the new pitch instead of retriggering it -- the
        // 808 slide.
        double glideMs = 0.0;

        // --- per-pad sound design (MPC Program Edit Mode) ---
        // Filter. MPC's FilterType is an opaque index into its own menu
        // (LP4/LP2/BP/HP/BR/...); the raw int is preserved and the sampler
        // renders the common types with a state-variable filter, degrading
        // un-mapped types to a documented low-pass.
        int filterType = 0;               // raw MPC index; passthrough only
        float filterCutoff01 = 1.0f;      // 0..1, 1.0 = fully open (MPC default)
        float filterResonance01 = 0.0f;   // 0..1
        float filterEnvAmount = 0.0f;     // how much filterEnv modulates cutoff
        float filterKeytrack = 0.0f;      // cutoff follows the played note (1 = 1 oct/oct)
        float afterTouchToFilter = 0.0f;  // passthrough (no aftertouch source yet)
        float velocityToFilter = 0.0f;    // softer hits close the cutoff by up to this (0..1)
        float velocityToFilterEnvelope = 0.0f;
        float velocityToStart = 0.0f;     // V>START: velocity modulates sample start
        // ChordStudio's own filter shape (MPC's FilterType enum is opaque and
        // never guessed at). 0 = off (bypass, the default), 1 = LP2, 2 = LP4,
        // 3 = BP, 4 = HP, 5 = band-reject.
        int csFilterShape = 0;
        DrumEnvelope filterEnv;

        // Amp envelope (pad-level, MPC Volume* fields). The sampler renders this
        // 4-segment envelope for every voice of the pad.
        DrumEnvelope ampEnv;

        // Pitch envelope. PitchEnvAmount 0 / 0.5 / 1 = -24 / 0 / +24 semitones
        // at envelope level 1 (Sampler::kPitchEnvRangeSemis).
        DrumEnvelope pitchEnv;
        float pitchEnvAmount = 0.5f;

        // Velocity / randomization.
        float velocitySensitivity = 1.0f;  // 1 = level follows velocity, 0 = fixed level
        float velocityToPitch = 0.0f;      // up to +12 semitones at full velocity
        float velocityToVolumeAttack = 0.0f;
        float velocityToPan = 0.0f;
        float randomizationScale = 1.0f;   // master depth for every *Random field
        // Per-pad randomization (MPC's Randomization section), rendered per hit.
        float attackRandom = 0.0f;
        float decayRandom = 0.0f;
        float cutoffRandom = 0.0f;
        float resonanceRandom = 0.0f;
        float velocityToFilterAttack = 0.0f;

        // MPC MuteTarget/SimultTarget lists: 1-based pad numbers, 0 = none.
        // A hit chokes its mute targets and fires its simult targets.
        std::array<int, 4> muteTargets { 0, 0, 0, 0 };
        std::array<int, 4> simultTargets { 0, 0, 0, 0 };

        // Warp/time-stretch (import-preserved passthrough; no per-pad warp DSP).
        double warpTempo = 20.0;
        bool bpmLock = true;
        bool warpEnable = false;
        int stretchPct = 100;

        // LFO. Rate is Hz when lfoSync is 0; lfoSync 1..16 is a tempo division
        // (see Sampler.cpp). Depths are -100..100.
        int lfoType = 0;                  // 0 sine, 1 triangle, 2 saw, 3 square, 4 S&H
        double lfoRate = 0.5;
        int lfoSync = 0;
        bool lfoReset = false;
        double lfoPitch = 0.0;
        double lfoCutoff = 0.0;
        double lfoVolume = 0.0;
        double lfoPan = 0.0;

        // Key range + per-pad routing passthrough.
        int lowNote = 0;
        int highNote = 127;
        int audioRoute = 0;               // MPC AudioRoute value, read/write raw

        DrumLayer layer;                                        // layer 1 (primary)
        std::array<DrumLayer, kDrumLayerCount - 1> altLayers;   // layers 2..4
    };

    struct DrumChannel
    {
        float volume = 1.0f;
        float pan = 0.5f;
        bool mute = false;
        bool solo = false;
        // Submix this channel renders into instead of the drum bus, so a
        // channel can run through insert plugins (automix drum EQ/comp). -1 =
        // the drum bus. The volume/pan above still apply first. A routed
        // channel still feeds the duck-key tap and pad sends exactly as
        // before.
        int outputSubmix = -1;
    };

    struct DrumProgramSettings
    {
        DrumPad pads[kDrumPadCount];
        DrumChannel channels[kDrumChannelCount];
        int programPolyphony = 0;         // 0 = kDrumMaxVoices
    };

    int drumBankOf (int padIndex);
    int drumPadInBank (int padIndex);
    int drumPadIndex (int bank, int slot);

    int drumVelocityFromFloat (float velocity);

    // The layer a hit at `velocity` (0..127) should play: the first active layer
    // whose VelStart..VelEnd window contains it, else the primary layer. This is
    // MPC velocity-layer behaviour.
    const DrumLayer& drumLayerForVelocity (const DrumPad& pad, int velocity);

    // Same choice as an index: 0 = primary `layer`, 1..kDrumLayerCount-1 =
    // `altLayers`. The engine needs the index to pick the matching decoded
    // sample, not just the settings.
    int drumLayerIndexForVelocity (const DrumPad& pad, int velocity);
    // Layer by index, clamped to the valid range (0 = primary).
    const DrumLayer& drumLayerAt (const DrumPad& pad, int layerIndex);
}