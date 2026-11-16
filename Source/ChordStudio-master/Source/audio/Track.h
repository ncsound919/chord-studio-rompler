#pragma once

#include <JuceHeader.h>
#include "fm/FMSynth.h"
#include "PitchStack.h"
#include "PluginSlot.h"
#include "RtPublisher.h"
#include "Ducker.h"
#include <array>
#include <cstddef>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace cs
{
    // One mixer channel: an optional instrument slot + an ordered insert chain,
    // rendered to a stereo output. The chain is published to the audio thread as
    // an immutable snapshot, so message-thread edits never race the render and
    // never leave a dangling plugin pointer. The audio thread borrows the
    // snapshot as a raw pointer for the duration of one block and never touches
    // its refcount, so a plugin can never be destroyed on the audio thread --
    // see RtPublisher.
    class Track
    {
    public:
        static constexpr int kMaxInserts = 12;
        // Widest multi-out layout the instrument buffer is pre-sized for.
        // Must cover PluginSlot::kMaxProcessChannels: processInstrument grows
        // `out` (our instrumentBuffer) to the plugin's output count.
        static constexpr int kMaxMultiOutChannels = 16;

        Track() = default;
        ~Track();

        // Called once by AudioEngine during construction, before audio starts.
        void attachRenderClock (RenderClock& clock) noexcept { chain.attach (clock); }
        // The engine's transport adapter, applied to every plugin instance this
        // track hosts so tempo-synced plugins see the song position.
        void attachPlayHead (juce::AudioPlayHead* head) noexcept { playHead = head; }
        // Message thread: release chains the render can no longer reach.
        void collectRetiredChains() { chain.collect(); }

        void prepare (double sampleRate, int blockSize);
        void releaseResources();

        // Re-arm the gain/pan ramp so the next block applies the fader exactly
        // instead of gliding from the last block's value. prepare() does this
        // for a live device; an offline bounce must do it too, or the first
        // block of a bounce inherits the previous render's applied gain.
        void rearmGainRamp() { gainRampPrimed = false; }

        // Reset everything that makes a render stateful, so an offline bounce is
        // reproducible and composable: two renders of the same mix match, and a
        // stem is exactly the audio the full mix contains. Called at the start of
        // every bounce (AudioEngine::renderInternal). Without it the FM voices
        // keep their phase, the queued MIDI survives, and the fader ramps glide
        // from the previous render -- so a ring-out bled into the next bounce and
        // stems stopped summing to the mix.
        void resetForOfflineRender();

        // --- message thread ---
        void setInstrument (std::shared_ptr<juce::AudioPluginInstance> instance,
                            const juce::PluginDescription& description,
                            double sampleRate, int blockSize);
        void clearInstrument();
        // Returns false, leaving the chain untouched, when the track is already
        // at kMaxInserts. Callers must report that to the user rather than
        // assuming the insert landed.
        bool addInsert (std::shared_ptr<juce::AudioPluginInstance> instance,
                         const juce::PluginDescription& description,
                         double sampleRate, int blockSize);
        bool removeInsert (int index);
        bool moveInsert (int from, int to);

        void setInstrumentBypass (bool bypass);
        void setInsertBypass (int index, bool bypass);

        PluginSlot* instrumentSlot() const;
        PluginSlot* insertSlot (int index) const;
        int numInserts() const;

        // Sum of active plugin latencies for delay compensation. Uses the
        // block borrow on the audio thread and the atomic live pointer
        // elsewhere (never a shared_ptr copy, which would race publication).
        int totalLatencySamples() const;
        // Instrument-only latency (used when a channel sources another's bus).
        int instrumentLatencySamples() const;

        juce::String instrumentName() const;
        juce::String pluginName() const { return instrumentName(); }
        bool hasInstrument() const;
        bool hasPlugin() const { return hasInstrument(); }
        juce::AudioProcessor* instrumentProcessor() const;
        juce::AudioProcessor* processor() const { return instrumentProcessor(); }

        // --- routing (message thread writes; audio thread reads atomically) ---
        // sourceChannel < 0  => this channel plays its own instrument / synth.
        // sourceChannel >= 0 => this channel plays output bus `sourceBus` of
        //                      that channel's instrument (multi-out, e.g. Kontakt).
        std::atomic<int> sourceChannel { -1 };
        std::atomic<int> sourceBus { 0 };
        // outputBus < 0 => straight to master; >= 0 => that submix index.
        std::atomic<int> outputBus { -1 };

        // --- audio thread (multi-out) ---
        // Borrows the current chain once for a whole render pass. Every phase
        // (latency pass, source render, channel process) must then see the same
        // snapshot; re-reading live() mid-block let a publish split one block
        // across two different chains.
        void beginRenderBlock() noexcept
        {
            blockChain.store (chain.live(), std::memory_order_relaxed);
            blockActive.store (true, std::memory_order_relaxed);
        }

        // Clears the borrow at the end of a render pass, so a later call that
        // forgot beginRenderBlock (or a message-thread read) falls back to the
        // atomic live pointer instead of a snapshot that may since have been
        // collected.
        void endRenderBlock() noexcept
        {
            blockActive.store (false, std::memory_order_relaxed);
            blockChain.store (nullptr, std::memory_order_relaxed);
        }
        // Renders this channel's own instrument (or the fallback synth) into its
        // bus buffer. Returns the number of stereo output buses it exposes.
        int renderSourceBuses (juce::MidiBuffer& midi, int numSamples);
        // Drains queued MIDI then renders the source buses (used by the engine).
        int renderSource (int numSamples);
        // Marks this channel's rendered buses invalid, so a channel used as a
        // multi-out return cannot be sourced with stale audio from a previous
        // instrument. Does not release the buffer -- freeing and reallocating
        // it every block was a malloc/free pair on the audio thread.
        void clearBuses();
        // Points `out` at output bus `busIndex` (1/2, 3/4, ...) without
        // copying: setDataToReferTo only allocates when the channel count
        // changes, so steady-state use from the audio thread is free. Returns
        // false when the bus is invalid this block, leaving `out` untouched
        // (so the invalid path allocates nothing either). `out` must be
        // consumed synchronously -- never stored.
        bool referToBusBuffer (int busIndex, juce::AudioBuffer<float>& out);
        // Runs the insert chain + gain/pan from `input` (may be null) into `out`.
        void processChannel (const juce::AudioBuffer<float>* input,
                             juce::AudioBuffer<float>& out, int numSamples);
        int numSourceBuses() const;

        void noteOn (int midiNote, float velocity);
        void noteOff (int midiNote);
        void allNotesOff();

        // Internal FM synth patch (used when no VST instrument is loaded).
        void setSynthPatch (const fm::FMPatch& patch) { synth.setPatch (patch); }
        fm::FMPatch synthPatch() const { return synth.patch(); }
        void setSynthModConfig (const fm::ModConfig& config) { synth.setModConfig (config); }
        fm::ModConfig synthModConfig() const { return synth.modConfig(); }
        float synthOutputPeak() const { return synth.lastOutputPeak(); }

        // --- internal synth edit history (message thread only) ---
        // Records the pre-edit patch/mod config. Repeated edits to the same
        // `key` within a short window coalesce into one undo step (slider drags).
        void pushSynthUndo (const fm::FMPatch& before, const fm::ModConfig& beforeMod,
                            const std::string& key);
        bool undoSynth();
        bool redoSynth();
        bool canUndoSynth() const { return ! synthUndo.empty(); }
        bool canRedoSynth() const { return ! synthRedo.empty(); }
        void clearSynthHistory();
        void playChord (const std::vector<int>& notes, int bassNote,
                        float velocity, int durationMs);
        void postMidi (const juce::MidiMessage& message, int samplesFromNow);
        // Drops every queued-but-undelivered message. Used to stop live input
        // from bleeding into an offline bounce (and the bounce's notes from
        // bleeding back into live play afterwards). Message thread only.
        void flushPendingMidi();

        // --- live transport (audio thread only) ---
        // The engine's transport schedules note events here before the block;
        // renderSource drains them. A separate path from postMidi because the
        // transport runs on the audio thread and must not take `pendingLock`
        // (the message thread holds it briefly when a pad/chord is played).
        // `samplesFromNow` may exceed the block: a long note's note-off is held
        // and counts down. Drops silently (bounded) if the queue is full.
        void transportMidi (const juce::MidiMessage& message, int samplesFromNow);
        void transportAllNotesOff();
        // True when `n` more events fit; a note-on is only queued with room for its note-off, so a full queue can never leave a note stuck.
        bool transportHasRoom (int n) const noexcept { return transportPendingCount + n <= kTransportCapacity; }

        // --- mixer state (message thread writes, audio thread reads) ---
        std::atomic<float> gain { 1.0f };
        std::atomic<float> pan  { 0.5f };
        std::atomic<bool>  mute { false };
        std::atomic<bool>  solo { false };
        juce::String name;

        // --- pitch / transpose / tuning (message writes, audio reads) ---
        std::atomic<int> trackTranspose { 0 };
        std::atomic<float> trackPitchCents { 0.0f };
        std::atomic<float> trackTuningHz { 440.0f };

        void setPitch (int transpose, float pitchCents, float tuningHz) noexcept
        {
            PitchStack p;
            p.transpose = transpose;
            p.pitchCents = pitchCents;
            p.tuningHz = tuningHz;
            p.clamp();
            trackTranspose.store (p.transpose, std::memory_order_relaxed);
            trackPitchCents.store (p.pitchCents, std::memory_order_relaxed);
            trackTuningHz.store (p.tuningHz, std::memory_order_relaxed);
        }

        PitchStack trackPitchStack() const noexcept
        {
            PitchStack p;
            p.transpose = trackTranspose.load (std::memory_order_relaxed);
            p.pitchCents = trackPitchCents.load (std::memory_order_relaxed);
            p.tuningHz = trackTuningHz.load (std::memory_order_relaxed);
            return p;
        }

        void setInstrumentPitch (int transpose, float pitchCents, float tuningHz) noexcept
        {
            if (auto* slot = instrumentSlot())
                slot->setPitch (transpose, pitchCents, tuningHz);
        }

        PitchStack instrumentPitchStack() const noexcept
        {
            if (auto* slot = instrumentSlot())
                return slot->pitchStack();
            return {};
        }

        // Audio thread: total cents for this track (global handled by engine).
        // Returns track + instrument combined cents (global added by caller).
        float trackInstrumentCents() const noexcept
        {
            return trackPitchStack().cents() + instrumentPitchStack().cents();
        }

        // Audio thread: transform a MidiBuffer in place: transpose notes,
        // inject pitch-bend for fine cents. No allocation beyond reused buffer.
        void applyPitchToMidi (juce::MidiBuffer& midi) noexcept;

        // --- ducking (automix sidechain; message thread writes, audio reads) ---
        // Keyed by a drum-machine output channel, or by a mixer track; see
        // Ducker.h. -1 = off; when both are set the track key wins.
        std::atomic<int>   duckKey { -1 };
        std::atomic<int>   duckKeyTrack { -1 };
        std::atomic<float> duckDepthDb { 0.0f };
        std::atomic<float> duckThresholdDb { -30.0f };
        std::atomic<float> duckAttackMs { 5.0f };
        std::atomic<float> duckReleaseMs { 100.0f };

        DuckSettings duckSettings() const noexcept;
        void setDuck (const DuckSettings& settings) noexcept;

        // Multiplies `out` by the ducking gain for `key` (the key channel's
        // audio for this block, or null for none), delayed by `delaySamples`
        // so the dip lands after this channel's insert latency. Audio thread.
        void applyDuck (const float* key, juce::AudioBuffer<float>& out, int numSamples,
                        int delaySamples) noexcept;
        // Advances the ducker without applying it (the channel is muted or
        // soloed out this block). Audio thread.
        void idleDuck (const float* key, int numSamples, int delaySamples) noexcept;


    private:
        Ducker ducker;
        std::vector<float> duckGains;

        struct TimedMidi
        {
            juce::MidiMessage message;
            int samplesFromNow = 0;
        };

        struct Chain
        {
            std::shared_ptr<PluginSlot> instrument;
            std::array<std::shared_ptr<PluginSlot>, kMaxInserts> inserts;
            int numInserts = 0;
        };

        void publish (std::shared_ptr<const Chain> next);
        // Message thread: owning handle, safe to keep across blocks.
        std::shared_ptr<const Chain> currentChain() const;
        // Audio thread: the chain borrowed by beginRenderBlock(); never store
        // it past the block. `blockActive` (not a null pointer) distinguishes an
        // empty borrow from no borrow: a track published mid-block must not have
        // later phases of the same block see a different chain. Outside a block
        // the atomic live pointer is used.
        const Chain* liveChain() const noexcept
        {
            if (blockActive.load (std::memory_order_relaxed))
                return blockChain.load (std::memory_order_relaxed);

            return chain.live();
        }
        std::atomic<const Chain*> blockChain { nullptr };
        std::atomic<bool> blockActive { false };

        fm::FMSynth synth;
        juce::CriticalSection pendingLock;
        std::vector<TimedMidi> pending;
        juce::AudioPlayHead* playHead = nullptr;

        // Audio-thread-only transport queue (single producer = the transport,
        // single consumer = renderSource, both on the audio thread). Fixed
        // capacity so it never allocates; a full queue drops, it does not grow.
        static constexpr int kTransportCapacity = 2048;
        std::array<TimedMidi, kTransportCapacity> transportPending {};
        int transportPendingCount = 0;

        struct SynthSnapshot
        {
            fm::FMPatch patch;
            fm::ModConfig mod;
        };

        std::vector<SynthSnapshot> synthUndo;
        std::vector<SynthSnapshot> synthRedo;
        std::string synthUndoKey;
        double synthUndoTime = 0.0;

        // Immutable snapshot, borrowed by the audio thread as a raw pointer.
        RtPublisher<Chain> chain;

        juce::AudioBuffer<float> instrumentBuffer;  // sized to multi-out
        juce::AudioBuffer<float> channelBuffer;     // 2ch working buffer
        // Gain/pan applied by the previous block, so processChannel can ramp to
        // the new target instead of stepping the waveform at the block boundary
        // (automating a fader or muting must not click). The first block after
        // prepare() is applied exactly (primed), so a static mix is unchanged.
        float lastGainL = 1.0f;
        float lastGainR = 1.0f;
        bool gainRampPrimed = false;
        // Reused every block. A local MidiBuffer allocated on its first
        // addEvent and freed on scope exit, i.e. once per track per block that
        // had a note in it.
        juce::MidiBuffer renderMidi;
        // False when clearBuses() has invalidated the rendered buses. Cheaper
        // and safer than releasing instrumentBuffer to signal the same thing.
        bool sourceBusesValid = false;
        double sr = 44100.0;
        int bs = 512;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Track)
    };
}
