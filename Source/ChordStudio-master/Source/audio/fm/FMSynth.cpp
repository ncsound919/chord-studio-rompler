#include "FMSynth.h"
#include <cstdlib>
#include "SineTable.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cs::fm
{
    namespace
    {
        float clampUnit (float v)
        {
            return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        }

        int toVelocity (float v)
        {
            return static_cast<int> (clampUnit (v) * 127.0f + 0.5f);
        }

        // Cubic soft clipper: transparent for small signals, saturates at ±1
        // instead of hard-clipping dense chords.
        float softClip (float x)
        {
            if (x >= 1.5f) return 1.0f;
            if (x <= -1.5f) return -1.0f;
            return x - (4.0f / 27.0f) * x * x * x;
        }

        // Voice-sum headroom (-12 dB). A voice renders at up to full scale, and
        // they were summed at unity into the output soft clipper: a four-note
        // chord saturated 18 of the 26 factory patches, and an eight-role mix
        // reached +11..+12 dBFS before the WAV writer clamped it. With this a
        // chord sits in the clipper's near-linear region and a full
        // arrangement leaves headroom (see MusicalAcceptanceTests M13 and the
        // J13 soak).
        constexpr float kVoiceHeadroom = 0.25f;

        constexpr int kModFrames = 32;   // modulation sub-block size
        constexpr int kDeclick = 192;    // ~4 ms fade-in (and ghost fade-out) at 48 kHz
        constexpr double kPi = 3.14159265358979323846;

        double besselI0 (double x)
        {
            double sum = 1.0, term = 1.0;

            for (int k = 1; k < 40; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }

            return sum;
        }

        // Lowpass at 0.90 of the host Nyquist (in cycles per oversampled
        // sample), Kaiser beta 8: flat to ~21 kHz at 48 kHz. (0.51 of Nyquist,
        // as this used to read, is 12 kHz and rolled off the whole top octave.)
        const std::array<float, FMSynth::kDecimTaps>& decimTaps()
        {
            static const std::array<float, FMSynth::kDecimTaps> taps = []
            {
                std::array<float, FMSynth::kDecimTaps> h {};
                constexpr int n = FMSynth::kDecimTaps;
                constexpr double fc = 0.90 / (2.0 * FMSynth::kOversample);
                constexpr double beta = 8.0;
                const double norm = besselI0 (beta);
                double sum = 0.0;
                std::array<double, FMSynth::kDecimTaps> d {};

                for (int i = 0; i < n; ++i)
                {
                    const double m = (double) i - (n - 1) / 2.0;
                    const double ideal = 2.0 * fc * (std::abs (m) < 1.0e-9 ? 1.0 : std::sin (2.0 * kPi * fc * m) / (2.0 * kPi * fc * m));
                    const double r = 2.0 * (double) i / (double) (n - 1) - 1.0;
                    d[(size_t) i] = ideal * besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
                    sum += d[(size_t) i];
                }

                for (int i = 0; i < n; ++i)
                    h[(size_t) i] = (float) (d[(size_t) i] / sum);

                return h;
            }();

            return taps;
        }
    }

    float FMSynth::Decimator::process (const float* in)
    {
        for (int k = 0; k < kOversample; ++k)
        {
            x[(size_t) pos] = in[k];
            x[(size_t) (pos + kDecimTaps)] = in[k];
            pos = (pos + 1) % kDecimTaps;
        }

        // x[pos .. pos + kDecimTaps) holds the history oldest-first.
        const auto& h = decimTaps();
        const float* hist = x.data() + pos;
        float acc = 0.0f;

        for (int k = 0; k < kDecimTaps; ++k)
            acc += h[(size_t) k] * hist[k];

        return acc;
    }

    FMSynth::FMSynth()
    {
        publishedPatch = FMPatch();
    }

    FMSynth::~FMSynth() = default;

    void FMSynth::Chorus::prepare (double sr)
    {
        sampleRate = sr > 0.0 ? sr : 44100.0;
        buffer.assign (static_cast<size_t> (sampleRate * 0.05) + 4, 0.0f);
        reset();
    }

    void FMSynth::Chorus::reset()
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        write = 0;
        phase = 0.0;
    }

    void FMSynth::Chorus::process (float x, double rateHz, float depth01,
                                   float& wetL, float& wetR)
    {
        if (buffer.empty())
        {
            wetL = x;
            wetR = x;
            return;
        }

        buffer[write] = x;

        phase += rateHz / sampleRate;
        if (phase >= 1.0) phase -= std::floor (phase);

        const double size = static_cast<double> (buffer.size());
        const double dev = static_cast<double> (depth01) * 0.004 * sampleRate;

        auto readTap = [&] (double delaySamples)
        {
            double pos = static_cast<double> (write) - delaySamples;

            while (pos < 0.0) pos += size;

            const size_t i0 = static_cast<size_t> (pos) % buffer.size();
            const size_t i1 = (i0 + 1) % buffer.size();
            const double frac = pos - std::floor (pos);

            return static_cast<double> (buffer[i0] * (1.0 - frac) + buffer[i1] * frac);
        };

        const double dL = 0.006 * sampleRate + dev * (0.5 + 0.5 * sineLookup (phase));

        double phaseR = phase + 0.33;
        phaseR -= std::floor (phaseR);
        const double dR = 0.009 * sampleRate + dev * (0.5 + 0.5 * sineLookup (phaseR));

        wetL = static_cast<float> (readTap (dL));
        wetR = static_cast<float> (readTap (dR));

        write = (write + 1) % buffer.size();
    }

    void FMSynth::prepare (double newSampleRate)
    {
        initSineTable();
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;

        modEngine.prepare (sampleRate);
        chorus.prepare (sampleRate);
        oversample.resize ((size_t) (kOversample * kModFrames * 2));
        mixL.assign ((size_t) (kOversample * kModFrames), 0.0f);
        mixR.assign ((size_t) (kOversample * kModFrames), 0.0f);
        decimL.reset();
        decimR.reset();

        for (auto& v : voices)
        {
            v.chip.prepare (sampleRate * kOversample);
            v.analog.prepare (sampleRate * kOversample);
            v.engine = FMPatch::kEngineCS6;
            v.glideSemis = 0.0f;
            v.midiNote = -1;
            v.velocity = 0;
            v.ramp = 0;
            v.seq = 0;
            v.keydown = false;
            v.sustained = false;
            v.live = false;
        }

        sustainDown = false;
        nextSeq = 0;
        pitchBendNormalized = 0.0f;
        recentNotes.fill (-1);
        prepared = true;
    }

    void FMSynth::reset()
    {
        for (auto& v : voices)
        {
            v.chip.reset();
            v.analog.reset();
            v.midiNote = -1;
            v.glideSemis = 0.0f;
            v.keydown = false;
            v.sustained = false;
            v.live = false;
            v.fadeOut = 0;
        }

        decimL.reset();
        decimR.reset();
        recentNotes.fill (-1);
        chorus.reset();
        modEngine.reset();
    }

    void FMSynth::setPatch (const FMPatch& newPatch)
    {
        const int active = activePatchIndex.load();

        // Pick a slot that is neither being read (active) nor the last one
        // published (which the reader may be about to adopt). With three slots
        // at least one is always free.
        int next = -1;

        for (int i = 0; i < 3; ++i)
        {
            const int candidate = (lastPendingIndex + 1 + i + 3) % 3;

            if (candidate != active && candidate != lastPendingIndex)
            {
                next = candidate;
                break;
            }
        }

        if (next < 0)
            next = (lastPendingIndex + 1) % 3;

        patchBuffers[(size_t) next] = newPatch;
        lastPendingIndex = next;
        publishedPatch = newPatch;
        pendingPatchIndex.store (next);
        patchPending.store (true);
    }

    void FMSynth::applyStack (Voice& v, const FMPatch& patch)
    {
        const int size = std::max (1, v.stackSize);
        const float pos = size == 1 ? 0.0f
                                    : 2.0f * static_cast<float> (v.stackIndex) / static_cast<float> (size - 1) - 1.0f;

        // Up to +/-50 cents at the outer voices of the stack.
        v.detuneSemis = pos * (static_cast<float> (patch.unisonDetune) / 99.0f) * 0.5f;

        // A stack spreads across the field; a single voice pans by key
        // (C1..C7 maps to left..right) so chords open up instead of collapsing.
        const float keyPos = std::clamp (static_cast<float> (v.midiNote - 60) / 36.0f, -1.0f, 1.0f);
        const float pan = (size > 1 ? pos : keyPos) * (static_cast<float> (patch.spread) / 99.0f);

        // Balance law: centre is unity on both sides, so spread 0 renders
        // exactly as the old mono output did.
        v.panL = std::min (1.0f, 1.0f - pan);
        v.panR = std::min (1.0f, 1.0f + pan);
        v.gain = 1.0f / std::sqrt (static_cast<float> (size));
    }

    void FMSynth::adoptPendingPatch()
    {
        if (! patchPending.exchange (false))
            return;

        activePatchIndex.store (pendingPatchIndex.load());
        const FMPatch& patch = patchBuffers[(size_t) activePatchIndex.load()];

        for (auto& v : voices)
        {
            if (! v.live)
                continue;

            if (patch.engine != v.engine)
            {
                if (! v.keydown)
                {
                    // A released voice cannot be retriggered on the new engine
                    // (noteOff would never match it), so drop it.
                    v.chip.reset();
                    v.analog.reset();
                    v.live = false;
                    v.sustained = false;
                    continue;
                }

                v.engine = patch.engine;

                if (v.engine == FMPatch::kEngineAnalog)
                {
                    v.chip.reset();
                    v.analog.noteOn (patch, v.midiNote, v.velocity);
                }
                else
                {
                    v.analog.reset();
                    v.chip.noteOn (patch, v.midiNote, v.velocity);
                }
            }
            else if (v.engine == FMPatch::kEngineAnalog)
            {
                v.analog.updatePatch (patch);
            }
            else
            {
                v.chip.updatePatch (patch);
            }

            // Detune / spread knobs act on held notes too.
            applyStack (v, patch);
        }
    }

    int FMSynth::findVoiceForNoteOn (int midiNote)
    {
        // Test seam: the pre-fix allocator stays reachable so the regression
        // check can be SEEN to fail. Two binaries is not good enough -- comparing
        // across an edit/restore cycle is how a stale build gets compared to a
        // fresh one (see the mixer ramp bug and
        // Coding lessons/2026-10-05-stale-binaries-made-a-green-suite-describe-
        // deleted-code.md). One binary, two rules, chosen at first note-on.
        // Defaults to the correct rule; unset in production.
        static const bool useOldRule = [] {
            const char* v = std::getenv ("CS_FM_OLD_STEAL");
            return v != nullptr && v[0] == '1';
        }();

        if (useOldRule)
        {
            // The pre-fix rule: free -> released -> oldest, with no same-pitch
            // preference and no protection of the lowest/topmost notes.
            for (int i = 0; i < kMaxVoices; ++i)
                if (! voices[(size_t) i].live)
                    return i;

            for (int i = 0; i < kMaxVoices; ++i)
                if (! voices[(size_t) i].keydown)
                    return i;

            int oldest = 0;
            uint32_t oldestSeq = voices[0].seq;

            for (int i = 1; i < kMaxVoices; ++i)
                if (voices[(size_t) i].seq < oldestSeq)
                {
                    oldestSeq = voices[(size_t) i].seq;
                    oldest = i;
                }

            return oldest;
        }

        // Voice stealing, following JUCE's Synthesiser::findVoiceToSteal
        // (juce_Synthesiser.cpp:525) rather than "oldest wins". The old
        // allocator returned the oldest voice whenever none was free, which cut
        // an UNRELATED chord tone -- and because the lowest note is struck first
        // it was the bass that died first. That is the reported "voices cut off
        // at weird points". Priority, in JUCE's order:
        //   1. a free voice
        //   2. the oldest voice already playing THIS pitch (a re-strike takes
        //      its own voice, so nothing else is disturbed)
        //   3. the oldest released voice (no finger on it)
        //   4. the oldest voice that is unprotected: the lowest and highest
        //      sounding notes are protected because they anchor a chord
        //   5. everything protected -> highest, then lowest
        auto& vs = voices;

        for (int i = 0; i < kMaxVoices; ++i)
            if (! vs[(size_t) i].live)
                return i;

        int oldestSamePitch = -1;
        uint32_t samePitchSeq = 0;

        for (int i = 0; i < kMaxVoices; ++i)
            if (vs[(size_t) i].midiNote == midiNote)
                if (oldestSamePitch < 0 || vs[(size_t) i].seq < samePitchSeq)
                {
                    oldestSamePitch = i;
                    samePitchSeq = vs[(size_t) i].seq;
                }

        if (oldestSamePitch >= 0)
            return oldestSamePitch;

        int oldestReleased = -1;
        uint32_t releasedSeq = 0;

        for (int i = 0; i < kMaxVoices; ++i)
            if (! vs[(size_t) i].keydown)
                if (oldestReleased < 0 || vs[(size_t) i].seq < releasedSeq)
                {
                    oldestReleased = i;
                    releasedSeq = vs[(size_t) i].seq;
                }

        if (oldestReleased >= 0)
            return oldestReleased;

        // Protect the lowest and highest sounding notes of what is held.
        int low = -1, top = -1;

        for (int i = 0; i < kMaxVoices; ++i)
        {
            if (! vs[(size_t) i].keydown)
                continue;

            if (low < 0 || vs[(size_t) i].midiNote < vs[(size_t) low].midiNote)
                low = i;

            if (top < 0 || vs[(size_t) i].midiNote > vs[(size_t) top].midiNote)
                top = i;
        }

        if (top == low)
            top = -1;

        int oldestUnprotected = -1;
        uint32_t unprotectedSeq = 0;

        for (int i = 0; i < kMaxVoices; ++i)
        {
            if (i == low || i == top)
                continue;

            if (oldestUnprotected < 0 || vs[(size_t) i].seq < unprotectedSeq)
            {
                oldestUnprotected = i;
                unprotectedSeq = vs[(size_t) i].seq;
            }
        }

        if (oldestUnprotected >= 0)
            return oldestUnprotected;

        // Only protected voices remain. JUCE gives the bass priority for a
        // duophonic case and the top note otherwise.
        return top >= 0 ? top : (low >= 0 ? low : 0);
    }

    void FMSynth::noteOn (int midiNote, float velocity)
    {
        if (! prepared)
            return;

        const int vel = toVelocity (velocity);

        if (vel <= 0)
        {
            noteOff (midiNote);
            return;
        }

        // A patch published just before this note must apply to it, not only
        // from the next render block.
        adoptPendingPatch();

        modEngine.noteOn (velocity, midiNote);

        const auto& patch = patchBuffers[(size_t) activePatchIndex.load()];
        const int engine = patch.engine;
        const int stack = std::clamp (patch.unison, 1, kMaxUnison);

        // Glide source (CS-6 only): the nearest recently struck key.
        float glideFrom = 0.0f;

        if (engine == FMPatch::kEngineCS6 && patch.glide > 0)
        {
            int best = -1;

            for (int n : recentNotes)
                if (n >= 0 && (best < 0 || std::abs (n - midiNote) < std::abs (best - midiNote)))
                    best = n;

            if (best >= 0)
                glideFrom = static_cast<float> (best - midiNote);
        }

        recentNotes[(size_t) recentPos] = midiNote;
        recentPos = (recentPos + 1) % (int) recentNotes.size();

        // Hands a sounding voice's state to a free slot that fades it out, so
        // the slot can restart without a discontinuity.
        auto spawnGhost = [this] (const Voice& from)
        {
            if (! from.live)
                return;

            for (auto& g : voices)
            {
                if (g.live || &g == &from)
                    continue;

                g = from;
                g.fadeOut = kDeclick;
                g.ramp = kDeclick;      // already faded in
                g.midiNote = -1;
                g.keydown = false;
                g.sustained = false;
                g.seq = 0;
                return;
            }
        };

        // Retriggering a held key: every copy in its stack becomes a fading
        // ghost and its slot is freed for the new stack below.
        for (auto& v : voices)
        {
            if (v.live && v.keydown && v.midiNote == midiNote && v.fadeOut == 0)
            {
                spawnGhost (v);
                v.chip.reset();
                v.analog.reset();
                v.live = false;
                v.keydown = false;
                v.sustained = false;
            }
        }

        for (int k = 0; k < stack; ++k)
        {
            auto& v = voices[(size_t) findVoiceForNoteOn (midiNote)];

            if (v.live && v.fadeOut == 0)
                spawnGhost (v);

            v.glideSemis = glideFrom;

            v.fadeOut = 0;
            v.midiNote = midiNote;
            v.velocity = vel;
            v.keydown = true;
            v.sustained = sustainDown;
            v.live = true;
            v.seq = nextSeq++;
            v.engine = engine;
            v.ramp = 0;
            v.stackIndex = k;
            v.stackSize = stack;
            applyStack (v, patch);

            if (engine == FMPatch::kEngineAnalog)
                v.analog.noteOn (patch, midiNote, vel);
            else
                v.chip.noteOn (patch, midiNote, vel);
        }
    }

    void FMSynth::noteOff (int midiNote)
    {
        modEngine.noteOff();

        // Releases the whole unison stack for this key.
        for (auto& v : voices)
        {
            if (v.keydown && v.midiNote == midiNote)
            {
                v.keydown = false;

                if (sustainDown)
                    v.sustained = true;
                else if (v.engine == FMPatch::kEngineAnalog)
                    v.analog.noteOff();
                else
                    v.chip.noteOff();
            }
        }
    }

    void FMSynth::allNotesOff()
    {
        for (auto& v : voices)
        {
            if (v.live)
            {
                v.chip.noteOff();
                v.analog.noteOff();
            }

            v.keydown = false;
            v.sustained = false;
        }

        modEngine.noteOff();
    }

    void FMSynth::setSustain (bool down)
    {
        sustainDown = down;

        if (! down)
        {
            for (auto& v : voices)
            {
                if (v.sustained && ! v.keydown)
                {
                    if (v.engine == FMPatch::kEngineAnalog)
                        v.analog.noteOff();
                    else
                        v.chip.noteOff();

                    v.sustained = false;
                }
            }
        }
    }

    void FMSynth::setPitchBend (float normalized)
    {
        pitchBendNormalized = normalized < -1.0f ? -1.0f : (normalized > 1.0f ? 1.0f : normalized);
    }

    void FMSynth::setModWheel (float normalized)
    {
        modEngine.setModWheel (normalized);
    }

    namespace
    {
        // Patch volume: 80 = unity, 0.4 dB per step, 0 = silent.
        float volumeToGain (int volume)
        {
            if (volume <= 0)
                return 0.0f;

            return std::pow (10.0f, (static_cast<float> (volume) - 80.0f) * 0.4f / 20.0f);
        }

        // Portamento time constant, 5 ms (glide 1) .. 2 s (glide 99).
        double glideSeconds (int glide)
        {
            return 0.005 * std::pow (400.0, (std::clamp (glide, 1, 99) - 1) / 98.0);
        }
    }

    void FMSynth::render (float* const* output, int numChannels, int numSamples)
    {
        if (output == nullptr || numChannels <= 0 || numSamples <= 0 || output[0] == nullptr)
            return;

        float* ch0 = output[0];
        float* ch1 = (numChannels >= 2 && output[1] != nullptr) ? output[1] : nullptr;

        adoptPendingPatch();

        const FMPatch& activePatch = patchBuffers[(size_t) activePatchIndex.load()];

        std::fill (ch0, ch0 + numSamples, 0.0f);
        if (ch1 != nullptr) std::fill (ch1, ch1 + numSamples, 0.0f);

        const size_t overNeeded = static_cast<size_t> (kOversample * kModFrames);

        if (oversample.size() < overNeeded || mixL.size() < overNeeded || mixR.size() < overNeeded)
            return;

        const float bendRange = 12.0f * (activePatch.pitchModSens / 7.0f);
        const float patchGain = volumeToGain (activePatch.volume);
        const double glideTau = glideSeconds (activePatch.glide);
        float ampGain = 1.0f;

        // Advance modulation in short sub-blocks so LFOs/envelopes do not step
        // once per host buffer.
        for (int offset = 0; offset < numSamples; offset += kModFrames)
        {
            const int frames = std::min (kModFrames, numSamples - offset);
            const int overN = frames * kOversample;

            ModOutput mod;
            modEngine.processFrame (frames, mod);
            ampGain = mod.ampGain;
            const float tune = pitchBendNormalized * bendRange + mod.masterTune;

            const float glideCoef = activePatch.glide > 0
                                        ? static_cast<float> (std::exp (-static_cast<double> (frames) / (glideTau * sampleRate)))
                                        : 0.0f;

            std::fill (mixL.begin(), mixL.begin() + overN, 0.0f);
            std::fill (mixR.begin(), mixR.begin() + overN, 0.0f);

            for (auto& v : voices)
            {
                if (! v.live)
                    continue;

                float* over = oversample.data();
                const float voiceTune = tune + v.detuneSemis + v.glideSemis;

                if (v.engine == FMPatch::kEngineAnalog)
                    v.analog.render (over, overN, voiceTune, mod.cutoff, mod.resonance, mod.pwm);
                else
                    v.chip.render (over, overN, &mod.ops, voiceTune);

                const float base = kVoiceHeadroom * v.gain * patchGain;
                const float gl = base * v.panL;
                const float gr = base * v.panR;

                if (v.ramp >= kDeclick && v.fadeOut == 0)
                {
                    for (int j = 0; j < overN; ++j)
                    {
                        mixL[(size_t) j] += over[j] * gl;
                        mixR[(size_t) j] += over[j] * gr;
                    }
                }
                else
                {
                    // Declick fade-in for new notes; a ghost left behind by a
                    // retrigger or steal fades out over the same span (a
                    // crossfade instead of a hard restart). Counters run in
                    // output samples.
                    for (int j = 0; j < overN; ++j)
                    {
                        const int i = j / kOversample;
                        float g = 1.0f;

                        if (v.ramp + i < kDeclick)
                            g *= static_cast<float> (v.ramp + i) / kDeclick;

                        if (v.fadeOut > 0)
                            g *= static_cast<float> (std::max (0, v.fadeOut - i)) / kDeclick;

                        mixL[(size_t) j] += over[j] * gl * g;
                        mixR[(size_t) j] += over[j] * gr * g;
                    }

                    if (v.ramp < kDeclick)
                        v.ramp = std::min (kDeclick, v.ramp + frames);

                    if (v.fadeOut > 0)
                    {
                        v.fadeOut -= frames;

                        if (v.fadeOut <= 0)
                        {
                            v.fadeOut = 0;
                            v.live = false;
                            v.keydown = false;
                            v.sustained = false;
                            continue;
                        }
                    }
                }

                v.glideSemis *= glideCoef;

                if (std::abs (v.glideSemis) < 1.0e-4f)
                    v.glideSemis = 0.0f;

                const bool stillPlaying = v.engine == FMPatch::kEngineAnalog
                                              ? v.analog.isPlaying()
                                              : v.chip.isPlaying();

                if (! stillPlaying)
                {
                    v.live = false;
                    v.keydown = false;
                    v.sustained = false;
                }
            }

            if (ch1 != nullptr)
            {
                for (int i = 0; i < frames; ++i)
                {
                    ch0[offset + i] = decimL.process (mixL.data() + kOversample * i);
                    ch1[offset + i] = decimR.process (mixR.data() + kOversample * i);
                }
            }
            else
            {
                // Mono output: fold the field back to the centre.
                for (int j = 0; j < overN; ++j)
                    mixL[(size_t) j] = 0.5f * (mixL[(size_t) j] + mixR[(size_t) j]);

                for (int i = 0; i < frames; ++i)
                    ch0[offset + i] = decimL.process (mixL.data() + kOversample * i);
            }
        }

        // Analog chorus: fed the mid signal, its two taps widen each side.
        if (activePatch.engine == FMPatch::kEngineAnalog)
        {
            const float depth = activePatch.analog.chorus / 99.0f;
            const float mix = depth * 0.8f;
            const float dry = 1.0f - 0.5f * mix;

            for (int i = 0; i < numSamples; ++i)
            {
                const float l = ch0[i];
                const float r = ch1 != nullptr ? ch1[i] : l;
                float wetL = 0.0f, wetR = 0.0f;
                chorus.process (0.5f * (l + r), 0.6, depth, wetL, wetR);
                ch0[i] = l * dry + wetL * mix;
                if (ch1 != nullptr) ch1[i] = r * dry + wetR * mix;
            }
        }

        const float gain = ampGain;
        float peak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            ch0[i] = softClip (ch0[i] * gain);
            peak = std::max (peak, std::abs (ch0[i]));

            if (ch1 != nullptr)
            {
                ch1[i] = softClip (ch1[i] * gain);
                peak = std::max (peak, std::abs (ch1[i]));
            }
        }

        outputPeak.store (peak, std::memory_order_relaxed);

        for (int ch = 2; ch < numChannels; ++ch)
            if (output[ch] != nullptr)
                std::memcpy (output[ch], ch0, sizeof (float) * static_cast<size_t> (numSamples));
    }

    bool FMSynth::isActive() const
    {
        for (const auto& v : voices)
        {
            if (! v.live)
                continue;

            const bool playing = v.engine == FMPatch::kEngineAnalog
                                     ? v.analog.isPlaying()
                                     : v.chip.isPlaying();

            if (playing)
                return true;
        }

        return false;
    }
}
