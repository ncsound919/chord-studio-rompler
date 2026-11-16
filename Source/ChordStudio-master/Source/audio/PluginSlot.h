#pragma once

#include <JuceHeader.h>
#include "PitchStack.h"
#include <atomic>
#include <memory>

namespace cs
{
    // One hosted plugin in a chain.
    //
    // A slot is immutable once constructed: the instance it holds is set in the
    // constructor and never replaced. Swapping a plugin means building a new
    // slot and publishing a new chain, which is what every call site already
    // does. That is what lets the audio thread call processEffect() with no lock
    // and no refcount traffic -- there is nothing for a message-thread edit to
    // race against, and the slot's lifetime is owned by the chain snapshot (see
    // RtPublisher), never by the audio thread.
    //
    // Bypass is the one piece of mutable state, and it is a plain atomic flag.
    class PluginSlot
    {
    public:
        // An empty slot. Renders nothing; kept so a chain position can be held
        // open without a plugin.
        PluginSlot();

        PluginSlot (std::shared_ptr<juce::AudioPluginInstance> instance,
                    const juce::PluginDescription& description,
                    double sampleRate, int blockSize);

        ~PluginSlot();

        void prepare (double sampleRate, int blockSize);
        void releaseResources();

        juce::String name() const;
        juce::String identifier() const;
        bool isInstrument() const;
        juce::AudioProcessor* processor() const noexcept { return plugin.get(); }
        const std::shared_ptr<juce::AudioPluginInstance>& instance() const noexcept { return plugin; }

        // Bypass is a message-thread flag; the audio thread reads it atomically.
        void setBypass (bool shouldBypass);
        bool isBypassed() const;

        // --- per-instrument pitch (message writes, audio reads) ---
        std::atomic<int> instTranspose { 0 };
        std::atomic<float> instPitchCents { 0.0f };
        std::atomic<float> instTuningHz { 440.0f };

        void setPitch (int transpose, float pitchCents, float tuningHz) noexcept
        {
            PitchStack p;
            p.transpose = transpose;
            p.pitchCents = pitchCents;
            p.tuningHz = tuningHz;
            p.clamp();
            instTranspose.store (p.transpose, std::memory_order_relaxed);
            instPitchCents.store (p.pitchCents, std::memory_order_relaxed);
            instTuningHz.store (p.tuningHz, std::memory_order_relaxed);
        }

        PitchStack pitchStack() const noexcept
        {
            PitchStack p;
            p.transpose = instTranspose.load (std::memory_order_relaxed);
            p.pitchCents = instPitchCents.load (std::memory_order_relaxed);
            p.tuningHz = instTuningHz.load (std::memory_order_relaxed);
            return p;
        }

        bool isEmpty() const noexcept { return plugin == nullptr; }

        // Sum of the plugin's reported latency for every channel. 0 when empty
        // or bypassed, so the host's delay compensation stays consistent.
        // Served from a message-thread-refreshed cache: the audio thread never
        // calls into third-party code for this (a plugin override may lock).
        int latencySamples() const;

        // In-place effect processing over a stereo buffer (up to the plugin's
        // channel counts). No-op when empty or bypassed. Audio thread.
        void processEffect (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int numSamples);

        // Instrument processing into `out`, which must be sized to the plugin's
        // total output channels. No-op when empty or bypassed. Audio thread.
        void processInstrument (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, int numSamples);

        std::unique_ptr<juce::XmlElement> stateToXml() const;
        void restoreFromXml (const juce::XmlElement& xml);

    private:
        // Widest bus layout served without allocating on the audio thread.
        // Beyond this a plugin still works (the RT path grows, once), but a
        // debug assertion fires so the layout change gets a prepare() instead.
        static constexpr int kMaxProcessChannels = 16;

        // Bumped if the host-side wrapping of the opaque plugin state blob ever
        // changes shape (e.g. compression, or a field added around it).
        static constexpr int kStateVersion = 1;

        // Fixed for the slot's lifetime -- see the class comment.
        const std::shared_ptr<juce::AudioPluginInstance> plugin;
        const juce::PluginDescription desc;

        juce::String pendingState;   // base64; applied on next prepare. Message thread.
        juce::AudioBuffer<float> scratch;
        std::atomic<bool> bypass { false };
        // Message thread writes (ctor/prepare), audio thread reads.
        std::atomic<int> cachedLatency { 0 };
        double sr = 44100.0;
        int bs = 512;

        void applyPendingState();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginSlot)
    };
}
