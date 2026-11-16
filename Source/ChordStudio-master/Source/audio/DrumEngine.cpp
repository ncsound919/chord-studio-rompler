#include "DrumEngine.h"
#include "BandLimited.h"

#include <cmath>

namespace cs
{
    DrumEngine::DrumEngine()
    {
        program = makeDefaultDrumProgram();
        snapshot.attach (renderClock);
        publish();
    }

    DrumEngine::~DrumEngine() = default;

    void DrumEngine::prepare (double sampleRate, int maxBlockSize)
    {
        renderClock.setRendering (true);
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        maxBlock = juce::jmax (32, maxBlockSize);

        sampler.prepare (sr);
        allocator.releaseAll();

        seqPlaying = false;
        seqRecording = false;
        patternTick = 0.0;
        freeTick = 0.0;
        seqStepAtomic = 0;
        seqStartPending = false;
        locatePending = false;
        locateTick = 0.0;
        activePatternIndex = currentPattern;
        chainPosition = 0;

        for (auto& buffer : channelBuffers)
        {
            buffer.setSize (2, maxBlock, false, true, true);
            buffer.clear();
        }

        for (auto& buffer : sendScratch)
        {
            buffer.setSize (2, maxBlock, false, true, true);
            buffer.clear();
        }
    }

    void DrumEngine::release()
    {
        renderClock.setRendering (false);
        sampler.reset();
        allocator.releaseAll();

        // Nothing renders from here any more, so parked snapshots (and the
        // sample buffers voices handed back) can go now rather than at the next
        // collect.
        snapshot.collect();
        sampler.collectFinishedSamples();
    }

    void DrumEngine::publish()
    {
        auto next = std::make_shared<Snapshot>();
        next->program = program;
        next->samples = samples;
        next->patterns = patterns;
        next->chain = chainIndices;
        next->chainRepeats = chainRepeats;
        next->chainMode = chainEnabled.load();

        next->anyPadSolo = false;

        for (const auto& pad : next->program.pads)
        {
            if (pad.solo)
            {
                next->anyPadSolo = true;
                break;
            }
        }

        // Pad note -> pad, first pad wins (a duplicate note cannot play two).
        std::array<std::int8_t, 128> map;
        map.fill (-1);

        for (int pad = kDrumPadCount - 1; pad >= 0; --pad)
        {
            const int note = program.pads[pad].padNote;

            if (note >= 0 && note < 128)
                map[(size_t) note] = (std::int8_t) pad;
        }

        for (int note = 0; note < 128; ++note)
            noteToPad[(size_t) note].store (map[(size_t) note], std::memory_order_relaxed);

        snapshot.publish (std::move (next));
    }

    void DrumEngine::setProgram (const DrumProgramSettings& newProgram)
    {
        pushUndo();
        program = newProgram;
        publish();
    }

    DrumProgramSettings DrumEngine::programCopy() const
    {
        return program;
    }

    void DrumEngine::pushUndo()
    {
        if (undoGroupDepth > 0)
            return;

        // Built in place: an UndoState is ~1.2 MB and must not live on the stack.
        undoStack.emplace_back();
        auto& state = undoStack.back();
        state.program = program;
        state.samples = samples;
        state.patterns = patterns;
        state.chain = chainIndices;
        state.chainRepeats = chainRepeats;
        state.chainMode = chainEnabled.load();
        state.patternIndex = currentPattern;

        if (undoStack.size() > 16)
            undoStack.pop_front();
    }

    bool DrumEngine::undo()
    {        if (undoStack.empty())
            return false;

        // Move out of the vector (no 1.2 MB stack copy).
        auto state = std::make_unique<UndoState> (std::move (undoStack.back()));
        undoStack.pop_back();

        program = state->program;
        samples = state->samples;
        patterns = state->patterns;
        chainIndices = state->chain;
        chainRepeats = state->chainRepeats;
        chainEnabled = state->chainMode;
        currentPattern = state->patternIndex;
        activePatternIndex = currentPattern;
        publish();
        return true;
    }

    void DrumEngine::beginUndoGroup()
    {
        if (undoGroupDepth == 0)
            pushUndo();

        ++undoGroupDepth;
    }

    void DrumEngine::endUndoGroup()
    {
        if (undoGroupDepth > 0)
            --undoGroupDepth;
    }

    void DrumEngine::setSample (int pad, int layer, SamplePtr sample)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount)
            return;

        pushUndo();
        samples[(size_t) pad][(size_t) layer] = std::move (sample);
        publish();
    }

    SamplePtr DrumEngine::sampleFor (int pad, int layer) const
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount)
            return nullptr;

        return samples[(size_t) pad][(size_t) layer];
    }

    bool DrumEngine::loadSample (int pad, int layer, const juce::File& file, juce::String& error,
                                 const juce::String& displayName)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount)
        {
            error = "Pad or layer out of range";
            return false;
        }

        auto loaded = pool.load (file, error);

        if (loaded == nullptr)
            return false;

        setLoadedSample (pad, layer, std::move (loaded), file, displayName);
        return true;
    }

    void DrumEngine::setLoadedSample (int pad, int layer, SamplePtr sample, const juce::File& file,
                                      const juce::String& displayName)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount || sample == nullptr)
            return;

        setSample (pad, layer, std::move (sample));

        auto& padSettings = program.pads[pad];
        auto& l = layer == 0 ? padSettings.layer : padSettings.altLayers[(size_t) (layer - 1)];

        // Always the file just loaded: keeping an older path made an .xpm export
        // point a reloaded pad at the sample it had before.
        l.samplePath = file.getFullPathName().toStdString();

        l.sampleName = (displayName.isNotEmpty() ? displayName : file.getFileNameWithoutExtension()).toStdString();
        l.active = true;

        publish();
    }

    bool DrumEngine::loadSampleFromMemory (int pad, int layer, const void* data, size_t size,
                                           const juce::String& name, juce::String& error)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount)
        {
            error = "Pad or layer out of range";
            return false;
        }

        auto loaded = pool.loadFromMemory (data, size, name, error);

        if (loaded == nullptr)
            return false;

        setSample (pad, layer, loaded);
        auto& padSettings = program.pads[pad];
        auto& l = layer == 0 ? padSettings.layer : padSettings.altLayers[(size_t) (layer - 1)];
        l.sampleName = name.toStdString();
        l.samplePath.clear();   // decoded from memory: there is no file to point at
        l.active = true;
        publish();
        return true;
    }

    namespace
    {
        void clearRegion (DrumLayer& l)
        {
            l.sampleStart = 0;
            l.sampleEnd = -1;
            l.sliceStart = 0;
            l.sliceEnd = -1;
            l.sliceIndex = 129;
            l.loopStart = 0;
            l.loopEnd = -1;
            l.offset = 0;
        }
    }

    void DrumEngine::resetLayerRegion (int pad, int layer)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount)
            return;

        pushUndo();
        auto& p = program.pads[pad];
        clearRegion (layer == 0 ? p.layer : p.altLayers[(size_t) (layer - 1)]);
        publish();
    }

    void DrumEngine::remapLayerRegion (int pad, int layer, int trimStart, int trimEnd,
                                       double stretch, bool reversed, int newLength)
    {
        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount || newLength <= 0)
            return;

        pushUndo();
        auto& p = program.pads[pad];
        auto& l = layer == 0 ? p.layer : p.altLayers[(size_t) (layer - 1)];

        const int trimmedLength = juce::jmax (1, trimEnd - trimStart);
        const double r = stretch > 0.0 ? stretch : 1.0;

        // Maps a position in the old audio to the new one (trim, stretch).
        auto map = [&] (int pos)
        {
            const int inTrim = juce::jlimit (0, trimmedLength, pos - trimStart);
            return juce::jlimit (0, newLength, (int) std::lround ((double) inTrim * r));
        };

        // Maps a [start, end) pair (end < 0 = to the end) and reverses it.
        auto mapRange = [&] (int start, int end, int& outStart, int& outEnd)
        {
            int a = map (start);
            int b = end < 0 ? newLength : map (end);

            if (reversed)
            {
                const int ra = newLength - b;
                b = newLength - a;
                a = ra;
            }

            outStart = a;
            outEnd = b >= newLength ? -1 : b;
            return b > a;
        };

        int s = 0, e = -1;

        if (! mapRange (l.sampleStart, l.sampleEnd, s, e))
        {
            clearRegion (l);
            publish();
            return;
        }

        l.sampleStart = s;
        l.sampleEnd = e;

        if (l.sliceIndex != 129)
        {
            l.sliceStart = s;
            l.sliceEnd = e;
        }

        int ls = 0, le = -1;

        if (mapRange (l.loopStart, l.loopEnd, ls, le))
        {
            l.loopStart = ls;
            l.loopEnd = le;
        }
        else
        {
            l.loopStart = 0;
            l.loopEnd = -1;
        }

        l.offset = juce::jmax (0, (int) std::lround ((double) l.offset * r));
        publish();
    }

    std::vector<float> DrumEngine::samplePeaks (int pad, int layer, int buckets) const
    {
        std::vector<float> peaks;

        if (pad < 0 || pad >= kDrumPadCount || layer < 0 || layer >= kDrumLayerCount || buckets <= 0)
            return peaks;

        auto sample = samples[(size_t) pad][(size_t) layer];

        if (sample == nullptr || sample->numSamples() <= 0)
            return peaks;

        const int total = sample->numSamples();
        const int channels = sample->numChannels();
        const int per = juce::jmax (1, total / buckets);

        peaks.resize ((size_t) buckets, 0.0f);

        for (int b = 0; b < buckets; ++b)
        {
            const int start = b * per;
            const int end = juce::jmin (total, start + per);
            float peak = 0.0f;

            for (int i = start; i < end; ++i)
                for (int c = 0; c < channels; ++c)
                    peak = juce::jmax (peak, std::abs (sample->buffer.getSample (c, i)));

            peaks[(size_t) b] = juce::jlimit (0.0f, 1.0f, peak);
        }

        return peaks;
    }

    void DrumEngine::drainTriggers (const Snapshot& snap, int numSamples, double renderMs)
    {
        // Each queue has one producer and is ordered by `sequence`; merge all
        // three so hits are handled in arrival order regardless of who queued
        // them (choking, mono and voice stealing depend on order).
        int a = messageTriggers.readInto (triggerScratchA.data(), 0, kTriggerCapacity);
        int b = midiTriggers.readInto (triggerScratchA.data(), a, kTriggerCapacity);

        // During an offline export only the song renders: pads hit live (UI,
        // hardware fast path, MIDI) are drained and discarded instead of being
        // printed into the file.
        if (bounceEndSample >= 0)
            a = b = 0;

        const int c = renderTriggers.readInto (triggerScratchA.data(), a + b, kTriggerCapacity);
        const int n = a + b + c;

        // Message- and MIDI-thread hits carry their arrival time. Placing each
        // at the same distance into this block as it arrived after the previous
        // render trades a constant one-buffer delay for zero jitter (they all
        // used to land on sample 0, up to a buffer early or late relative to
        // each other). `triggerPadAt` sets an explicit offset and no time, so
        // it is left alone. Skipped after a gap (first block, device restart,
        // bounce).
        const double sinceLast = renderMs - lastRenderMs;
        const bool placeByTime = midiTimestamping.load() && lastRenderMs > 0.0
                                 && sinceLast > 0.0 && sinceLast < 250.0;

        for (int t = 0; t < a + b; ++t)
        {
            auto& trig = triggerScratchA[(size_t) t];

            if (placeByTime && trig.timeMs >= 0.0)
                trig.sampleOffset = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                                  (int) std::lround ((trig.timeMs - lastRenderMs) * 0.001 * sr));
        }

        lastRenderMs = renderMs;

        // Three-way merge of the sorted runs [0,a) [a,a+b) [a+b,n).
        int i = 0, j = a, k = a + b, out = 0;

        while (out < n)
        {
            const Trigger* best = nullptr;
            int* from = nullptr;

            if (i < a) { best = &triggerScratchA[(size_t) i]; from = &i; }
            if (j < a + b && (best == nullptr || triggerScratchA[(size_t) j].sequence < best->sequence))
                { best = &triggerScratchA[(size_t) j]; from = &j; }
            if (k < n && (best == nullptr || triggerScratchA[(size_t) k].sequence < best->sequence))
                { best = &triggerScratchA[(size_t) k]; from = &k; }

            triggerScratchB[(size_t) out++] = *best;
            ++*from;
        }

        // Then into time order. Producers stamp `sequence` when they queue, but
        // the sequencer queues a whole block of steps before note repeat
        // queues its hits, so arrival order is not time order: a choke or
        // mono steal processed "first" could kill a voice due earlier in the
        // block. Insertion sort: stable (same-sample hits keep arrival order),
        // in place, no allocation, and the runs are already nearly sorted.
        for (int t = 1; t < n; ++t)
        {
            const Trigger moving = triggerScratchB[(size_t) t];
            int u = t - 1;

            while (u >= 0 && triggerScratchB[(size_t) u].sampleOffset > moving.sampleOffset)
            {
                triggerScratchB[(size_t) (u + 1)] = triggerScratchB[(size_t) u];
                --u;
            }

            triggerScratchB[(size_t) (u + 1)] = moving;
        }

        for (int t = 0; t < n; ++t)
            handleTrigger (triggerScratchB[(size_t) t], snap);
    }

    double DrumEngine::ticksPerSample() const noexcept
    {
        return juce::jlimit (30.0, 300.0, seqTempo.load()) * (double) kDrumPpq / (60.0 * sr);
    }

    void DrumEngine::recordPad (int pad, float velocity, double hitTimeMs, const HitMods* mods)
    {
        // Record into the pattern that is PLAYING (in chain mode that is not
        // necessarily the one on screen); its clock is the one the hit was
        // played against.
        const int target = juce::jlimit (0, kDrumPatternCount - 1, blockStartPattern.load());
        const double tps = ticksPerSample();

        // Where the listener was when the hit happened: the tick at the start
        // of the last rendered block, advanced by the time since that render,
        // minus the output latency (that block is still in the device buffer).
        // The old code used the end of the last rendered block, which is
        // already ahead of the speaker, so on-time hits recorded late.
        const double now = hitTimeMs >= 0.0 ? hitTimeMs : juce::Time::getMillisecondCounterHiRes();
        const double elapsed = juce::jlimit (-sr, sr, (now - blockStartMs.load()) * 0.001 * sr);
        recordAt (target, pad, velocity,
                  blockStartTick.load() + (elapsed - (double) outputLatencySamples.load()) * tps, mods);
    }

    void DrumEngine::recordAt (int target, int pad, float velocity, double heardTick, const HitMods* mods)
    {
        auto& pattern = patterns[(size_t) juce::jlimit (0, kDrumPatternCount - 1, target)];
        const int length = juce::jmax (1, pattern.length());
        const double len = (double) juce::jmax (1, pattern.lengthTicks());

        auto wrap = [len] (double t)
        {
            t = std::fmod (t, len);
            return t < 0.0 ? t + len : t;
        };

        const double heard = wrap (heardTick);

        int step = pattern.stepNearestTick (heard);
        const int quantize = juce::jlimit (0, 4, recordQuantizeSteps.load());
        int nudge = 0;

        if (quantize == 0)
        {
            // Time Correct off: keep the exact timing as the step's nudge.
            const double base = pattern.swingWarp ((double) step * (double) pattern.stepTicks());
            double d = heard - base;

            if (d > len * 0.5) d -= len;
            if (d < -len * 0.5) d += len;

            nudge = (int) std::lround (d);
        }
        else
        {
            step = ((step + quantize / 2) / quantize) * quantize;
        }

        step %= length;

        // One undo step per take: undo used to skip the take and roll back to
        // before the last explicit edit as well.
        if (! recordUndoPushed)
        {
            pushUndo();
            recordUndoPushed = true;
        }

        pattern.setStep (pad, step, true, velocity);
        pattern.setStepNudge (pad, step, nudge);
        // A played hit is a plain hit: it replaces any probability/ratchet the
        // step had, so the take sounds exactly as played on every pass.
        pattern.setStepProbability (pad, step, 100);
        pattern.setStepRatchet (pad, step, 1);

        // 16 Levels: the step replays the tune/filter/layer/envelope it was
        // played with (neutral mods clear old locks).
        StepMods locks;

        if (mods != nullptr)
        {
            locks.tuneSemis = mods->tuneSemis;
            locks.cutoffOffset = mods->cutoffOffset;
            locks.forcedLayer = mods->forcedLayer;
            locks.attackScale = mods->attackScale;
            locks.decayScale = mods->decayScale;
        }

        pattern.setStepMods (pad, step, locks);

        // The hit already sounded. If the step it landed on is still ahead of
        // the render position (quantized forward), the sequencer would play it
        // again a few ms later on this pass: suppress that one firing.
        double ahead = pattern.eventTick (pad, step) - heard;

        if (ahead > len * 0.5) ahead -= len;
        if (ahead < -len * 0.5) ahead += len;

        const double rendered = wrap (patternTick.load() - heard);

        if (ahead > 0.0 && ahead > rendered)
            suppressStep[(size_t) pad] = juce::jlimit (0, kDrumPatternCount - 1, target) * 256 + step + 1;

        recordedChange = true;
        publish();
    }

    void DrumEngine::triggerPad (int pad, float velocity)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        if (seqRecording.load() && seqPlaying.load())
            recordPad (pad, velocity, -1.0);

        messageTriggers.push (makeTrigger (pad, velocity, true, 0, ++triggerSequence));
    }

    void DrumEngine::triggerPadLive (int pad, float velocity)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        const double now = juce::Time::getMillisecondCounterHiRes();

        if (seqRecording.load() && seqPlaying.load())
            recordPad (pad, velocity, now);

        auto t = makeTrigger (pad, velocity, true, 0, ++triggerSequence);
        t.timeMs = now;   // placed by arrival time
        messageTriggers.push (t);
    }

    void DrumEngine::triggerPadAt (int pad, float velocity, int sampleOffset)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        messageTriggers.push (makeTrigger (pad, velocity, true, juce::jmax (0, sampleOffset), ++triggerSequence));
    }

    void DrumEngine::triggerPadWith (int pad, float velocity, const HitMods& mods, int sampleOffset)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        if (seqRecording.load() && seqPlaying.load())
            recordPad (pad, velocity, -1.0, &mods);

        auto t = makeTrigger (pad, velocity, true, juce::jmax (0, sampleOffset), ++triggerSequence);
        t.mods = mods;
        messageTriggers.push (t);
    }

    void DrumEngine::triggerPadWithLive (int pad, float velocity, const HitMods& mods, int sampleOffset)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        const double now = juce::Time::getMillisecondCounterHiRes();

        if (seqRecording.load() && seqPlaying.load())
            recordPad (pad, velocity, now, &mods);

        auto t = makeTrigger (pad, velocity, true, juce::jmax (0, sampleOffset), ++triggerSequence);
        t.mods = mods;
        t.timeMs = now;   // placed by arrival time
        messageTriggers.push (t);
    }

    void DrumEngine::triggerPadFromMidi (int pad, float velocity)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        auto t = makeTrigger (pad, velocity, true, 0, ++triggerSequence);
        t.timeMs = juce::Time::getMillisecondCounterHiRes();
        midiTriggers.push (t);
    }

    void DrumEngine::releasePadFromMidi (int pad)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        auto t = makeTrigger (pad, 0.0f, false, 0, ++triggerSequence);
        t.timeMs = juce::Time::getMillisecondCounterHiRes();
        midiTriggers.push (t);
    }

    void DrumEngine::commitRecordedRepeats()
    {
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        repeatRecordFifo.prepareToRead (repeatRecordFifo.getNumReady(), start1, size1, start2, size2);

        auto commit = [this] (const RecordedRepeat& r)
        {
            // Recording may have stopped since the audio thread queued it;
            // the hit was still played while armed, so keep it.
            recordAt (r.pattern, r.pad, r.velocity, r.tick, nullptr);
        };

        for (int i = 0; i < size1; ++i) commit (repeatRecordData[(size_t) (start1 + i)]);
        for (int i = 0; i < size2; ++i) commit (repeatRecordData[(size_t) (start2 + i)]);

        repeatRecordFifo.finishedRead (size1 + size2);
    }

    void DrumEngine::eraseStep (int pad, int step)
    {
        const int target = juce::jlimit (0, kDrumPatternCount - 1, activePatternIndex.load());
        auto& pattern = patterns[(size_t) target];

        if (! pattern.stepOn (pad, step))
            return;

        pattern.setStep (pad, step, false, pattern.stepVelocity (pad, step));
        pattern.setStepMods (pad, step, {});
        pattern.setStepLength (pad, step, 0);
        recordedChange = true;
        publish();
    }

    void DrumEngine::setStepProbability (int pad, int step, int percent)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setStepProbability (pad, step, percent);
        publish();
    }

    void DrumEngine::setStepRatchet (int pad, int step, int count)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setStepRatchet (pad, step, count);
        publish();
    }

    void DrumEngine::setStepLength (int pad, int step, int ticks)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setStepLength (pad, step, ticks);
        publish();
    }

    void DrumEngine::recordHit (int pad, float velocity, double hitTimeMs)
    {
        if (pad >= 0 && pad < kDrumPadCount && seqRecording.load() && seqPlaying.load())
            recordPad (pad, velocity, hitTimeMs);
    }

    void DrumEngine::releasePad (int pad)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        messageTriggers.push (makeTrigger (pad, 0.0f, false, 0, ++triggerSequence));
    }

    void DrumEngine::releasePadLive (int pad)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        auto t = makeTrigger (pad, 0.0f, false, 0, ++triggerSequence);
        t.timeMs = juce::Time::getMillisecondCounterHiRes();
        messageTriggers.push (t);
    }

    void DrumEngine::setSequencerTempo (double bpm)
    {
        seqTempo = juce::jlimit (30.0, 300.0, bpm);
    }

    void DrumEngine::setSequencerPlaying (bool playing)
    {
        if (playing == seqPlaying.load())
            return;

        // The audio thread resets its position when it sees the start flag,
        // so the first step always lands on sample 0 of the next block.
        if (playing)
        {
            seqStartPending = true;
            recordUndoPushed = false;   // each record pass is its own undo step
        }

        seqStepAtomic = 0;
        seqPlaying = playing;
    }

    void DrumEngine::setSequencerPosition (double ticks)
    {
        locateTick = ticks;
        locatePending = true;
    }

    void DrumEngine::setSequencerRecording (bool recording)
    {
        if (recording && ! seqRecording.load())
            recordUndoPushed = false;

        seqRecording = recording;
    }

    void DrumEngine::setPatternLength (int steps)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setLength (steps);
        publish();
    }

    void DrumEngine::setPatternSwing (double amount)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setSwing (amount);
        publish();
    }

    void DrumEngine::setPatternStepsPerBeat (int stepsPerBeat)
    {
        if (! StepSequencer::isValidStepsPerBeat (stepsPerBeat))
            return;

        pushUndo();
        patterns[(size_t) currentPattern].setStepsPerBeat (stepsPerBeat);
        publish();
    }

    void DrumEngine::setPatternSwingDivision (int division)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setSwingDivision (division);
        publish();
    }

    void DrumEngine::setPatternBeatsPerBar (int beats)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setBeatsPerBar (beats);
        publish();
    }

    void DrumEngine::setRowMute (int pad, bool muted)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        pushUndo();
        patterns[(size_t) currentPattern].setRowMute (pad, muted);
        publish();
    }

    void DrumEngine::setRowLength (int pad, int steps)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        pushUndo();
        patterns[(size_t) currentPattern].setRowLength (pad, steps);
        publish();
    }

    void DrumEngine::setStepNudge (int pad, int step, int ticks)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setStepNudge (pad, step, ticks);
        publish();
    }

    void DrumEngine::setNoteRepeatRate (int stepsPerBeat)
    {
        if (StepSequencer::isValidStepsPerBeat (stepsPerBeat) || stepsPerBeat == 1 || stepsPerBeat == 16)
            repeatPerBeat = stepsPerBeat;
    }

    void DrumEngine::setRepeatPressure (int pad, float pressure)
    {
        const float v = juce::jlimit (0.02f, 1.0f, pressure);

        auto apply = [this, v] (int p)
        {
            auto& held = repeatHeld[(size_t) p];

            if (held.load (std::memory_order_acquire) > 0.0f)
                held.store (v, std::memory_order_release);
        };

        if (pad >= 0 && pad < kDrumPadCount)
            apply (pad);
        else if (pad < 0)
            for (int p = 0; p < kDrumPadCount; ++p)
                apply (p);
    }

    void DrumEngine::holdRepeatPad (int pad, float velocity)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        repeatArmed[(size_t) pad].store (false, std::memory_order_relaxed);
        repeatHeld[(size_t) pad].store (juce::jlimit (0.001f, 1.0f, velocity), std::memory_order_release);
    }

    void DrumEngine::releaseRepeatPad (int pad)
    {
        if (pad < 0 || pad >= kDrumPadCount)
            return;

        repeatHeld[(size_t) pad].store (0.0f, std::memory_order_release);
    }

    void DrumEngine::releaseAllRepeatPads()
    {
        for (auto& held : repeatHeld)
            held.store (0.0f, std::memory_order_release);
    }

    DrumEngine::HitMods DrumEngine::sixteenLevelsMods (SixteenLevels mode, int level, float& velocity) noexcept
    {
        HitMods mods;
        const int l = juce::jlimit (0, 15, level);
        const float t = (float) l / 15.0f;

        switch (mode)
        {
            case SixteenLevels::Velocity: velocity = (float) (8 + (l * 119) / 15) / 127.0f; break;
            case SixteenLevels::Tune:     mods.tuneSemis = (float) (l - 8); break;
            case SixteenLevels::Filter:   mods.cutoffOffset = -0.5f + 0.75f * t; break;
            case SixteenLevels::Layer:    mods.forcedLayer = juce::jlimit (0, kDrumLayerCount - 1, l / 4); break;
            case SixteenLevels::Attack:   mods.attackScale = std::pow (2.0f, -2.0f + 3.0f * t); break;
            case SixteenLevels::Decay:    mods.decayScale = std::pow (2.0f, -2.0f + 3.0f * t); break;
            case SixteenLevels::Off:      break;
        }

        return mods;
    }

    DrumEngine::TransportState DrumEngine::beginBounce (double bpm, bool playPattern, int64_t endSample)
    {
        bounceSample = 0;
        bounceEndSample = endSample;
        TransportState previous { seqPlaying.load(), seqTempo.load() };

        releaseAllRepeatPads();
        seqTempo = juce::jlimit (30.0, 300.0, bpm);
        seqPlaying = playPattern;
        seqRecording = false;
        seqStartPending = playPattern;
        return previous;
    }

    void DrumEngine::endBounce (const TransportState& previous)
    {
        seqTempo = previous.tempo;
        seqPlaying = previous.playing;
        seqStartPending = previous.playing;
        bounceEndSample = -1;
        panicRequested = true;
    }

    bool DrumEngine::hasPatternContent() const
    {
        std::vector<int> indices;

        if (chainEnabled.load() && ! chainIndices.empty())
            indices = chainIndices;
        else
            indices.push_back (currentPattern);

        for (int index : indices)
        {
            const auto& pattern = patterns[(size_t) juce::jlimit (0, kDrumPatternCount - 1, index)];

            for (int pad = 0; pad < kDrumPadCount; ++pad)
                for (int step = 0; step < pattern.length(); ++step)
                    if (! pattern.rowMute (pad) && pattern.stepOn (pad, step))
                        return true;
        }

        return false;
    }

    void DrumEngine::toggleStep (int pad, int step)
    {
        pushUndo();
        patterns[(size_t) currentPattern].toggleStep (pad, step);
        publish();
    }

    void DrumEngine::setStep (int pad, int step, bool on, float velocity)
    {
        pushUndo();
        patterns[(size_t) currentPattern].setStep (pad, step, on, velocity);
        publish();
    }

    void DrumEngine::clearPadSteps (int pad)
    {
        pushUndo();
        patterns[(size_t) currentPattern].clearPad (pad);
        publish();
    }

    void DrumEngine::clearPattern()
    {
        pushUndo();
        patterns[(size_t) currentPattern].clearAll();
        publish();
    }

    void DrumEngine::selectPattern (int index)
    {
        currentPattern = juce::jlimit (0, kDrumPatternCount - 1, index);

        if (seqPlaying.load())
        {
            // While playing, a new pattern takes over at the end of the one
            // playing (MPC "next sequence") instead of restarting mid-bar. In
            // chain mode the chain keeps playing; this only picks what to edit.
            if (! chainEnabled.load())
                queuedPattern = currentPattern;

            return;
        }

        queuedPattern = -1;
        activePatternIndex = currentPattern;
        chainPosition = 0;
        seqStepAtomic = 0;
    }

    void DrumEngine::setChain (const std::vector<int>& patternIndices)
    {
        pushUndo();
        chainIndices.clear();

        for (int index : patternIndices)
            chainIndices.push_back (juce::jlimit (0, kDrumPatternCount - 1, index));

        chainRepeats.assign (chainIndices.size(), 1);   // new chain: each entry once
        chainPosition = 0;
        chainRepeatLeft = chainRepeats.empty() ? 0 : chainRepeats.front() - 1;
        publish();
    }

    void DrumEngine::setChainRepeats (const std::vector<int>& repeats)
    {
        pushUndo();
        chainRepeats.assign (chainIndices.size(), 1);

        for (size_t i = 0; i < repeats.size() && i < chainRepeats.size(); ++i)
            chainRepeats[i] = juce::jlimit (1, 64, repeats[i]);

        if (! chainIndices.empty())
            chainRepeatLeft = chainRepeats[(size_t) juce::jlimit (0, (int) chainRepeats.size() - 1,
                                                                  chainPosition.load())] - 1;
        publish();
    }

    void DrumEngine::setChainMode (bool enabled)
    {
        pushUndo();
        chainEnabled = enabled;

        // Leaving chain mode hands playback back to the selected pattern; it
        // used to stay on whichever chain pattern played last, even after
        // stop/play.
        if (! enabled)
        {
            if (seqPlaying.load())
                queuedPattern = currentPattern;
            else
                activePatternIndex = currentPattern;
        }
        else
        {
            // Entering chain mode starts from the top of the chain (song mode).
            chainPosition = 0;

            if (! chainRepeats.empty())
                chainRepeatLeft = chainRepeats.front() - 1;
        }

        publish();
    }

    void DrumEngine::setPatternSet (const std::array<StepSequencer, kDrumPatternCount>& set)
    {
        pushUndo();
        patterns = set;
        publish();
    }

    void DrumEngine::setPattern (int index, const StepSequencer& pattern)
    {
        if (index < 0 || index >= kDrumPatternCount)
            return;

        pushUndo();
        patterns[(size_t) index] = pattern;
        publish();
    }

    void DrumEngine::allNotesOff()
    {
        panicRequested = true;
    }

    int DrumEngine::activeVoices() const
    {
        int count = 0;

        for (int v = 0; v < Sampler::kMaxVoices; ++v)
            if (sampler.isActive (v))
                ++count;

        return count;
    }

    void DrumEngine::handleTrigger (const Trigger& trigger, const Snapshot& snap)
    {
        handledTriggerCount.fetch_add (1, std::memory_order_relaxed);

        if (trigger.pad < 0 || trigger.pad >= kDrumPadCount)
            return;

        const auto& padSettings = snap.program.pads[trigger.pad];
        const int offset = juce::jmax (0, trigger.sampleOffset);

        if (! trigger.noteOn)
        {
            // A Gate pad always follows its note length; a one-shot only when
            // the step carried an explicit length (forceRelease), which
            // truncates the sample (MPC note length).
            if (padSettings.triggerMode != DrumTriggerMode::Gate && ! trigger.forceRelease)
                return;

            for (int v = 0; v < Sampler::kMaxVoices; ++v)
                if (sampler.isActive (v) && sampler.padOf (v) == trigger.pad)
                    sampler.releaseVoiceAt (v, offset, false);

            return;
        }

        // Pad mute and pad solo are both enforced here, where an MPC enforces
        // them: a hit that is muted or un-soloed never starts a voice.
        if (padSettings.mute || (snap.anyPadSolo && ! padSettings.solo))
            return;

        const int velocity = drumVelocityFromFloat (trigger.velocity);
        const int layerIndex = trigger.mods.forcedLayer >= 0
                                   ? juce::jlimit (0, kDrumLayerCount - 1, trigger.mods.forcedLayer)
                                   : drumLayerIndexForVelocity (padSettings, velocity);
        const auto& layer = drumLayerAt (padSettings, layerIndex);
        auto layerSample = snap.samples[(size_t) trigger.pad][(size_t) layerIndex];

        // An alt layer that only carries settings (its .xpm SampleFile did not
        // resolve) plays the primary sample rather than silence.
        if (layerSample == nullptr && layerIndex != 0)
            layerSample = snap.samples[(size_t) trigger.pad][0];

        VoiceMods voiceMods;
        voiceMods.note = trigger.mods.note;
        voiceMods.tuneSemis = trigger.mods.tuneSemis;
        voiceMods.cutoffOffset = trigger.mods.cutoffOffset;
        voiceMods.attackScale = trigger.mods.attackScale;
        voiceMods.decayScale = trigger.mods.decayScale;
        voiceMods.tempoBpm = seqTempo.load();

        const auto isMuteTarget = [&padSettings] (int otherPad)
        {
            for (int target : padSettings.muteTargets)
                if (target > 0 && target - 1 == otherPad)
                    return true;

            return false;
        };

        bool glided = false;

        if (layerSample != nullptr)
        {
            // Chokes land where the new hit lands, not at the top of the block:
            // mute group (mutual) and this pad's mute targets (one-way).
            for (int v = 0; v < Sampler::kMaxVoices; ++v)
            {
                if (! sampler.isActive (v))
                    continue;

                const int other = sampler.padOf (v);

                if (other != trigger.pad
                    && (drumMuteGroupChokes (snap.program, trigger.pad, other) || isMuteTarget (other)))
                    sampler.releaseVoiceAt (v, offset, true);
            }

            // Mono legato: slide the sounding voice instead of retriggering.
            if (padSettings.mono && padSettings.glideMs > 0.0)
            {
                int newest = -1;

                for (int v = 0; v < Sampler::kMaxVoices; ++v)
                    if (sampler.isActive (v) && sampler.padOf (v) == trigger.pad && ! sampler.isReleasing (v))
                        if (newest < 0 || allocator.orderOf (v) > allocator.orderOf (newest))
                            newest = v;

                if (newest >= 0)
                {
                    sampler.glideTo (newest,
                                     Sampler::basePitchSemis (padSettings, layer, trigger.velocity, voiceMods),
                                     padSettings.glideMs, offset);
                    glided = true;
                }
            }

            if (! glided)
            {
                // Mono and per-pad polyphony: release oldest-first until this
                // hit fits, at the hit's sample.
                const int limit = padSettings.mono
                                      ? 1
                                      : (padSettings.polyphony > 0
                                             ? juce::jmin (padSettings.polyphony, (int) Sampler::kMaxVoices)
                                             : 0);

                if (limit > 0)
                {
                    for (int guard = 0; guard < Sampler::kMaxVoices; ++guard)
                    {
                        int sounding = 0;
                        int oldest = -1;

                        for (int v = 0; v < Sampler::kMaxVoices; ++v)
                            if (sampler.isActive (v) && sampler.padOf (v) == trigger.pad
                                && ! sampler.isReleasing (v))
                            {
                                ++sounding;

                                if (oldest < 0 || allocator.orderOf (v) < allocator.orderOf (oldest))
                                    oldest = v;
                            }

                        if (sounding < limit || oldest < 0)
                            break;

                        sampler.releaseVoiceAt (oldest, offset, true);
                    }
                }

                const int voice = allocator.allocate (trigger.pad);
                sampler.startVoice (voice, trigger.pad, padSettings, layer, std::move (layerSample),
                                    trigger.velocity, sr, offset, voiceMods);
            }
        }

        // Simult: the targets fire with this hit (one level deep, so two pads
        // that name each other cannot loop).
        if (! trigger.fromSimult)
        {
            for (int target : padSettings.simultTargets)
            {
                if (target <= 0 || target > kDrumPadCount || target - 1 == trigger.pad)
                    continue;

                Trigger copy = trigger;
                copy.pad = target - 1;
                copy.fromSimult = true;
                copy.mods.forcedLayer = -1;
                handleTrigger (copy, snap);
            }
        }
    }

    void DrumEngine::scheduleSteps (const Snapshot& snap, int numSamples)
    {
        // The song timeline owns the drums for this block when it has drum
        // clips: each segment plays one pattern from an exact position in it.
        if (tlCount >= 0)
        {
            seqStartPending.store (false);   // a free-running start/locate must not
            locatePending.store (false);     // fire later, after the timeline lets go

            for (int i = 0; i < tlCount; ++i)
            {
                const auto& seg = tlSegs[(size_t) i];
                const int pattern = juce::jlimit (0, kDrumPatternCount - 1, seg.pattern);
                const double len = (double) juce::jmax (1, snap.patterns[(size_t) pattern].lengthTicks());
                activePatternIndex = pattern;
                patternTick = std::fmod (juce::jmax (0.0, seg.startTick), len);
                scheduleStepsCore (snap, seg.startSample, juce::jmin (numSamples, seg.endSample), false);
            }

            bounceSample += numSamples;
            return;
        }


        if (seqStartPending.exchange (false))
        {
            patternTick = 0.0;
            freeTick = 0.0;   // note repeat locks to bar 1 of the sequence
            seqPass = 0;

            for (auto& s : suppressStep)
                s.store (0, std::memory_order_relaxed);

            if (snap.chainMode && ! snap.chain.empty())
            {
                chainPosition = 0;
                activePatternIndex = juce::jlimit (0, kDrumPatternCount - 1, snap.chain.front());
                queuedPattern = -1;
                chainRepeatLeft = (! snap.chainRepeats.empty()
                                       ? juce::jlimit (1, 64, snap.chainRepeats.front()) : 1) - 1;
            }
            else if (const int queued = queuedPattern.exchange (-1); queued >= 0)
            {
                activePatternIndex = queued;
            }
        }

        // Transport locate: re-phase the pattern clock (applied after a start,
        // so play-from-locate wins over play-from-bar-1).
        if (locatePending.exchange (false))
        {
            const auto& active = snap.patterns[(size_t) juce::jlimit (0, kDrumPatternCount - 1,
                                                                     activePatternIndex.load())];
            const double len = (double) juce::jmax (1, active.lengthTicks());
            double t = std::fmod (locateTick.load(), len);

            if (t < 0.0)
                t += len;

            patternTick = t;
            freeTick = t;   // note repeat shares the phase

            for (auto& s : suppressStep)
                s.store (0, std::memory_order_relaxed);
        }

        scheduleStepsCore (snap, 0, numSamples, true);
        bounceSample += numSamples;
    }

    void DrumEngine::scheduleStepsCore (const Snapshot& snap, int firstSample, int endSample, bool freeRunning)
    {
        const double tps = ticksPerSample();
        double tick = patternTick.load();

        // Live-record clock (see recordPad).
        blockStartTick = tick - (double) firstSample * tps;
        blockStartPattern = juce::jlimit (0, kDrumPatternCount - 1, activePatternIndex.load());
        blockStartMs = juce::Time::getMillisecondCounterHiRes();

        // Sample-exact and exactly-once. An event at tick t lies x = (t - tick)
        // / tps samples into this block and sounds on sample ceil(x - eps):
        // every event maps to one integer sample, so the block that owns that
        // sample fires it and no other does. The pattern wrap uses the same
        // rule (it happens on the sample ceil((len - tick) / tps - eps)), and
        // the next pattern's clock starts from the exact overshoot there. The
        // earlier fractional-cursor version fired a downbeat one sample early,
        // or twice, whenever a wrap met a block edge (90 BPM at 48 kHz / 512).
        constexpr double eps = 1.0e-6;
        // MSVC does not capture block-scope constexprs implicitly (C3493);
        // GCC/Clang accept the terse form, so name it.
        auto sampleOf = [tps, eps] (double ticksAhead) { return (int) std::ceil (ticksAhead / tps - eps); };

        // Fires every step of `seq` due on a sample in [lo, hi), with the
        // pattern's clock at `segTick` on sample `segStart`.
        auto fire = [&] (const StepSequencer& seq, int seqIndex, double segTick, int segStart, int lo, int hi)
        {
            const int st = juce::jmax (1, seq.stepTicks());
            const double hiTick = segTick + (double) (hi - segStart) * tps;
            // Swing moves a step late by at most half a 1/8 (480 ticks) and a
            // nudge by at most half a step, so this window is safe.
            const int firstStep = juce::jmax (0, (int) std::floor ((segTick - 2.0 * tps - (double) kDrumPpq) / st));
            const int lastStep = juce::jmin (seq.length() - 1, (int) std::ceil ((hiTick + (double) kDrumPpq) / st));

            const std::uint32_t pass = seqPass.load (std::memory_order_relaxed);

            // Probability: a hash of (pass, pattern, pad, step), so the chance is
            // rolled once per pass however many blocks the step spans, and a
            // bounce (pass counter restarts at 0) renders the same every time.
            auto chance = [pass, seqIndex] (int pad, int step, int percent)
            {
                if (percent >= 100)
                    return true;

                std::uint32_t h = pass * 2654435761u ^ (std::uint32_t) (seqIndex * 8191 + pad * 131 + step) * 2246822519u;
                h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
                return (int) (h % 100u) < percent;
            };

            for (int step = firstStep; step <= lastStep; ++step)
                for (int pad = 0; pad < kDrumPadCount; ++pad)
                {
                    if (seq.rowMute (pad) || seq.rowLength (pad) != 0 || ! seq.stepOn (pad, step))
                        continue;

                    const int ratchet = seq.stepRatchet (pad, step);
                    const double subTicks = (double) seq.stepTicks() / (double) ratchet;
                    const double firstTick = seq.eventTick (pad, step);
                    const bool rolled = chance (pad, step, seq.stepProbability (pad, step));

                    for (int k = 0; k < ratchet; ++k)
                    {
                        const double hitTick = firstTick + (double) k * subTicks;

                        if (k > 0 && hitTick >= (double) seq.lengthTicks())
                            break;

                        const int offset = segStart + sampleOf (hitTick - segTick);

                        if (offset < lo || offset >= hi)
                            continue;

                        if (bounceEndSample >= 0 && bounceSample + offset >= bounceEndSample)
                            continue;

                        // A step live recording just wrote ahead of the playhead:
                        // the hit already sounded, so skip this one firing.
                        if (k == 0)
                            if (const int sup = suppressStep[(size_t) pad].load (std::memory_order_relaxed);
                                sup != 0 && sup == seqIndex * 256 + step + 1)
                            {
                                suppressStep[(size_t) pad].store (0, std::memory_order_relaxed);
                                continue;
                            }

                        if (! rolled)
                            continue;

                        auto trig = makeTrigger (pad, seq.stepVelocity (pad, step), true, offset, ++triggerSequence);
                        const auto locks = seq.stepMods (pad, step);
                        trig.mods.tuneSemis = locks.tuneSemis;
                        trig.mods.cutoffOffset = locks.cutoffOffset;
                        trig.mods.forcedLayer = locks.forcedLayer;
                        trig.mods.attackScale = locks.attackScale;
                        trig.mods.decayScale = locks.decayScale;
                        renderTriggers.push (trig);
                    }
                }

            // Per-row (polyrhythm) rows shorter than the pattern loop inside it:
            // step s fires at eventTick(s) + m*rowLengthTicks for every wrap m
            // that lands in this block, independent of the pattern wrap.
            for (int pad = 0; pad < kDrumPadCount; ++pad)
            {
                const int rowSteps = seq.rowLength (pad);

                if (rowSteps <= 0 || seq.rowMute (pad))
                    continue;

                const int n = juce::jmin (rowSteps, seq.length());
                const double L = (double) rowSteps * (double) st;

                if (L <= 0.0)
                    continue;

                for (int step = 0; step < n; ++step)
                {
                    if (! seq.stepOn (pad, step))
                        continue;

                    const int ratchet = seq.stepRatchet (pad, step);
                    const double subTicks = (double) st / (double) ratchet;
                    const double firstTick = seq.eventTick (pad, step);
                    const bool rolled = chance (pad, step, seq.stepProbability (pad, step));
                    const long long mFirst = (long long) std::floor ((segTick - firstTick) / L);

                    for (long long m = mFirst; ; ++m)
                    {
                        const double base = firstTick + (double) m * L;

                        if (base >= hiTick)
                            break;

                        for (int k = 0; k < ratchet; ++k)
                        {
                            const double hitTick = base + (double) k * subTicks;

                            if (hitTick >= hiTick)
                                break;

                            const int offset = segStart + sampleOf (hitTick - segTick);

                            if (offset < lo || offset >= hi)
                                continue;

                            if (bounceEndSample >= 0 && bounceSample + offset >= bounceEndSample)
                                continue;

                            if (k == 0)
                                if (const int sup = suppressStep[(size_t) pad].load (std::memory_order_relaxed);
                                    sup != 0 && sup == seqIndex * 256 + step + 1)
                                {
                                    suppressStep[(size_t) pad].store (0, std::memory_order_relaxed);
                                    continue;
                                }

                            if (! rolled)
                                continue;

                            auto trig = makeTrigger (pad, seq.stepVelocity (pad, step), true, offset, ++triggerSequence);
                            const auto locks = seq.stepMods (pad, step);
                            trig.mods.tuneSemis = locks.tuneSemis;
                            trig.mods.cutoffOffset = locks.cutoffOffset;
                            trig.mods.forcedLayer = locks.forcedLayer;
                            trig.mods.attackScale = locks.attackScale;
                            trig.mods.decayScale = locks.decayScale;
                            renderTriggers.push (trig);
                        }
                    }
                }
            }

            // Note-off at each step's gate/note length. A Gate pad always gets
            // one (default one step); a one-shot only when its step carries an
            // explicit length, which truncates the sample (MPC note length).
            // Steps used to start a Gate voice and never end it, so it rang to
            // the end of the sample. A gate is cut at the pattern end.
            const double segEnd = segTick + (double) (hi - segStart) * tps;
            const double patternEnd = std::nextafter ((double) seq.lengthTicks(), 0.0);

            for (int pad = 0; pad < kDrumPadCount; ++pad)
            {
                if (seq.rowMute (pad) || seq.rowLength (pad) != 0)
                    continue;

                const bool gatePad = snap.program.pads[pad].triggerMode == DrumTriggerMode::Gate;

                for (int step = 0; step < seq.length(); ++step)
                {
                    if (! seq.stepOn (pad, step))
                        continue;

                    const int ratchet = seq.stepRatchet (pad, step);
                    const int len = seq.stepLength (pad, step);

                    if (! gatePad && len == seq.stepTicks())
                        continue;

                    // A step that did not sound this pass has no note-off either
                    // (it would cut the previous gate voice for nothing).
                    if (! chance (pad, step, seq.stepProbability (pad, step)))
                        continue;

                    // Ratcheted hits each get a gate of their own slice.
                    const double subTicks = (double) seq.stepTicks() / (double) ratchet;
                    const double gate = ratchet > 1 ? std::min ((double) len, subTicks) : (double) len;

                    for (int k = 0; k < ratchet; ++k)
                    {
                        const double hitTick = seq.eventTick (pad, step) + (double) k * subTicks;

                        if (k > 0 && hitTick >= (double) seq.lengthTicks())
                            break;

                        const double offTick = std::min (patternEnd, hitTick + gate);

                        if (offTick < segTick - 2.0 * tps || offTick > segEnd + tps)
                            continue;

                        const int offset = segStart + sampleOf (offTick - segTick);

                        if (offset < lo || offset >= hi)
                            continue;

                        auto off = makeTrigger (pad, 0.0f, false, offset, ++triggerSequence);
                        off.forceRelease = ! gatePad;
                        renderTriggers.push (off);
                    }
                }
            }
            // Per-row (polyrhythm) gate/note-off, same wraps as the hits.
            for (int pad = 0; pad < kDrumPadCount; ++pad)
            {
                const int rowSteps = seq.rowLength (pad);

                if (rowSteps <= 0 || seq.rowMute (pad))
                    continue;

                const bool gatePad = snap.program.pads[pad].triggerMode == DrumTriggerMode::Gate;
                const int n = juce::jmin (rowSteps, seq.length());
                const double L = (double) rowSteps * (double) st;

                for (int step = 0; step < n; ++step)
                {
                    if (! seq.stepOn (pad, step))
                        continue;

                    const int ratchet = seq.stepRatchet (pad, step);
                    const int len = seq.stepLength (pad, step);

                    if (! gatePad && len == seq.stepTicks())
                        continue;

                    if (! chance (pad, step, seq.stepProbability (pad, step)))
                        continue;

                    const double subTicks = (double) st / (double) ratchet;
                    const double gate = ratchet > 1 ? std::min ((double) len, subTicks) : (double) len;
                    const double firstTick = seq.eventTick (pad, step);
                    const long long mFirst = (long long) std::floor ((segTick - firstTick) / L);

                    for (long long m = mFirst; ; ++m)
                    {
                        const double base = firstTick + (double) m * L;

                        if (base > segEnd + 2.0 * tps)
                            break;

                        for (int k = 0; k < ratchet; ++k)
                        {
                            const double hitTick = base + (double) k * subTicks;
                            const double offTick = hitTick + gate;

                            if (offTick < segTick - 2.0 * tps || offTick > segEnd + tps)
                                continue;

                            const int offset = segStart + sampleOf (offTick - segTick);

                            if (offset < lo || offset >= hi)
                                continue;

                            auto off = makeTrigger (pad, 0.0f, false, offset, ++triggerSequence);
                            off.forceRelease = ! gatePad;
                            renderTriggers.push (off);
                        }
                    }
                }
            }

        };

        auto repeatOf = [&snap] (int position)
        {
            if (position < 0 || position >= (int) snap.chainRepeats.size())
                return 1;

            return juce::jlimit (1, 64, snap.chainRepeats[(size_t) position]);
        };

        auto advanceChain = [&]
        {
            seqPass.fetch_add (1, std::memory_order_relaxed);

            if (! freeRunning)
                return;   // the timeline picks the pattern, not the chain

            if (const int queued = queuedPattern.exchange (-1); queued >= 0 && ! snap.chainMode)
            {
                activePatternIndex = juce::jlimit (0, kDrumPatternCount - 1, queued);
                return;
            }

            if (snap.chainMode && ! snap.chain.empty())
            {
                // Song mode: replay the current entry until its repeat count is
                // used up, then step to the next one.
                if (const int left = chainRepeatLeft.load(); left > 0)
                {
                    chainRepeatLeft = left - 1;
                    return;
                }

                const int position = (chainPosition.load() + 1) % (int) snap.chain.size();
                chainPosition = position;
                chainRepeatLeft = repeatOf (position) - 1;
                activePatternIndex = juce::jlimit (0, kDrumPatternCount - 1, snap.chain[(size_t) position]);
            }
        };

        int segStart = firstSample;   // first sample of the current pattern segment

        for (int guard = 0; guard < 64 && segStart < endSample; ++guard)
        {
            const int active = juce::jlimit (0, kDrumPatternCount - 1, activePatternIndex.load());
            const auto& seq = snap.patterns[(size_t) active];
            const double len = (double) juce::jmax (1, seq.lengthTicks());

            if (tick >= len)
            {
                // The wrap fell on this block's first sample: steps of the old
                // pattern due on that sample sound first, then the next one.
                fire (seq, active, tick, segStart, segStart, segStart + 1);
                tick -= len * std::floor (tick / len);
                advanceChain();
                continue;
            }

            const int wrapAt = segStart + juce::jmax (0, sampleOf (len - tick));

            if (wrapAt >= endSample)
            {
                fire (seq, active, tick, segStart, segStart, endSample);
                tick += (double) (endSample - segStart) * tps;
                break;
            }

            // Wrap inside this block, on sample wrapAt (steps due on that very
            // sample still belong to this pattern); the next pattern starts
            // there, `overshoot` ticks past its own tick 0.
            fire (seq, active, tick, segStart, segStart, wrapAt + 1);
            tick = juce::jmax (0.0, (double) (wrapAt - segStart) * tps - (len - tick));
            segStart = wrapAt;
            advanceChain();
        }

        patternTick = tick;

        const auto& now = snap.patterns[(size_t) juce::jlimit (0, kDrumPatternCount - 1, activePatternIndex.load())];
        seqStepAtomic = juce::jlimit (0, juce::jmax (0, now.length() - 1),
                                      (int) (tick / (double) juce::jmax (1, now.stepTicks())));
    }

    void DrumEngine::scheduleRepeats (const Snapshot& snap, int numSamples)
    {
        const double tps = ticksPerSample();
        const double t0 = freeTick;
        const double t1 = t0 + (double) numSamples * tps;
        const int rate = juce::jmax (1, repeatPerBeat.load());
        const double grid = (double) kDrumPpq / (double) rate;
        const auto& swingSource = snap.patterns[(size_t) juce::jlimit (0, kDrumPatternCount - 1,
                                                                       activePatternIndex.load())];

        for (int pad = 0; pad < kDrumPadCount; ++pad)
        {
            const float velocity = repeatHeld[(size_t) pad].load (std::memory_order_acquire);

            if (velocity <= 0.0f)
                continue;

            // The press itself already sounded; start repeating from the grid
            // point at least half a grid after it.
            if (! repeatArmed[(size_t) pad].exchange (true))
                repeatArmTick[(size_t) pad] = t0 + 0.5 * grid;

            const long long kFirst = (long long) std::floor ((t0 - (double) kDrumPpq) / grid);
            const long long kLast = (long long) std::ceil ((t1 + (double) kDrumPpq) / grid);

            for (long long k = kFirst; k <= kLast; ++k)
            {
                const double t = swingSource.swingWarp ((double) k * grid);

                if (t < t0 || t >= t1 || t < repeatArmTick[(size_t) pad])
                    continue;

                const int offset = juce::jlimit (0, numSamples - 1, (int) std::floor ((t - t0) / tps));
                renderTriggers.push (makeTrigger (pad, velocity, true, offset, ++triggerSequence));

                // Recording: hand the hit to the message thread, which owns
                // the patterns (note-repeat rolls were played but never
                // recorded). Its pattern position is this block's start tick
                // plus the offset.
                if (seqRecording.load() && seqPlaying.load())
                {
                    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
                    repeatRecordFifo.prepareToWrite (1, s1, n1, s2, n2);

                    if (n1 + n2 > 0)
                    {
                        auto& slot = repeatRecordData[(size_t) (n1 > 0 ? s1 : s2)];
                        slot.pad = pad;
                        slot.velocity = velocity;
                        slot.tick = blockStartTick.load() + (double) offset * tps;
                        slot.pattern = blockStartPattern.load();
                    }

                    repeatRecordFifo.finishedWrite (n1 + n2 > 0 ? 1 : 0);
                }
            }
        }

        freeTick = t1;

        // Keep the clock small (a whole number of bars) so double precision
        // never erodes the grid; arm ticks move with it.
        constexpr double kWrap = (double) kDrumPpq * 4.0 * 4096.0;

        if (freeTick >= kWrap)
        {
            freeTick -= kWrap;

            for (auto& arm : repeatArmTick)
                arm -= kWrap;
        }
    }

    void DrumEngine::render (juce::AudioBuffer<float>& bus, int numSamples,
                             std::array<juce::AudioBuffer<float>, 2>* sends,
                             const DrumRenderTap* tap,
                             const DrumChannelRoutes* routes)
    {
        const int onlyChannel = tap != nullptr ? tap->onlyChannel : -1;
        const std::uint32_t keyMask = tap != nullptr && tap->keys != nullptr ? tap->keyMask : 0u;
        auto* keys = tap != nullptr ? tap->keys : nullptr;

        if (onlyChannel >= 0)
            sends = nullptr;   // a per-channel stem is the dry channel

        const auto* snapPtr = liveSnapshot();

        if (snapPtr == nullptr || numSamples <= 0)
            return;

        const auto& snap = *snapPtr;

        if (panicRequested.exchange (false))
        {
            sampler.reset();
            allocator.releaseAll();
        }

        // Schedule first, then drain: the sequencer's and note repeat's hits
        // for this block are handled in this block (the old order queued them
        // after the drain, so every step played one buffer late).
        if (seqPlaying.load())
            scheduleSteps (snap, numSamples);

        if (bounceEndSample < 0)   // held note-repeat pads are live input, not the song
            scheduleRepeats (snap, numSamples);

        drainTriggers (snap, numSamples, juce::Time::getMillisecondCounterHiRes());

        bool anySolo = false;

        for (const auto& channel : snap.program.channels)
            if (channel.solo)
                anySolo = true;

        int done = 0;

        while (done < numSamples)
        {
            const int n = juce::jmin (maxBlock, numSamples - done);

            for (auto& buffer : channelBuffers)
                buffer.clear (0, n);

            if (sends != nullptr)
                for (auto& buffer : sendScratch)
                    buffer.clear (0, n);

            sampler.render (channelBuffers, n, sends != nullptr ? &sendScratch : nullptr);

            // Hand finished voices back to the allocator.
            for (int v = 0; v < Sampler::kMaxVoices; ++v)
                if (allocator.isActive (v) && ! sampler.isActive (v))
                    allocator.freeVoice (v);

            if (keyMask != 0u)
                for (int c = 0; c < kDrumChannelCount && c < keys->getNumChannels(); ++c)
                    if ((keyMask >> c) & 1u)
                        keys->clear (c, done, n);

            for (int c = 0; c < kDrumChannelCount; ++c)
            {
                const auto& channel = snap.program.channels[c];

                if (onlyChannel >= 0 && c != onlyChannel)
                    continue;

                if (channel.mute || (anySolo && ! channel.solo))
                    continue;

                if (((keyMask >> c) & 1u) && c < keys->getNumChannels())
                {
                    // Post-volume, pre-pan mono: what the kick "is" on this channel.
                    const float k = 0.5f * channel.volume;
                    keys->addFrom (c, done, channelBuffers[(size_t) c], 0, 0, n, k);

                    if (channelBuffers[(size_t) c].getNumChannels() > 1)
                        keys->addFrom (c, done, channelBuffers[(size_t) c], 1, 0, n, k);
                }

                // Channel pan is a balance control (unity at centre). The pad
                // already applied the one pan law; a second constant-power law
                // here put centred pads 6 dB down and hard-panned ones 3 dB
                // above them.
                const double pan = juce::jlimit (0.0, 1.0, (double) channel.pan);
                const float gainL = channel.volume * (float) juce::jmin (1.0, 2.0 * (1.0 - pan));
                const float gainR = channel.volume * (float) juce::jmin (1.0, 2.0 * pan);

                // A routed channel renders into its submix sum (post
                // volume/pan) instead of the drum bus, so the submix's inserts
                // process it. Stems ignore routing: a stem is the dry channel.
                // An out-of-range route falls back to the bus rather than
                // dropping the channel's audio.
                juce::AudioBuffer<float>* dst = &bus;

                if (routes != nullptr && routes->sums != nullptr && onlyChannel < 0)
                {
                    const int route = channel.outputSubmix;

                    if (route >= 0 && route < routes->numSums)
                        dst = routes->sums + route;
                }

                const int dstChannels = dst->getNumChannels();

                if (dstChannels > 0)
                    dst->addFrom (0, done, channelBuffers[(size_t) c], 0, 0, n, gainL);

                if (dstChannels > 1)
                    dst->addFrom (1, done, channelBuffers[(size_t) c], 1, 0, n, gainR);
            }

            if (sends != nullptr)
                for (int k = 0; k < 2; ++k)
                    for (int ch = 0; ch < juce::jmin (2, (*sends)[(size_t) k].getNumChannels()); ++ch)
                        (*sends)[(size_t) k].addFrom (ch, done, sendScratch[(size_t) k], ch, 0, n);

            done += n;
        }

        // This block is done with the snapshot it borrowed.
        renderClock.blockCompleted();
    }
}
