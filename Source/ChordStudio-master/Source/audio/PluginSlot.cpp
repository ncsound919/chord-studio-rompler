#include "PluginSlot.h"

#include <utility>

namespace cs
{
    PluginSlot::PluginSlot() = default;

    PluginSlot::PluginSlot (std::shared_ptr<juce::AudioPluginInstance> instance,
                            const juce::PluginDescription& description,
                            double sampleRate, int blockSize)
        : plugin (std::move (instance)),
          desc (description),
          sr (sampleRate),
          bs (blockSize)
    {
        if (plugin != nullptr)
        {
            plugin->enableAllBuses();
            plugin->prepareToPlay (sampleRate, blockSize);
            cachedLatency = juce::jmax (0, plugin->getLatencySamples());
        }

        // Same pre-size as prepare(): the first block must not allocate.
        const int wide = plugin != nullptr
            ? juce::jmax (2, plugin->getTotalNumInputChannels(),
                          plugin->getTotalNumOutputChannels())
            : 2;

        scratch.setSize (juce::jmin (wide, kMaxProcessChannels),
                         juce::jmax (32, blockSize), false, false, false);
        scratch.clear();
    }

    PluginSlot::~PluginSlot()
    {
        // Runs on whichever thread drops the last reference to this slot. That
        // is always the message thread: RtPublisher parks retired chains and
        // releases them from a message-thread collect(), precisely so a VST3
        // destructor never runs on the audio thread.
        if (plugin != nullptr)
            plugin->releaseResources();
    }

    void PluginSlot::prepare (double sampleRate, int blockSize)
    {
        sr = sampleRate;
        bs = blockSize;

        if (plugin != nullptr)
        {
            plugin->prepareToPlay (sampleRate, blockSize);
            // Latency can change with sample rate / bus layout: refresh the
            // cache here on the message thread, never on the audio thread.
            cachedLatency = juce::jmax (0, plugin->getLatencySamples());
        }

        // Size the scratch buffer up front for the widest bus layout we will
        // serve on the audio thread, so processEffect's setSize is a no-op in
        // steady state instead of a malloc per effect per block.
        const int wide = plugin != nullptr
            ? juce::jmax (2, plugin->getTotalNumInputChannels(),
                          plugin->getTotalNumOutputChannels())
            : 2;

        scratch.setSize (juce::jmin (wide, kMaxProcessChannels),
                         juce::jmax (32, blockSize), false, false, false);
        scratch.clear();

        applyPendingState();
    }

    void PluginSlot::releaseResources()
    {
        if (plugin != nullptr)
            plugin->releaseResources();
    }

    juce::String PluginSlot::name() const
    {
        return plugin != nullptr ? plugin->getName() : juce::String();
    }

    juce::String PluginSlot::identifier() const
    {
        return desc.name.isNotEmpty() ? desc.createIdentifierString() : juce::String();
    }

    bool PluginSlot::isInstrument() const
    {
        return plugin != nullptr && plugin->getTotalNumInputChannels() == 0;
    }

    void PluginSlot::setBypass (bool shouldBypass)
    {
        bypass = shouldBypass;
    }

    bool PluginSlot::isBypassed() const
    {
        return bypass.load();
    }

    int PluginSlot::latencySamples() const
    {
        if (bypass.load() || plugin == nullptr)
            return 0;

        return cachedLatency.load();
    }

    void PluginSlot::processEffect (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int numSamples)
    {
        if (plugin == nullptr || bypass.load() || numSamples <= 0)
            return;

        auto* active = plugin.get();
        const int totalIn = active->getTotalNumInputChannels();
        const int totalOut = active->getTotalNumOutputChannels();
        const int chans = juce::jmax (2, totalIn, totalOut);

        // Contract: prepare() sized scratch for this layout and block size. A
        // request beyond that capacity means a bus/layout (or block-size)
        // change arrived without a prepare(). Following it would allocate on
        // the audio thread, so skip the slot for this block instead -- an
        // audible bypass beats an unbounded malloc under a hard deadline. The
        // message thread's next prepare() resizes scratch and the slot returns.
        if (chans > scratch.getNumChannels() || numSamples > scratch.getNumSamples())
        {
            jassertfalse;
            return;
        }

        scratch.setSize (chans, numSamples, false, false, true);
        scratch.clear();

        const int copyIn = juce::jmin (chans, buffer.getNumChannels());

        for (int ch = 0; ch < copyIn; ++ch)
            scratch.copyFrom (ch, 0, buffer, ch, 0, numSamples);

        active->processBlock (scratch, midi);

        const int outChans = totalOut > 0 ? totalOut : buffer.getNumChannels();
        const int copyOut = juce::jmin (buffer.getNumChannels(), outChans);

        for (int ch = 0; ch < copyOut; ++ch)
            buffer.copyFrom (ch, 0, scratch, ch, 0, numSamples);
    }

    void PluginSlot::processInstrument (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi, int numSamples)
    {
        if (plugin == nullptr || bypass.load() || numSamples <= 0)
            return;

        auto* active = plugin.get();
        const int outCh = juce::jmax (1, active->getTotalNumOutputChannels());

        // `out` is the track's instrument buffer, pre-sized for the widest
        // multi-out layout in Track::prepare -- see the note there. As in
        // processEffect, a request beyond that capacity would allocate on the
        // audio thread, so bypass for the block rather than grow.
        if (outCh > out.getNumChannels() || numSamples > out.getNumSamples())
        {
            jassertfalse;
            // No instrument output this block: silence rather than render the
            // track's stale previous-block buffer as this block's source.
            out.clear();
            return;
        }

        out.setSize (outCh, numSamples, false, false, true);
        out.clear();
        active->processBlock (out, midi);
    }

    std::unique_ptr<juce::XmlElement> PluginSlot::stateToXml() const
    {
        auto xml = std::make_unique<juce::XmlElement> ("slot");
        xml->setAttribute ("id", identifier());
        xml->setAttribute ("name", name());
        xml->setAttribute ("bypass", isBypassed());
        auto p = pitchStack();
        xml->setAttribute ("instTranspose", p.transpose);
        xml->setAttribute ("instPitchCents", (double) p.pitchCents);
        xml->setAttribute ("instTuningHz", (double) p.tuningHz);
        // The plugin's own state blob is opaque and has no version of its own.
        // Stamp the host-side envelope so a newer build that changes how the
        // blob is wrapped can be rejected instead of fed to an older plugin.
        xml->setAttribute ("stateVersion", kStateVersion);

        if (plugin != nullptr)
        {
            juce::MemoryBlock block;
            plugin->getStateInformation (block);

            if (block.getSize() > 0)
                xml->setAttribute ("state", block.toBase64Encoding());
        }

        return xml;
    }

    void PluginSlot::restoreFromXml (const juce::XmlElement& xml)
    {
        setBypass (xml.getBoolAttribute ("bypass", false));
        // Instrument pitch is a host-side envelope field (v3 project).
        // Absent = defaults (0/0/440). Clamped via setPitch.
        if (xml.hasAttribute ("instTranspose") || xml.hasAttribute ("instPitchCents")
            || xml.hasAttribute ("instTuningHz"))
            setPitch ((int) xml.getIntAttribute ("instTranspose", 0),
                      (float) xml.getDoubleAttribute ("instPitchCents", 0.0),
                      (float) xml.getDoubleAttribute ("instTuningHz", 440.0));
        // Track-scope pitch lives on <track>, not <slot>; instrument scope
        // is also mirrored here for standalone slot XML (tests).

        // Absent means v1 (the only shape before this attribute existed). A
        // newer envelope is not understood: leave the slot empty rather than
        // hand an unknown wrapping to the plugin. The host reports the load as
        // incomplete; a migration belongs here when a v2 envelope ships.
        const int stateVersion = xml.getIntAttribute ("stateVersion", 1);

        if (stateVersion > kStateVersion)
            return;

        const auto state = xml.getStringAttribute ("state");

        if (state.isNotEmpty())
            pendingState = state;

        applyPendingState();
    }

    void PluginSlot::applyPendingState()
    {
        if (pendingState.isEmpty() || plugin == nullptr)
            return;

        const auto state = std::exchange (pendingState, juce::String());

        juce::MemoryBlock block;

        if (block.fromBase64Encoding (state))
            plugin->setStateInformation (block.getData(), (int) block.getSize());
    }
}
