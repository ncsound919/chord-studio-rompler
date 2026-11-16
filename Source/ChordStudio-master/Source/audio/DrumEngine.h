#pragma once

#include <JuceHeader.h>
#include "Sample.h"
#include "SamplePool.h"
#include "Sampler.h"
#include "RtPublisher.h"
#include "drums/StepSequencer.h"
#include "drums/DrumProgram.h"
#include "drums/VoiceAllocator.h"
#include <array>
#include <atomic>
#include <deque>
#include <vector>

namespace cs
{
    // Owns the drum program, sample table and voice pool, and sums 24 channel
    // strips into a stereo drum bus. Program/sample edits are published to the
    // audio thread as an immutable snapshot (shared_ptr), matching the pattern
    // Track and PluginSlot already use.
    // Optional per-block extras for DrumEngine::render.
    struct DrumRenderTap
    {
        // >= 0: render only this output channel (a per-channel stem). Pad
        // sends are dropped in that case: a stem is the dry channel.
        int onlyChannel = -1;
        // Channels whose post-volume mono signal is written to `keys`
        // (lane c = channel c, sample 0 = the block start). Muted channels
        // write silence. Used as ducking keys.
        std::uint32_t keyMask = 0;
        juce::AudioBuffer<float>* keys = nullptr;
    };

    // Per-block channel routing for DrumEngine::render. A channel whose
    // snapshot `outputSubmix` names one of these sum buffers renders there
    // (post volume/pan) instead of the drum bus, so it can run through that
    // submix's inserts. Routing is ignored for per-channel stems
    // (`onlyChannel >= 0`): a stem is the dry channel, routing or not.
    struct DrumChannelRoutes
    {
        juce::AudioBuffer<float>* sums = nullptr;  // stereo sum buffers
        int numSums = 0;
    };

    class DrumEngine
    {
    public:
        DrumEngine();
        ~DrumEngine();

        void prepare (double sampleRate, int maxBlockSize);
        void release();

        // --- message thread ---
        // Every pad owns one decoded sample per velocity layer (0 = primary,
        // 1..3 = alt layers). The overloads without a layer index address the
        // primary, which is what a single-layer pad uses.
        void setProgram (const DrumProgramSettings& newProgram);
        DrumProgramSettings programCopy() const;
        void setSample (int pad, int layer, SamplePtr sample);
        void setSample (int pad, SamplePtr sample) { setSample (pad, 0, std::move (sample)); }
        SamplePtr sampleFor (int pad, int layer = 0) const;
        // `displayName` (optional) keeps the pad's own sample name instead of
        // the file's -- a kit reload reads "01_Kick.wav" from its KitData
        // folder but the pad was called "Kick".
        bool loadSample (int pad, int layer, const juce::File& file, juce::String& error,
                         const juce::String& displayName = {});
        // Assigns an already-decoded sample as if `file` had just been loaded
        // (kit reload shares one decode between pads that use the same file).
        void setLoadedSample (int pad, int layer, SamplePtr sample, const juce::File& file,
                              const juce::String& displayName = {});
        bool loadSample (int pad, const juce::File& file, juce::String& error)
        {
            return loadSample (pad, 0, file, error);
        }
        bool loadSampleFromMemory (int pad, int layer, const void* data, size_t size,
                                   const juce::String& name, juce::String& error);
        bool loadSampleFromMemory (int pad, const void* data, size_t size,
                                   const juce::String& name, juce::String& error)
        {
            return loadSampleFromMemory (pad, 0, data, size, name, error);
        }

        // Decodes a file into an immutable sample without touching the program,
        // so the decode can run on a background thread (SamplePool::load is
        // message/background-safe). Pair the result with setLoadedSample() on
        // the message thread. Returns null on failure.
        SamplePtr decodeSampleFile (const juce::File& file, juce::String& error)
        {
            return pool.load (file, error);
        }

        // Region bookkeeping when a layer's audio changes (message thread).
        // resetLayerRegion: a different sample was loaded -- play all of it
        // (start/end, slice, loop points and offset back to defaults).
        // remapLayerRegion: the same audio was trimmed to [trimStart, trimEnd),
        // stretched by `stretch`, then optionally reversed (applySampleEdit's
        // order); positions follow the audio, an emptied region resets.
        // Both push an undo step unless inside an undo group.
        void resetLayerRegion (int pad, int layer);
        void remapLayerRegion (int pad, int layer, int trimStart, int trimEnd,
                               double stretch, bool reversed, int newLength);

        // General undo for program/pattern/sample edits.
        bool canUndo() const { return ! undoStack.empty(); }
        bool undo();
        // Groups several edits into a single undo step (e.g. loading a kit).
        void beginUndoGroup();
        void endUndoGroup();

        // Downsampled peaks (0..1) for waveform display. Message thread.
        std::vector<float> samplePeaks (int pad, int layer, int buckets) const;
        std::vector<float> samplePeaks (int pad, int buckets) const
        {
            return samplePeaks (pad, 0, buckets);
        }

        // --- trigger (message thread; queued for the audio thread) ---
        // A programmatic trigger lands on the next block's first sample, so
        // offline renders are deterministic. Live UI/hardware hits use the
        // *Live variants instead: they are timestamped and the audio thread
        // places them by arrival time (constant one-buffer latency, no jitter).
        void triggerPad (int pad, float velocity = 1.0f);
        void triggerPadLive (int pad, float velocity);
        void triggerPadAt (int pad, float velocity, int sampleOffset);
        // A hit with MPC modifiers: the MIDI note that fired it (keytrack),
        // and 16 Levels offsets / a forced velocity layer.
        struct HitMods
        {
            int note = -1;
            float tuneSemis = 0.0f;
            float cutoffOffset = 0.0f;
            float attackScale = 1.0f;
            float decayScale = 1.0f;
            int forcedLayer = -1;
        };
        void triggerPadWith (int pad, float velocity, const HitMods& mods, int sampleOffset = 0);
        void triggerPadWithLive (int pad, float velocity, const HitMods& mods, int sampleOffset = 0);
        void releasePad (int pad);
        void releasePadLive (int pad);
        void allNotesOff();

        // MIDI-input thread: hardware pad hits go straight to the audio thread
        // through their own single-producer queue instead of waiting in the
        // message queue behind the UI. Recording a hit into the pattern stays
        // on the message thread (recordHit), since patterns are message-thread
        // state.
        void triggerPadFromMidi (int pad, float velocity);
        void releasePadFromMidi (int pad);
        // `hitTimeMs` (juce::Time::getMillisecondCounterHiRes) is when the hit
        // happened -- stamp it on the MIDI thread so the message-thread hop
        // does not push the recorded step late. < 0 = now.
        void recordHit (int pad, float velocity, double hitTimeMs = -1.0);

        // Audio-device output latency, used to place live-recorded hits where
        // they were heard rather than where the render clock already is.
        void setOutputLatencySamples (int latencySamples) { outputLatencySamples = juce::jmax (0, latencySamples); }

        // Message thread: true once since live recording last changed a
        // pattern (the UI polls this to refresh the step grid).
        bool takeRecordedChange() noexcept { return recordedChange.exchange (false); }

        // Message thread, ~30x/s: writes note-repeat hits the audio thread
        // played while recording into the pattern (patterns are message-thread
        // state, so the audio thread queues them instead of writing).
        void commitRecordedRepeats();

        // External MIDI on the drum channel (10, as MIDI export writes):
        // which pad a note plays, by each pad's Pad note. -1 = none. Lock-free,
        // any thread (rebuilt by publish()).
        int padForNote (int note) const noexcept
        {
            return note >= 0 && note < 128 ? (int) noteToPad[(size_t) note].load (std::memory_order_relaxed) : -1;
        }

        // MIDI-thread hits are placed by arrival time inside the next block
        // (constant one-buffer delay, no jitter) instead of all landing on
        // its first sample. On by default.
        void setMidiTimestamping (bool on) { midiTimestamping = on; }

        // MPC Erase while playing: removes `pad`'s hit on `step` of the
        // playing pattern without an undo step of its own (call
        // markUndoPoint() once when the erase gesture starts).
        void eraseStep (int pad, int step);
        void markUndoPoint() { pushUndo(); }

        // --- 16 Levels (MPC) ---
        // Pads 0..15 of the hardware bank then play `sourcePad` with a level
        // taken from their position: velocity 8..127, tune -8..+7 st, filter
        // cutoff -0.5..+0.25, layer 1..4, attack/decay 0.25x..2x.
        enum class SixteenLevels { Off = 0, Velocity, Tune, Filter, Layer, Attack, Decay };
        static HitMods sixteenLevelsMods (SixteenLevels mode, int level, float& velocityInOut) noexcept;

        // --- note repeat (audio clock) ---
        // Held pads re-fire on the repeat grid (steps per beat, same values as
        // the pattern grid), locked to the sequencer when it runs and to a
        // free-running clock otherwise, with the current pattern's swing.
        void setNoteRepeatRate (int stepsPerBeat);
        int noteRepeatRate() const noexcept { return repeatPerBeat.load(); }
        void holdRepeatPad (int pad, float velocity);   // message or MIDI thread

        // Song timeline drive (audio thread, once per block, before render):
        // each segment plays pattern `pattern` over block samples
        // [startSample, endSample), `startTick` (960 PPQ) into the pattern
        // (it wraps by the pattern's own length). count < 0 hands the drums
        // back to their own clock/chain. `tempo` is the song tempo.
        struct TimelineSeg
        {
            int pattern = 0;
            int startSample = 0;
            int endSample = 0;
            double startTick = 0.0;
        };
        static constexpr int kMaxTimelineSegs = 16;
        void setTimelineBlock (const TimelineSeg* segs, int count, double tempo) noexcept
        {
            tlCount = count < 0 ? -1 : juce::jmin (count, kMaxTimelineSegs);

            for (int i = 0; i < tlCount; ++i)
                tlSegs[(size_t) i] = segs[i];

            if (tlCount >= 0)
                seqTempo = juce::jlimit (30.0, 300.0, tempo);
        }
        // Aftertouch while a pad is held in note repeat: the repeat's velocity
        // follows the pressure (MPC). pad < 0 applies to every held repeat
        // (channel pressure). Ignored for pads that are not repeating.
        void setRepeatPressure (int pad, float pressure);
        float heldRepeatVelocity (int pad) const noexcept { return repeatHeld[(size_t) pad].load (std::memory_order_acquire); }
        void releaseRepeatPad (int pad);
        void releaseAllRepeatPads();

        // --- step sequencer (message thread edits; published to audio thread) ---
        void setSequencerTempo (double bpm);
        void setSequencerPlaying (bool playing);
        // Move the playing pattern's clock to `ticks` (960 PPQ), so the drum
        // sequencer can follow a song-transport locate. Applied at the next
        // block; in chain mode it only re-phases the pattern now playing.
        void setSequencerPosition (double ticks);
        void setSequencerRecording (bool recording);
        bool isSequencerPlaying() const noexcept { return seqPlaying.load(); }
        bool isSequencerRecording() const noexcept { return seqRecording.load(); }
        int currentStep() const noexcept { return seqStepAtomic.load(); }

        int patternLength() const noexcept { return patterns[(size_t) currentPattern].length(); }
        double patternSwing() const noexcept { return patterns[(size_t) currentPattern].swing(); }
        bool stepOn (int pad, int step) const { return patterns[(size_t) currentPattern].stepOn (pad, step); }
        float stepVelocity (int pad, int step) const { return patterns[(size_t) currentPattern].stepVelocity (pad, step); }

        void setPatternLength (int steps);
        void setPatternSwing (double amount);
        // MPC Time Correct grid for the current pattern: 2, 3, 4, 6, 8 or 12
        // steps per beat (1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T).
        void setPatternStepsPerBeat (int stepsPerBeat);
        int patternStepsPerBeat() const noexcept { return patterns[(size_t) currentPattern].stepsPerBeat(); }
        // Swing grid for the current pattern: 8 or 16.
        void setPatternSwingDivision (int division);
        int patternSwingDivision() const noexcept { return patterns[(size_t) currentPattern].swingDivision(); }
        // Time signature numerator (bar = perBeat * beats; denominator is the
        // quarter note). 4/4 default, so 3/4, 5/4, 7/4 work.
        void setPatternBeatsPerBar (int beats);
        int patternBeatsPerBar() const noexcept { return patterns[(size_t) currentPattern].beatsPerBar(); }
        // Per-row mute for the current pattern.
        void setRowMute (int pad, bool muted);
        bool rowMute (int pad) const { return patterns[(size_t) currentPattern].rowMute (pad); }
        // Per-row length in steps (0 = the pattern length); a shorter row loops
        // inside the pattern (polyrhythm).
        void setRowLength (int pad, int steps);
        int rowLength (int pad) const { return patterns[(size_t) currentPattern].rowLength (pad); }
        // MPC Shift Timing for one step, in ticks (960 PPQ).
        void setStepNudge (int pad, int step, int ticks);
        int stepNudge (int pad, int step) const { return patterns[(size_t) currentPattern].stepNudge (pad, step); }
        // Gate length of a step (Gate-mode pads), ticks; 0 resets to one step.
        void setStepLength (int pad, int step, int ticks);
        int stepLength (int pad, int step) const { return patterns[(size_t) currentPattern].stepLength (pad, step); }
        bool stepLengthIsDefault (int pad, int step) const
        {
            return patterns[(size_t) currentPattern].stepLength (pad, step) == patterns[(size_t) currentPattern].stepTicks();
        }
        // Per-step probability (percent) and ratchet count (1..8).
        void setStepProbability (int pad, int step, int percent);
        int stepProbability (int pad, int step) const { return patterns[(size_t) currentPattern].stepProbability (pad, step); }
        void setStepRatchet (int pad, int step, int count);
        int stepRatchet (int pad, int step) const { return patterns[(size_t) currentPattern].stepRatchet (pad, step); }
        void toggleStep (int pad, int step);
        void setStep (int pad, int step, bool on, float velocity = 0.85f);
        void clearPadSteps (int pad);
        void clearPattern();

        // Pattern bank + song chain (MPC-style sequences / song).
        void selectPattern (int index);
        int currentPatternIndex() const noexcept { return currentPattern; }
        int playingPatternIndex() const noexcept { return activePatternIndex.load(); }
        void setChain (const std::vector<int>& patternIndices);
        std::vector<int> chain() const { return chainIndices; }
        // Repeat count per chain entry (MPC song mode). Clamped 1..64.
        void setChainRepeats (const std::vector<int>& repeats);
        std::vector<int> chainRepeatsCopy() const { return chainRepeats; }
        void setChainMode (bool enabled);
        bool chainMode() const noexcept { return chainEnabled.load(); }
        const std::array<StepSequencer, kDrumPatternCount>& patternSet() const { return patterns; }
        void setPatternSet (const std::array<StepSequencer, kDrumPatternCount>& set);
        void setPattern (int index, const StepSequencer& pattern);
        // 1..4 steps; 0 = off (MPC Time Correct off): the hit keeps its exact
        // timing as a step nudge.
        void setRecordQuantize (int steps) { recordQuantizeSteps = juce::jlimit (0, 4, steps); }
        int recordQuantize() const noexcept { return recordQuantizeSteps.load(); }

        // --- offline bounce ---
        // Starts the pattern (or chain) from its first tick at `bpm` for a
        // bounce and returns what to restore afterwards. Steps at or after
        // `endSample` (the song end, before the tail) do not fire, so the
        // pattern does not loop into the release tail; < 0 means no end.
        // Audio-thread owner only (the bounce holds the render lock).
        struct TransportState
        {
            bool playing = false;
            double tempo = 120.0;
        };
        TransportState beginBounce (double bpm, bool playPattern, int64_t endSample = -1);
        void endBounce (const TransportState& previous);
        // True when any pattern the sequencer would play has an active step.
        bool hasPatternContent() const;

        // --- audio thread ---
        // Sums the drum channels into `bus`. When `sends` is given, pad Send
        // 1/2 are added into those two stereo buffers. When `routes` is given,
        // channels naming one of its sums render there instead of `bus`.
        void render (juce::AudioBuffer<float>& bus, int numSamples,
                     std::array<juce::AudioBuffer<float>, 2>* sends = nullptr,
                     const DrumRenderTap* tap = nullptr,
                     const DrumChannelRoutes* routes = nullptr);

        int activeVoices() const;

        // Diagnostics/tests: how many triggers the render side has dequeued and
        // acted on. Proves a producer's hits are neither lost nor duplicated
        // (the FIFOs are per-producer; this is the total the audio thread saw).
        std::uint64_t handledTriggers() const noexcept
        {
            return handledTriggerCount.load (std::memory_order_relaxed);
        }

        // Diagnostics/tests: hits that a full producer FIFO had to discard. A
        // non-zero value means audible dropped hits, not a lost message.
        std::uint64_t droppedTriggers() const noexcept
        {
            return messageTriggers.droppedCount() + midiTriggers.droppedCount()
                 + renderTriggers.droppedCount();
        }

        // Most triggers a single producer can have queued for one render block.
        // The FIFO reserves one slot, so an over-filled queue accepts this many
        // minus one; exposed so the delivery test can bound a dropped batch
        // without guessing.
        static constexpr int kTriggerCapacity = 512;

    private:
        // One decoded sample per velocity layer, so the layer chosen from the
        // hit velocity is also the layer whose audio plays.
        using PadSamples = std::array<SamplePtr, kDrumLayerCount>;

        struct Snapshot
        {
            DrumProgramSettings program;
            std::array<PadSamples, kDrumPadCount> samples;
            std::array<StepSequencer, kDrumPatternCount> patterns;
            std::vector<int> chain;
            // Repeat count per chain entry (>0; 1 = play once). Parallel to
            // `chain`; a short/empty vector means all 1s.
            std::vector<int> chainRepeats;
            bool chainMode = false;

            // Derived on the message thread in publish() so the audio thread
            // does not rescan 128 pads per trigger. Pad solo is enforced where
            // pad mute already is -- at trigger time, in handleTrigger.
            bool anyPadSolo = false;
        };

        struct Trigger
        {
            int pad = 0;
            float velocity = 1.0f;
            bool noteOn = true;
            int sampleOffset = 0;
            // Global arrival order assigned by the pushing thread. The two
            // producer queues are merged by this so a sequencer hit queued
            // before a UI hit is processed first (mute-group choking, mono and
            // voice stealing all depend on order).
            std::uint64_t sequence = 0;
            HitMods mods;
            bool fromSimult = false;   // simult-fired copy: do not fan out again
            // Scheduled note-off for a one-shot pad carrying a step note length:
            // the engine would otherwise ignore a note-off on a one-shot.
            bool forceRelease = false;
            // MIDI-thread arrival time (ms); >= 0 places the hit inside the
            // block by time (see setMidiTimestamping).
            double timeMs = -1.0;
        };

        static Trigger makeTrigger (int pad, float velocity, bool noteOn, int sampleOffset,
                                    std::uint64_t sequence) noexcept
        {
            Trigger t;
            t.pad = pad;
            t.velocity = velocity;
            t.noteOn = noteOn;
            t.sampleOffset = sampleOffset;
            t.sequence = sequence;
            return t;
        }

        // juce::AbstractFifo is single-producer/single-reader, and the two call
        // sides live on different threads (user hits arrive on the message
        // thread; the step sequencer fires from the audio thread). One queue per
        // producer keeps each FIFO's contract intact; the audio thread merges
        // them by `sequence` when draining. A shared queue used to lose one of
        // two simultaneous hits and deliver the other twice.
        struct TriggerQueue
        {
            void push (const Trigger& trigger)
            {
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                fifo.prepareToWrite (1, start1, size1, start2, size2);

                if (size1 > 0)
                    data[(size_t) start1] = trigger;
                else if (size2 > 0)
                    data[(size_t) start2] = trigger;
                else
                {
                    // A full queue used to discard the hit silently: nothing was
                    // written, finishedWrite(0) correctly reported no progress,
                    // and every producer returns void, so a dropped drum hit left
                    // no trace at all. Count every drop, but log only the 0 -> 1
                    // transition so a stuck sequencer says so once instead of
                    // once per hit. (Comparing fetch_add's result against a
                    // separately loaded "previous" value would log every time:
                    // this is a single producer, so the two always agree.)
                    if (dropped.fetch_add (1, std::memory_order_relaxed) == 0)
                        juce::Logger::writeToLog ("drums: trigger queue full, hits are being "
                                                  "dropped (first on pad "
                                                  + juce::String (trigger.pad) + ")");
                }

                fifo.finishedWrite (size1 + size2);
            }

            std::uint64_t droppedCount() const noexcept
            {
                return dropped.load (std::memory_order_relaxed);
            }

            // Copies everything ready into dst[offset...]; returns the count.
            int readInto (Trigger* dst, int offset, int maxCount)
            {
                int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
                fifo.prepareToRead (fifo.getNumReady(), start1, size1, start2, size2);

                int n = 0;

                for (int i = 0; i < size1 && n < maxCount; ++i)
                    dst[offset + n++] = data[(size_t) (start1 + i)];

                for (int i = 0; i < size2 && n < maxCount; ++i)
                    dst[offset + n++] = data[(size_t) (start2 + i)];

                fifo.finishedRead (size1 + size2);
                return n;
            }

            juce::AbstractFifo fifo { kTriggerCapacity };
            std::array<Trigger, kTriggerCapacity> data;
            std::atomic<std::uint64_t> dropped { 0 };
        };

        // Audio thread: borrowed for one render block only.
        const Snapshot* liveSnapshot() const noexcept { return snapshot.live(); }
        void publish();
        void pushUndo();
        void handleTrigger (const Trigger& trigger, const Snapshot& snapshot);
        void drainTriggers (const Snapshot& snapshot, int numSamples, double renderMs);
        double ticksPerSample() const noexcept;
        void recordPad (int pad, float velocity, double hitTimeMs, const HitMods* mods = nullptr);
        // Writes a hit heard at `heardTick` of pattern `target`.
        void recordAt (int target, int pad, float velocity, double heardTick, const HitMods* mods);
        void scheduleSteps (const Snapshot& snapshot, int numSamples);
        // Runs the pattern clock over samples [firstSample, endSample) of this
        // block from patternTick; freeRunning false = the timeline drives it.
        void scheduleStepsCore (const Snapshot& snapshot, int firstSample, int endSample, bool freeRunning);
        void scheduleRepeats (const Snapshot& snapshot, int numSamples);

        DrumProgramSettings program;
        std::array<PadSamples, kDrumPadCount> samples;
        std::array<StepSequencer, kDrumPatternCount> patterns;
        int currentPattern = 0;
        std::vector<int> chainIndices;
        std::vector<int> chainRepeats;   // parallel to chainIndices; >= 1 each

        struct UndoState
        {
            DrumProgramSettings program;
            std::array<PadSamples, kDrumPadCount> samples;
            std::array<StepSequencer, kDrumPatternCount> patterns;
            std::vector<int> chain;
            std::vector<int> chainRepeats;
            bool chainMode = false;
            int patternIndex = 0;
        };

        std::deque<UndoState> undoStack;   // entries are ~1.2 MB: pop_front, not vector::erase
        int undoGroupDepth = 0;
        std::atomic<int> activePatternIndex { 0 };
        std::atomic<int> chainPosition { 0 };
        // Replays left on the current chain entry before advancing (song mode).
        std::atomic<int> chainRepeatLeft { 0 };
        // Audio-thread only: this block's timeline segments (-1 = not driven).
        std::array<TimelineSeg, kMaxTimelineSegs> tlSegs {};
        int tlCount = -1;
        // Pattern passes since play/bounce start; seeds the per-step probability
        // roll so a step's chance is decided once per pass (not once per block)
        // and a bounce repeats exactly.
        std::atomic<std::uint32_t> seqPass { 0 };
        std::atomic<bool> chainEnabled { false };
        std::atomic<int> recordQuantizeSteps { 1 };

        std::atomic<bool> seqPlaying { false };
        std::atomic<bool> seqRecording { false };
        std::atomic<double> seqTempo { 120.0 };
        std::atomic<int> seqStepAtomic { 0 };
        // Position inside the playing pattern, in ticks (kDrumPpq). Written
        // by the audio thread once per block; read by live recording.
        std::atomic<double> patternTick { 0.0 };
        // Live-record clock: the playing pattern's tick at the start of the
        // last rendered block, when (ms) that block was rendered, and which
        // pattern was playing. A hit heard now is outputLatency behind it.
        std::atomic<double> blockStartTick { 0.0 };
        std::atomic<double> blockStartMs { 0.0 };
        std::atomic<int> blockStartPattern { 0 };
        std::atomic<int> outputLatencySamples { 0 };
        // Per pad: a step (encoded pattern * 256 + step + 1) that live
        // recording just wrote ahead of the render position, so the sequencer
        // must not fire it this pass (the hit already sounded). 0 = none.
        std::array<std::atomic<int>, kDrumPadCount> suppressStep {};
        // A pattern picked while playing starts at the end of the current one
        // (MPC "next sequence"), not mid-bar. -1 = none.
        std::atomic<int> queuedPattern { -1 };
        // Atomic: setSequencerPlaying(true) may run on the audio thread (count-in
        // drum start), not only the message thread.
        std::atomic<bool> recordUndoPushed { false };
        std::atomic<bool> recordedChange { false };

        // Note-repeat hits played while recording (audio -> message thread).
        struct RecordedRepeat
        {
            int pad = 0;
            float velocity = 0.0f;
            double tick = 0.0;
            int pattern = 0;
        };
        static constexpr int kRepeatRecordCapacity = 1024;
        juce::AbstractFifo repeatRecordFifo { kRepeatRecordCapacity };
        std::array<RecordedRepeat, kRepeatRecordCapacity> repeatRecordData;

        std::array<std::atomic<std::int8_t>, 128> noteToPad {};
        std::atomic<bool> midiTimestamping { true };
        double lastRenderMs = 0.0;               // audio thread
        // Offline bounce: samples scheduled since the bounce started, and
        // the sample at which step scheduling stops (-1: no bounce).
        int64_t bounceSample = 0;
        int64_t bounceEndSample = -1;
        // Free-running clock for note repeat while the sequencer is stopped.
        double freeTick = 0.0;

        // Note repeat: per pad, the held velocity (0 = not held) and whether
        // the audio thread has armed it yet (arming skips the grid point the
        // press itself already played).
        std::atomic<int> repeatPerBeat { 4 };
        std::array<std::atomic<float>, kDrumPadCount> repeatHeld {};
        std::array<std::atomic<bool>, kDrumPadCount> repeatArmed {};
        std::array<double, kDrumPadCount> repeatArmTick {};
        // Written on the message thread (setSequencerPlaying/prepare), read and
        // cleared on the audio thread.
        std::atomic<bool> seqStartPending { false };
        // Transport locate: re-phase the pattern to this tick (960 PPQ) at the
        // next block, before scheduling.
        std::atomic<bool> locatePending { false };
        std::atomic<double> locateTick { 0.0 };

        // Snapshots carry shared_ptrs to the loaded samples. Handing the audio
        // thread a refcounted copy meant a pad swap could free several megabytes
        // of sample data from inside render(); it borrows a raw pointer instead
        // and the message thread does the freeing.
        RtPublisher<Snapshot> snapshot;

        // The drum engine keeps its own clock rather than borrowing the host's,
        // so it is safe to use standalone (tools and tests construct one
        // directly). prepare()/release() flip the rendering flag and render()
        // ticks it, which is all the reclamation rule needs.
        RenderClock renderClock;

    public:
        // Message thread: release snapshots the render can no longer reach, and
        // the sample buffers finished voices handed over.
        void collectRetiredSnapshots()
        {
            snapshot.collect();
            sampler.collectFinishedSamples();
        }

    private:

        // Message-thread hits (UI pads, bridge).
        TriggerQueue messageTriggers;
        // MIDI-input-thread hits (hardware pads).
        TriggerQueue midiTriggers;
        // Audio-thread hits: the step sequencer's own triggers.
        TriggerQueue renderTriggers;

        // Arrival-order stamp; incremented by either producer.
        std::atomic<std::uint64_t> triggerSequence { 0 };
        // Merge scratch, audio-thread only. Three sources of at most
        // (kTriggerCapacity - 1) each.
        std::array<Trigger, 3 * kTriggerCapacity> triggerScratchA;
        std::array<Trigger, 3 * kTriggerCapacity> triggerScratchB;

        SamplePool pool;
        Sampler sampler;
        VoiceAllocator allocator;

        std::array<juce::AudioBuffer<float>, kDrumChannelCount> channelBuffers;
        std::array<juce::AudioBuffer<float>, 2> sendScratch;
        double sr = 44100.0;
        int maxBlock = 512;
        std::atomic<bool> panicRequested { false };
        std::atomic<std::uint64_t> handledTriggerCount { 0 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumEngine)
    };
}
