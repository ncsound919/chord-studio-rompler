#include "Sampler.h"
#include "BandLimited.h"

#include <cmath>
#include <utility>

namespace cs
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        // Beats per LFO cycle for MPC LFO Sync values 1..16 (0 = free, Hz).
        // ChordStudio's reading of the MPC menu: 4 bars down to 1/32T.
        constexpr double kLfoSyncBeats[17] = {
            0.0, 16.0, 8.0, 4.0, 3.0, 2.0, 1.5, 1.0, 0.75, 0.5, 0.375,
            1.0 / 3.0, 0.25, 0.1875, 1.0 / 6.0, 0.125, 1.0 / 12.0
        };

        inline float lfoShape (int type, double phase, float hold) noexcept
        {
            switch (type)
            {
                case 1:  return (float) (phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase);  // triangle
                case 2:  return (float) (2.0 * phase - 1.0);                                   // saw
                case 3:  return phase < 0.5 ? 1.0f : -1.0f;                                    // square
                case 4:  return hold;                                                          // S&H
                default: return (float) std::sin (2.0 * kPi * phase);                          // sine
            }
        }
    }

    void Sampler::prepare (double outputSampleRate)
    {
        sr = outputSampleRate > 0.0 ? outputSampleRate : 44100.0;
        reset();
    }

    void Sampler::reset()
    {
        for (auto& v : voices)
        {
            v.active = false;
            retireSample (v.sample);
            v.pad = -1;
            v.releaseIn = -1;
        }
    }

    bool Sampler::retireSample (SamplePtr& sample) noexcept
    {
        if (sample == nullptr)
            return true;

        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        retireFifo.prepareToWrite (1, start1, size1, start2, size2);

        if (size1 + size2 < 1)
            return false;   // caller keeps the reference; nothing is freed here

        // A move, so no refcount work and no destructor on this thread.
        retiredSamples[(size_t) (size1 > 0 ? start1 : start2)] = std::move (sample);
        retireFifo.finishedWrite (1);
        return true;
    }

    void Sampler::collectFinishedSamples()
    {
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        retireFifo.prepareToRead (retireFifo.getNumReady(), start1, size1, start2, size2);

        for (int i = 0; i < size1; ++i)
            retiredSamples[(size_t) (start1 + i)].reset();

        for (int i = 0; i < size2; ++i)
            retiredSamples[(size_t) (start2 + i)].reset();

        retireFifo.finishedRead (size1 + size2);
    }

    bool Sampler::isActive (int voice) const noexcept
    {
        return voice >= 0 && voice < kMaxVoices && voices[(size_t) voice].active;
    }

    bool Sampler::isReleasing (int voice) const noexcept
    {
        if (voice < 0 || voice >= kMaxVoices)
            return false;

        const auto& v = voices[(size_t) voice];
        return v.active && (v.amp.releasing || v.releaseIn >= 0);
    }

    int Sampler::padOf (int voice) const noexcept
    {
        return voice >= 0 && voice < kMaxVoices ? voices[(size_t) voice].pad : -1;
    }

    float Sampler::random01() noexcept
    {
        std::uint32_t x = rngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rngState = x;
        return (float) (x >> 8) * (1.0f / 16777216.0f);
    }

    void Sampler::setupEnv (Env& e, const DrumEnvelope& src, double sampleRate,
                            double attackScale, double decayScale) noexcept
    {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        const double attackMs = juce::jmax (0.0, src.attackMs * juce::jmax (0.0, attackScale));
        const double decayMs = juce::jmax (0.0, src.decayMs * juce::jmax (0.0, decayScale));

        e.level = 0.0f;
        e.attackDelta = (float) (1.0 / juce::jmax (1.0, (attackMs / 1000.0) * rate));
        e.sustain = (float) juce::jlimit (0.0, 1.0, src.sustain);
        e.decayDelta = (float) ((1.0 - (double) e.sustain)
                                / juce::jmax (1.0, (decayMs / 1000.0) * rate));
        e.releaseSamples = (float) juce::jmax (1.0, (src.releaseMs / 1000.0) * rate);
        e.releaseDelta = 1.0f / e.releaseSamples;
        e.holdSamples = juce::jmax (0, (int) std::lround ((src.holdMs / 1000.0) * rate));
        e.stage = Env::Stage::Attack;
        e.releasing = false;
    }

    void Sampler::advanceEnv (Env& e) noexcept
    {
        switch (e.stage)
        {
            case Env::Stage::Attack:
                e.level += e.attackDelta;

                if (e.level >= 1.0f)
                {
                    e.level = 1.0f;
                    e.stage = e.holdSamples > 0 ? Env::Stage::Hold : Env::Stage::Decay;
                }
                break;

            case Env::Stage::Hold:
                if (--e.holdSamples <= 0)
                    e.stage = Env::Stage::Decay;
                break;

            case Env::Stage::Decay:
                e.level -= e.decayDelta;

                if (e.level <= e.sustain)
                {
                    e.level = e.sustain;
                    e.stage = Env::Stage::Sustain;
                }
                break;

            case Env::Stage::Sustain:
            case Env::Stage::Release:
                break;
        }
    }

    float Sampler::svfProcess (float in, float f, float q, Svf& s, int shape) noexcept
    {
        s.low += f * s.band;
        const float high = in - s.low - q * s.band;
        s.band += f * high;

        switch (shape)
        {
            case 3:  return s.band;           // band-pass
            case 4:  return high;             // high-pass
            case 5:  return s.low + high;     // band-reject (notch)
            default: return s.low;            // LP2 / one LP4 stage
        }
    }

    double Sampler::basePitchSemis (const DrumPad& padSettings, const DrumLayer& layer,
                                    float velocity, const VoiceMods& mods) noexcept
    {
        double semis = (double) padSettings.pitch
                       + (double) layer.tuneCoarse
                       + (double) layer.tuneFine / 100.0
                       + (double) mods.tuneSemis
                       + (double) padSettings.velocityToPitch * kVelocityPitchSemis
                             * (double) juce::jlimit (0.0f, 1.0f, velocity);

        // Keytrack: a pad played from a note other than its root transposes.
        if (layer.keyTrack && mods.note >= 0)
            semis += (double) (mods.note - layer.rootNote);

        return semis;
    }

    void Sampler::startVoice (int voice, int pad, const DrumPad& padSettings, const DrumLayer& layer,
                              SamplePtr sample, float velocity, double outputSampleRate,
                              int startDelaySamples, const VoiceMods& mods)
    {
        if (voice < 0 || voice >= kMaxVoices)
            return;

        auto& v = voices[(size_t) voice];

        // `sample` is taken by value on purpose, and it is safe to drop it on
        // this thread even on the early return below. The caller always holds it
        // as a copy of an entry in a borrowed Snapshot, and RtPublisher parks a
        // retired snapshot until the render clock has advanced two blocks past
        // the swap -- so for the whole of this render call the Snapshot still
        // owns a reference. Dropping this parameter can therefore never be the
        // last one, and ~Sample cannot run here.
        //
        // The voice itself must keep a shared_ptr (v.sample) rather than a raw
        // pointer: it sounds for many blocks, across any number of snapshot
        // swaps, so borrowing would dangle as soon as the pad is re-assigned.
        //
        // Whatever this voice was holding is handed to the message thread
        // rather than released here. If the queue is full, drop this hit
        // instead of running a destructor on the audio thread.
        if (! retireSample (v.sample))
            return;

        v.releaseIn = -1;
        v.releaseIsChoke = false;

        if (sample == nullptr || sample->numSamples() <= 0 || sample->numChannels() <= 0)
        {
            v.active = false;
            v.sample = nullptr;
            v.pad = -1;
            return;
        }

        const double outRate = outputSampleRate > 0.0 ? outputSampleRate : sr;
        const float vel = juce::jlimit (0.0f, 1.0f, velocity);
        const float scale = juce::jlimit (0.0f, 1.0f, padSettings.randomizationScale);
        const int total = sample->numSamples();
        const double sourceRate = sample->sampleRate;
        const int start = juce::jlimit (0, juce::jmax (0, total - 1), layer.sampleStart);
        const int end = layer.sampleEnd < 0 ? total
                                            : juce::jlimit (start + 1, total, layer.sampleEnd);

        v.stereoSource = sample->numChannels() > 1;
        v.sample = std::move (sample);
        v.pad = pad;
        v.channel = juce::jlimit (0, kDrumChannelCount - 1, padSettings.outputChannel);
        v.reverse = layer.direction != 0;
        v.loop = layer.loop;
        v.pingPong = layer.loop && layer.loopMode == 1;
        v.forward = ! v.reverse;
        v.startSample = start;
        v.endSample = end;
        v.loopStart = juce::jlimit (start, juce::jmax (start, end - 1), layer.loopStart);
        v.loopEnd = layer.loopEnd < 0 ? end
                                      : juce::jlimit (v.loopStart + 1, end, layer.loopEnd);
        v.crossfade = juce::jlimit (0, juce::jmax (0, (v.loopEnd - v.loopStart) / 2),
                                    layer.loopCrossfadeSamples);

        // --- pitch ---
        v.srRatio = sourceRate / outRate;
        v.pitchSemis = basePitchSemis (padSettings, layer, vel, mods)
                       + (double) layer.pitchRandom * (double) scale
                             * kPitchRandomSemis * (double) randomBipolar();
        v.glideSamples = 0;
        v.glidePos = 0;
        v.glideDelay = 0;

        v.pitchEnvSemis = ((double) padSettings.pitchEnvAmount - 0.5) * 2.0 * kPitchEnvRangeSemis;
        setupEnv (v.pitchEnv, padSettings.pitchEnv, outRate);

        // --- start position: region + MPC Offset + V>START + offset random ---
        const double region = (double) (end - start);
        double into = (double) juce::jmax (0, layer.offset)
                      + (double) vel * juce::jlimit (0.0, 1.0, (double) padSettings.velocityToStart) * region
                      + (double) layer.offsetRandom * (double) scale * (double) random01()
                            * (kOffsetRandomMs / 1000.0) * sourceRate;
        into = juce::jlimit (0.0, juce::jmax (0.0, region - 1.0), into);
        v.position = v.reverse ? (double) (end - 1) - into : (double) start + into;
        v.inLoop = v.loop && v.position >= (double) v.loopStart && v.position < (double) v.loopEnd;

        // --- level: velocity sensitivity + volume random ---
        const float sens = juce::jlimit (0.0f, 1.0f, padSettings.velocitySensitivity);
        const float velGain = 1.0f - sens * (1.0f - vel);
        const float volRandom = 1.0f - juce::jlimit (0.0f, 1.0f, layer.volumeRandom) * scale * random01();
        v.gain = juce::jlimit (0.0f, 4.0f, padSettings.volume * layer.volume) * velGain * volRandom;

        // --- pan: pad position + layer offset + velocity + random ---
        v.basePan = (float) juce::jlimit (0.0, 1.0,
                                          (double) padSettings.pan + ((double) layer.pan - 0.5)
                                              + (double) padSettings.velocityToPan * ((double) vel - 0.5)
                                              + (double) layer.panRandom * (double) scale
                                                    * 0.5 * (double) randomBipolar());
        v.send1 = juce::jlimit (0.0f, 1.0f, padSettings.send1);
        v.send2 = juce::jlimit (0.0f, 1.0f, padSettings.send2);

        // --- amp envelope ---
        DrumEnvelope ampEnv = padSettings.ampEnv;
        const DrumEnvelope defaults;

        // Programs that predate the pad amp envelope set only the layer's
        // legacy attack/release; keep them sounding exactly as before.
        if (ampEnv.attackMs == defaults.attackMs && ampEnv.decayMs == defaults.decayMs
            && ampEnv.sustain == defaults.sustain && ampEnv.releaseMs == defaults.releaseMs
            && ampEnv.holdMs == defaults.holdMs)
        {
            ampEnv.attackMs = layer.attackMs;
            ampEnv.releaseMs = layer.releaseMs;
        }

        const double attackScale = (double) mods.attackScale
                                   * (1.0 - (double) padSettings.velocityToVolumeAttack * (double) vel)
                                   * (1.0 + (double) padSettings.attackRandom * (double) scale * (double) randomBipolar());
        const double decayScale = (double) mods.decayScale
                                  * (1.0 + (double) padSettings.decayRandom * (double) scale * (double) randomBipolar());
        setupEnv (v.amp, ampEnv, outRate, attackScale, decayScale);

        // --- filter ---
        const int shape = juce::jlimit (0, 5, padSettings.csFilterShape);
        const double cutoff01 = juce::jlimit (0.0, 1.0,
                                              (double) padSettings.filterCutoff01
                                                  - (double) padSettings.velocityToFilter * (1.0 - (double) vel)
                                                  + (double) mods.cutoffOffset
                                                  + (double) padSettings.cutoffRandom * (double) scale
                                                        * 0.5 * (double) randomBipolar());
        const double envAmount = (double) padSettings.filterEnvAmount
                                 * (1.0 - (double) padSettings.velocityToFilterEnvelope * (1.0 - (double) vel));
        const double lfoCutoffDepth = padSettings.lfoCutoff / 100.0 * 0.5;

        v.filterShape = shape;
        v.filterActive = shape != 0
                         && (cutoff01 < 0.9999 || std::abs (envAmount) > 1.0e-6 || std::abs (lfoCutoffDepth) > 1.0e-6);
        v.svfL = {};
        v.svfR = {};

        if (v.filterActive)
        {
            // LP4 cascades two resonant stages, so it needs less per-stage
            // resonance than a single stage to stay stable; BP/HP sit between.
            const double maxRes = shape == 2 ? 0.75 : (shape == 1 ? 0.95 : 0.85);
            const double res = juce::jlimit (0.0, maxRes,
                                             (double) padSettings.filterResonance01
                                                 + (double) padSettings.resonanceRandom * (double) scale
                                                       * 0.5 * (double) randomBipolar());
            const int note = mods.note >= 0 ? mods.note : 60;
            const double keytrack = std::pow (2.0, (double) (note - 60) / 12.0 * (double) padSettings.filterKeytrack);

            v.filterQ = (float) (1.0 - 0.95 * res);
            v.filterEnvAmount = (float) envAmount;
            v.filterMinHz = 20.0f;
            v.filterMaxHz = (float) (0.45 * sr);
            v.filterRangeHz = v.filterMaxHz - v.filterMinHz;
            v.filterBaseHz = (float) juce::jlimit ((double) v.filterMinHz, (double) v.filterMaxHz,
                                                   20.0 * std::pow ((double) v.filterMaxHz / 20.0, cutoff01) * keytrack);

            DrumEnvelope filterEnv = padSettings.filterEnv;
            filterEnv.attackMs *= juce::jmax (0.0, 1.0 - (double) padSettings.velocityToFilterAttack * (double) vel);
            setupEnv (v.filt, filterEnv, outRate);
        }
        else
        {
            v.filterF = 0.0f;
            v.filterQ = 1.0f;
            v.filterEnvAmount = 0.0f;
            setupEnv (v.filt, padSettings.filterEnv, outRate);
        }

        // --- LFO ---
        v.lfoType = juce::jlimit (0, 4, padSettings.lfoType);
        v.lfoPitchSemis = padSettings.lfoPitch / 100.0 * kLfoPitchSemis;
        v.lfoCutoff = (float) lfoCutoffDepth;
        v.lfoVolume = (float) juce::jlimit (0.0, 1.0, std::abs (padSettings.lfoVolume) / 100.0);
        v.lfoPan = (float) (padSettings.lfoPan / 100.0 * 0.5);
        v.lfoActive = std::abs (v.lfoPitchSemis) > 1.0e-6 || std::abs (v.lfoCutoff) > 1.0e-6
                      || v.lfoVolume > 1.0e-6f || std::abs (v.lfoPan) > 1.0e-6f;

        {
            const int sync = juce::jlimit (0, 16, padSettings.lfoSync);
            const double hz = sync > 0
                                  ? (juce::jmax (1.0, mods.tempoBpm) / 60.0) / kLfoSyncBeats[sync]
                                  : juce::jlimit (0.01, 50.0, padSettings.lfoRate);
            v.lfoInc = hz / outRate;
            // Free-running unless Reset: every voice sees the same phase.
            v.lfoPhase = padSettings.lfoReset ? 0.0 : std::fmod ((double) sampleClock * v.lfoInc, 1.0);
            v.lfoHold = randomBipolar();
            v.lfoValue = 0.0f;
        }

        v.tremolo = 1.0f;
        v.controlCountdown = 0;
        updateControl (v);

        v.startDelay = juce::jmax (0, startDelaySamples);
        v.active = true;
    }

    void Sampler::updateControl (Voice& v) noexcept
    {
        if (v.lfoActive)
            v.lfoValue = lfoShape (v.lfoType, v.lfoPhase, v.lfoHold);

        double semis = v.pitchSemis;

        if (v.glideSamples > 0 && v.glideDelay <= 0)
        {
            const double t = juce::jlimit (0.0, 1.0, (double) v.glidePos / (double) v.glideSamples);
            semis = v.glideFrom + (v.glideTo - v.glideFrom) * t;
        }

        semis += v.pitchEnvSemis * (double) v.pitchEnv.level;

        if (v.lfoActive)
            semis += v.lfoPitchSemis * (double) v.lfoValue;

        v.rate = juce::jmax (0.0001, v.srRatio * std::pow (2.0, semis / 12.0));

        // Pan: constant-power for mono, balance for stereo (one law, applied once).
        const double pan = juce::jlimit (0.0, 1.0, (double) v.basePan
                                                       + (v.lfoActive ? (double) v.lfoPan * (double) v.lfoValue : 0.0));

        if (v.stereoSource)
        {
            v.panL = (float) juce::jmin (1.0, 2.0 * (1.0 - pan));
            v.panR = (float) juce::jmin (1.0, 2.0 * pan);
        }
        else
        {
            const double angle = pan * kPi * 0.5;
            v.panL = (float) std::cos (angle);
            v.panR = (float) std::sin (angle);
        }

        v.tremolo = v.lfoActive ? 1.0f - v.lfoVolume * (0.5f - 0.5f * v.lfoValue) : 1.0f;

        if (v.filterActive)
        {
            double hz = (double) v.filterBaseHz
                        + (double) v.filterEnvAmount * (double) v.filt.level * (double) v.filterRangeHz;

            if (v.lfoActive && v.lfoCutoff != 0.0f)
                hz *= std::pow ((double) v.filterMaxHz / 20.0, (double) v.lfoCutoff * (double) v.lfoValue);

            hz = juce::jlimit ((double) v.filterMinHz, (double) v.filterMaxHz, hz);

            // Chamberlin stability needs f < sqrt (q^2 + 4) - q.
            const double fBound = (std::sqrt ((double) v.filterQ * (double) v.filterQ + 4.0)
                                   - (double) v.filterQ) * 0.99;
            v.filterF = (float) juce::jmin (2.0 * std::sin (kPi * hz / sr), fBound);
        }
    }

    void Sampler::glideTo (int voice, double targetSemis, double glideMs, int delaySamples) noexcept
    {
        if (voice < 0 || voice >= kMaxVoices)
            return;

        auto& v = voices[(size_t) voice];

        if (! v.active)
            return;

        double current = v.pitchSemis;

        if (v.glideSamples > 0 && v.glideDelay <= 0)
            current = v.glideFrom + (v.glideTo - v.glideFrom)
                                        * juce::jlimit (0.0, 1.0, (double) v.glidePos / (double) v.glideSamples);

        v.glideFrom = current;
        v.glideTo = targetSemis;
        v.glideSamples = juce::jmax (1, (int) std::lround (juce::jmax (0.0, glideMs) / 1000.0 * sr));
        v.glidePos = 0;
        v.glideDelay = juce::jmax (0, delaySamples);
        v.pitchSemis = targetSemis;
    }

    void Sampler::beginRelease (Voice& v, bool choke) noexcept
    {
        if (v.amp.releasing)
            return;

        float samples = v.amp.releaseSamples;

        if (choke)
            samples = juce::jmin (samples, (float) juce::jmax (1.0, kChokeFadeMs / 1000.0 * sr));

        v.amp.releasing = true;
        v.amp.stage = Env::Stage::Release;
        v.amp.releaseDelta = v.amp.level > 0.0f ? v.amp.level / samples : 1.0f;

        if (v.filterActive && ! v.filt.releasing)
        {
            v.filt.releasing = true;
            v.filt.stage = Env::Stage::Release;
            v.filt.releaseDelta = v.filt.level > 0.0f ? v.filt.level / v.filt.releaseSamples : 1.0f;
        }

        if (! v.pitchEnv.releasing)
        {
            v.pitchEnv.releasing = true;
            v.pitchEnv.stage = Env::Stage::Release;
            v.pitchEnv.releaseDelta = v.pitchEnv.level > 0.0f ? v.pitchEnv.level / v.pitchEnv.releaseSamples : 1.0f;
        }
    }

    void Sampler::releaseVoice (int voice)
    {
        releaseVoiceAt (voice, 0, false);
    }

    void Sampler::releaseVoiceAt (int voice, int delaySamples, bool choke)
    {
        if (voice < 0 || voice >= kMaxVoices)
            return;

        auto& v = voices[(size_t) voice];

        if (! v.active || v.amp.releasing)
            return;

        // A voice that has not started yet by the time it is choked never sounds.
        if (v.startDelay > 0 && delaySamples <= v.startDelay)
        {
            v.active = false;
            retireSample (v.sample);
            return;
        }

        if (delaySamples <= 0)
        {
            beginRelease (v, choke);
            return;
        }

        // Keep the earliest pending release.
        if (v.releaseIn < 0 || delaySamples < v.releaseIn)
        {
            v.releaseIn = delaySamples;
            v.releaseIsChoke = choke;
        }
    }

    void Sampler::render (std::array<juce::AudioBuffer<float>, kDrumChannelCount>& channelBuffers,
                          int numSamples,
                          std::array<juce::AudioBuffer<float>, 2>* sends)
    {
        for (auto& v : voices)
        {
            if (! v.active || v.sample == nullptr)
                continue;

            const auto& sample = *v.sample;

            auto& out = channelBuffers[(size_t) juce::jlimit (0, kDrumChannelCount - 1, v.channel)];

            // Loop bounds apply only once the voice has entered the loop: a
            // sustain loop with loopStart > start plays its head through once
            // (it used to wrap on the first sample and skip the attack).
            double lower = v.loop && v.inLoop ? (double) v.loopStart : (double) v.startSample;
            double upper = v.loop && v.inLoop ? (double) v.loopEnd : (double) v.endSample;

            for (int i = 0; i < numSamples; ++i)
            {
                if (v.releaseIn >= 0)
                {
                    if (v.releaseIn == 0)
                    {
                        v.releaseIn = -1;
                        beginRelease (v, v.releaseIsChoke);
                    }
                    else
                    {
                        --v.releaseIn;
                    }
                }

                if (v.startDelay > 0)
                {
                    --v.startDelay;
                    continue;
                }

                if (v.loop && ! v.inLoop
                    && (v.forward ? v.position >= (double) v.loopStart
                                  : v.position < (double) v.loopEnd))
                {
                    v.inLoop = true;
                    lower = (double) v.loopStart;
                    upper = (double) v.loopEnd;
                }

                if (! v.amp.releasing)
                    advanceEnv (v.amp);

                if (v.filterActive && ! v.filt.releasing)
                    advanceEnv (v.filt);

                if (! v.pitchEnv.releasing)
                    advanceEnv (v.pitchEnv);
                else
                    v.pitchEnv.level = juce::jmax (0.0f, v.pitchEnv.level - v.pitchEnv.releaseDelta);

                if (v.glideSamples > 0)
                {
                    if (v.glideDelay > 0)
                        --v.glideDelay;
                    else if (v.glidePos < v.glideSamples)
                        ++v.glidePos;
                }

                if (v.lfoActive)
                {
                    v.lfoPhase += v.lfoInc;

                    if (v.lfoPhase >= 1.0)
                    {
                        v.lfoPhase -= std::floor (v.lfoPhase);
                        v.lfoHold = randomBipolar();
                    }
                }

                if (--v.controlCountdown <= 0)
                {
                    updateControl (v);
                    v.controlCountdown = kControlInterval;
                }

                // Equal-power loop crossfade: blend the tail with the head near
                // the seam. Ping-pong loops reverse instead and need no blend.
                bool crossfading = false;
                double headPos = 0.0;
                float blendAmount = 0.0f;

                if (v.loop && v.inLoop && ! v.pingPong && v.crossfade > 0)
                {
                    const double into = v.forward
                                            ? v.position - (upper - (double) v.crossfade)
                                            : (lower + (double) v.crossfade) - v.position;

                    if (into >= 0.0 && into < (double) v.crossfade)
                    {
                        crossfading = true;
                        headPos = v.forward ? lower + into : upper - into;
                        blendAmount = juce::jlimit (0.0f, 1.0f, (float) (into / (double) v.crossfade));
                    }
                }

                float left = 0.0f, right = 0.0f;
                bandlimited::readFrame (sample, v.position, v.rate, left, right);

                if (crossfading)
                {
                    float headL = 0.0f, headR = 0.0f;
                    bandlimited::readFrame (sample, headPos, v.rate, headL, headR);
                    const float a = (float) std::cos (blendAmount * juce::MathConstants<float>::halfPi);
                    const float b = (float) std::sin (blendAmount * juce::MathConstants<float>::halfPi);
                    left = left * a + headL * b;
                    right = right * a + headR * b;
                }

                if (v.filterActive)
                {
                    const float f = v.filterF;
                    left = svfProcess (left, f, v.filterQ, v.svfL[0], v.filterShape);

                    if (v.filterShape == 2)
                        left = svfProcess (left, f, v.filterQ, v.svfL[1], 1);

                    right = svfProcess (right, f, v.filterQ, v.svfR[0], v.filterShape);

                    if (v.filterShape == 2)
                        right = svfProcess (right, f, v.filterQ, v.svfR[1], 1);
                }

                const float gain = v.gain * v.amp.level * v.tremolo;
                const float outL = left * gain * v.panL;
                const float outR = right * gain * v.panR;
                out.addSample (0, i, outL);
                out.addSample (1, i, outR);

                if (sends != nullptr)
                {
                    if (v.send1 > 0.0f)
                    {
                        (*sends)[0].addSample (0, i, outL * v.send1);
                        (*sends)[0].addSample (1, i, outR * v.send1);
                    }

                    if (v.send2 > 0.0f)
                    {
                        (*sends)[1].addSample (0, i, outL * v.send2);
                        (*sends)[1].addSample (1, i, outR * v.send2);
                    }
                }

                if (v.amp.releasing)
                {
                    v.amp.level -= v.amp.releaseDelta;

                    if (v.amp.level <= 0.0f)
                    {
                        v.amp.level = 0.0f;
                        v.active = false;
                        break;
                    }
                }

                if (v.filterActive && v.filt.releasing)
                    v.filt.level = juce::jmax (0.0f, v.filt.level - v.filt.releaseDelta);

                v.position += v.forward ? v.rate : -v.rate;

                if (v.loop && v.pingPong)
                {
                    // Reflect at each bound until the position is back inside
                    // the loop (a rate longer than the span needs several).
                    const double span = upper - lower;

                    if (span > 0.0)
                    {
                        for (int guard = 0;
                             guard < 4096 && (v.position > upper || v.position < lower);
                             ++guard)
                        {
                            if (v.position > upper)
                            {
                                v.position = upper - (v.position - upper);
                                v.forward = false;
                            }
                            else if (v.position < lower)
                            {
                                v.position = lower + (lower - v.position);
                                v.forward = true;
                            }
                        }

                        v.position = juce::jlimit (lower, upper, v.position);
                    }
                }
                else
                {
                    if (v.position >= upper)
                    {
                        if (v.loop)
                            v.position = lower + (double) v.crossfade + (v.position - upper);
                        else
                        {
                            v.active = false;
                            break;
                        }
                    }
                    else if (v.position < lower)
                    {
                        if (v.loop)
                            v.position = upper - (double) v.crossfade - (lower - v.position);
                        else
                        {
                            v.active = false;
                            break;
                        }
                    }

                    if (v.loop && upper > lower)
                    {
                        const double span = upper - lower;

                        if (v.position >= upper || v.position < lower)
                            v.position = lower + std::fmod (v.position - lower + span, span);
                    }
                }
            }

            if (! v.active)
            {
                v.releaseIn = -1;
                retireSample (v.sample);
            }
        }

        sampleClock += (std::uint64_t) juce::jmax (0, numSamples);
    }
}
