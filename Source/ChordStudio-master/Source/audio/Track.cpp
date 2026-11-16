#include <cmath>
#include "Track.h"

#include <limits>

namespace cs
{
    Track::~Track()
    {
        publish (std::make_shared<Chain>());
    }

    std::shared_ptr<const Track::Chain> Track::currentChain() const
    {
        return chain.current();
    }

    void Track::publish (std::shared_ptr<const Chain> next)
    {
        chain.publish (std::move (next));
    }

    void Track::prepare (double sampleRate, int blockSize)
    {
        sr = sampleRate;
        bs = blockSize;
        synth.prepare (sampleRate);

        // Size the working buffers here so the first callback after a device
        // change does not allocate on the audio thread. instrumentBuffer is
        // sized for the widest multi-out layout, not just stereo: instruments
        // with more than one stereo bus used to grow it on their first render,
        // once per channel per block until it settled.
        instrumentBuffer.setSize (kMaxMultiOutChannels, blockSize, false, false, false);
        channelBuffer.setSize (2, blockSize, false, false, false);
        instrumentBuffer.clear();
        channelBuffer.clear();
        sourceBusesValid = false;
        // Re-arm the gain ramp: the next block is applied exactly, and only a
        // subsequent change ramps.
        gainRampPrimed = false;
        // 2 s of latency is the most the graph's delay lines absorb too.
        ducker.prepare (sampleRate, (int) (sampleRate * 2.0));
        duckGains.assign ((size_t) juce::jmax (32, blockSize), 1.0f);
        renderMidi.ensureSize (1024);

        auto c = currentChain();

        if (c != nullptr)
        {
            if (c->instrument != nullptr)
                c->instrument->prepare (sampleRate, blockSize);

            for (int i = 0; i < c->numInserts; ++i)
                if (c->inserts[(size_t) i] != nullptr)
                    c->inserts[(size_t) i]->prepare (sampleRate, blockSize);
        }
    }

    void Track::releaseResources()
    {        auto c = currentChain();

        if (c != nullptr)
        {
            if (c->instrument != nullptr)
                c->instrument->releaseResources();

            for (int i = 0; i < c->numInserts; ++i)
                if (c->inserts[(size_t) i] != nullptr)
                    c->inserts[(size_t) i]->releaseResources();
        }
    }

    void Track::resetForOfflineRender()
    {
        // Drop every note still sounding or queued, and reset the synth's
        // oscillator/envelope state, so this bounce does not inherit phase or a
        // tail from the previous one.
        synth.reset();

        {
            const juce::ScopedLock sl (pendingLock);
            pending.clear();
        }

        transportPendingCount = 0;
        sourceBusesValid = false;
        gainRampPrimed = false;
        lastGainL = 1.0f;
        lastGainR = 1.0f;
    }

    void Track::setInstrument (std::shared_ptr<juce::AudioPluginInstance> instance,
                               const juce::PluginDescription& description,
                               double sampleRate, int blockSize)
    {
        if (playHead != nullptr && instance != nullptr)
            instance->setPlayHead (playHead);

        auto slot = std::make_shared<PluginSlot> (std::move (instance), description,
                                                  sampleRate, blockSize);

        auto next = std::make_shared<Chain>();
        auto c = currentChain();

        if (c != nullptr)
        {
            next->inserts = c->inserts;
            next->numInserts = c->numInserts;
        }

        next->instrument = slot;
        publish (next);
    }

    void Track::clearInstrument()
    {
        auto c = currentChain();

        if (c == nullptr)
            return;

        auto next = std::make_shared<Chain> (*c);
        next->instrument = nullptr;
        publish (next);
    }

    bool Track::addInsert (std::shared_ptr<juce::AudioPluginInstance> instance,
                           const juce::PluginDescription& description,
                           double sampleRate, int blockSize)
    {
        auto c = currentChain();

        if (c != nullptr && c->numInserts >= kMaxInserts)
            return false;

        if (playHead != nullptr && instance != nullptr)
            instance->setPlayHead (playHead);

        auto slot = std::make_shared<PluginSlot> (std::move (instance), description,
                                                  sampleRate, blockSize);

        auto next = c != nullptr ? std::make_shared<Chain> (*c) : std::make_shared<Chain>();
        next->inserts[(size_t) next->numInserts] = slot;
        next->numInserts += 1;
        publish (next);
        return true;
    }

    bool Track::removeInsert (int index)
    {
        auto c = currentChain();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return false;

        auto next = std::make_shared<Chain> (*c);

        for (int i = index; i < next->numInserts - 1; ++i)
            next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];

        next->inserts[(size_t) (next->numInserts - 1)] = nullptr;
        next->numInserts -= 1;
        publish (next);
        return true;
    }

    bool Track::moveInsert (int from, int to)
    {
        auto c = currentChain();

        if (c == nullptr || ! juce::isPositiveAndBelow (from, c->numInserts)
            || ! juce::isPositiveAndBelow (to, c->numInserts))
            return false;

        auto next = std::make_shared<Chain> (*c);
        auto slot = next->inserts[(size_t) from];

        if (from < to)
            for (int i = from; i < to; ++i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];
        else
            for (int i = from; i > to; --i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i - 1)];

        next->inserts[(size_t) to] = slot;
        publish (next);
        return true;
    }

    void Track::setInstrumentBypass (bool bypass)
    {
        if (auto* slot = instrumentSlot())
            slot->setBypass (bypass);
    }

    void Track::setInsertBypass (int index, bool bypass)
    {
        if (auto* slot = insertSlot (index))
            slot->setBypass (bypass);
    }

    PluginSlot* Track::instrumentSlot() const
    {
        auto c = currentChain();
        return c != nullptr ? c->instrument.get() : nullptr;
    }

    PluginSlot* Track::insertSlot (int index) const
    {
        auto c = currentChain();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return nullptr;

        return c->inserts[(size_t) index].get();
    }

    int Track::numInserts() const
    {
        auto c = currentChain();
        return c != nullptr ? c->numInserts : 0;
    }

    int Track::totalLatencySamples() const
    {
        // No shared_ptr copy here: this runs on the audio thread once per
        // block. liveChain() is the block borrow when one is active and the
        // live pointer otherwise.
        const auto* c = liveChain();
        int total = 0;

        if (c == nullptr)
            return 0;

        if (c->instrument != nullptr)
            total += c->instrument->latencySamples();

        for (int i = 0; i < c->numInserts; ++i)
            if (c->inserts[(size_t) i] != nullptr)
                total += c->inserts[(size_t) i]->latencySamples();

        return total;
    }

    int Track::instrumentLatencySamples() const
    {
        const auto* c = liveChain();
        return c != nullptr && c->instrument != nullptr ? c->instrument->latencySamples() : 0;
    }



    int Track::numSourceBuses() const
    {
        return juce::jmax (1, instrumentBuffer.getNumChannels() / 2);
    }

    int Track::renderSourceBuses (juce::MidiBuffer& midi, int numSamples)
    {
        // Contract: prepare() sized instrumentBuffer for this block size (and
        // the widest multi-out layout). With the buffer pre-sized, every
        // setSize below is a shrink in place and cannot allocate on the audio
        // thread; a block larger than prepared is an engine-contract violation.
        jassert (numSamples <= bs);

        const auto* c = liveChain();
        const bool hasInst = c != nullptr && c->instrument != nullptr && ! c->instrument->isEmpty();

        if (hasInst)
        {
            if (! c->instrument->isBypassed())
            {
                // Restore the full multi-out width inside the capacity that
                // prepare() reserved (no allocation): a bypassed or empty block
                // narrows the buffer to stereo, and a multi-out instrument's
                // next block then saw only two channels.
                instrumentBuffer.setSize (kMaxMultiOutChannels, numSamples, false, false, true);
                c->instrument->processInstrument (instrumentBuffer, midi, numSamples);
            }
            else
            {
                instrumentBuffer.setSize (2, numSamples, false, false, true);
                instrumentBuffer.clear();
            }
        }
        else
        {
            instrumentBuffer.setSize (2, numSamples, false, false, true);
            instrumentBuffer.clear();

            for (const auto meta : midi)
            {
                const auto m = meta.getMessage();

                if (m.isNoteOn())            synth.noteOn (m.getNoteNumber(), m.getFloatVelocity());
                else if (m.isNoteOff())      synth.noteOff (m.getNoteNumber());
                else if (m.isAllNotesOff())  synth.allNotesOff();
                else if (m.isPitchWheel())   synth.setPitchBend ((m.getPitchWheelValue() - 8192) / 8192.0f);
                else if (m.isController())
                {
                    const int cc = m.getControllerNumber();

                    if (cc == 1)       synth.setModWheel (m.getControllerValue() / 127.0f);
                    else if (cc == 64) synth.setSustain (m.getControllerValue() >= 64);
                }
                else if (m.isChannelPressure())
                    synth.setAftertouch (m.getChannelPressureValue() / 127.0f);
            }

            synth.render (instrumentBuffer.getArrayOfWritePointers(),
                          instrumentBuffer.getNumChannels(), numSamples);
        }

        sourceBusesValid = true;
        return numSourceBuses();
    }

    int Track::renderSource (int numSamples)
    {
        // Reused rather than constructed per block: MidiBuffer allocates on its
        // first addEvent, so a local one meant a malloc/free for every track
        // that had a note this block.
        renderMidi.clear();

        // Transport events (audio-thread-only) first: same thread as this
        // drain, so no lock, and a note-off farther out than this block is held
        // and counts down.
        if (transportPendingCount > 0)
        {
            int keep = 0;

            for (int i = 0; i < transportPendingCount; ++i)
            {
                auto& event = transportPending[(size_t) i];

                if (event.samplesFromNow < numSamples)
                {
                    renderMidi.addEvent (event.message, event.samplesFromNow);
                    continue;
                }

                event.samplesFromNow -= numSamples;

                if (keep != i)
                    transportPending[(size_t) keep] = std::move (event);

                ++keep;
            }

            transportPendingCount = keep;
        }

        {
            const juce::ScopedTryLock stl (pendingLock);

            if (stl.isLocked())
            {
                // Compact in place. The previous erase-in-a-loop was O(n^2) in
                // the queue length, on the audio thread.
                std::size_t keep = 0;

                for (std::size_t i = 0; i < pending.size(); ++i)
                {
                    auto& event = pending[i];

                    if (event.samplesFromNow < numSamples)
                    {
                        renderMidi.addEvent (event.message, event.samplesFromNow);
                        continue;
                    }

                    event.samplesFromNow -= numSamples;

                    if (keep != i)
                        pending[keep] = std::move (event);

                    ++keep;
                }

                // resize() down never reallocates, so this does not free.
                pending.resize (keep);
            }
        }

        // Apply track + instrument pitch (global is applied by engine via
        // noteOn/noteOff transpose at dispatch; see AudioEngine::noteOnTrack).
        applyPitchToMidi (renderMidi);

        return renderSourceBuses (renderMidi, numSamples);
    }

    void Track::clearBuses()
    {
        // Invalidate without releasing: setSize (0, 0) freed the heap block and
        // the next block reallocated it, once per return channel per callback.
        sourceBusesValid = false;
    }

    bool Track::referToBusBuffer (int busIndex, juce::AudioBuffer<float>& out)
    {
        // A project file can carry any int here; without the lower-bound and
        // overflow guards, `busIndex * 2` went negative and the channel-count
        // test below passed, handing the mixer a wild pointer copied from
        // `channels[-N]` on the audio thread.
        if (busIndex < 0 || busIndex > (std::numeric_limits<int>::max() / 2) - 1)
            return false;

        const int start = busIndex * 2;

        if (! sourceBusesValid
            || instrumentBuffer.getNumChannels() < start + 2
            || instrumentBuffer.getNumSamples() == 0)
            return false;

        float* ptrs[2] = { instrumentBuffer.getWritePointer (start),
                           instrumentBuffer.getWritePointer (start + 1) };
        out.setDataToReferTo (ptrs, 2, instrumentBuffer.getNumSamples());
        return true;
    }

    void Track::processChannel (const juce::AudioBuffer<float>* input,
                                juce::AudioBuffer<float>& out, int numSamples)
    {
        // Contract: prepare() sized both buffers for this block size. Compare
        // with the prepared capacity, not getNumSamples(): the buffers are
        // shrunk in place for a short block (the last block of a bounce), so
        // the next full block used to trip this assert in every Debug run.
        // `out` is shrunk the same way below, so it is not checked here; the
        // engine sizes it to the same prepared capacity.
        jassert (numSamples <= bs);

        channelBuffer.setSize (2, numSamples, false, false, true);
        channelBuffer.clear();

        if (input != nullptr && input->getNumSamples() >= numSamples)
        {
            const int srcCh = juce::jmin (2, input->getNumChannels());

            for (int ch = 0; ch < srcCh; ++ch)
                channelBuffer.copyFrom (ch, 0, *input, ch, 0, numSamples);
        }

        const auto* c = liveChain();

        if (c != nullptr)
        {
            // renderMidi was consumed synchronously by renderSourceBuses above,
            // so it is dead data by now: clear and reuse it instead of
            // constructing a fresh MidiBuffer per track per block.
            renderMidi.clear();

            for (int i = 0; i < c->numInserts; ++i)
                if (c->inserts[(size_t) i] != nullptr)
                    c->inserts[(size_t) i]->processEffect (channelBuffer, renderMidi, numSamples);
        }

        out.setSize (2, numSamples, false, false, true);
        out.clear();

        const float storedGain = gain.load();
        const float storedPan = pan.load();
        // A NaN write (hostile project value, wedged automation) would ramp
        // NaN across the block and permanently poison the mix bus and delay
        // lines. Fall back to silence/centre rather than propagate it.
        const float g = mute.load() ? 0.0f : (std::isfinite (storedGain) ? storedGain : 0.0f);
        const float p = std::isfinite (storedPan) ? juce::jlimit (0.0f, 1.0f, storedPan) : 0.5f;
        const float leftGain  = g * std::cos (p * juce::MathConstants<float>::halfPi);
        const float rightGain = g * std::sin (p * juce::MathConstants<float>::halfPi);

        // Ramp from the previous block's applied gains so a fader/pan move or a
        // mute is click-free. The first block after prepare() takes the target
        // directly (primed), so a static mix renders byte-identically to the
        // un-ramped path and only a change between blocks ramps.
        if (! gainRampPrimed)
        {
            lastGainL = leftGain;
            lastGainR = rightGain;
            gainRampPrimed = true;
        }

        channelBuffer.applyGainRamp (0, 0, numSamples, lastGainL, leftGain);
        channelBuffer.applyGainRamp (1, 0, numSamples, lastGainR, rightGain);
        lastGainL = leftGain;
        lastGainR = rightGain;

        out.addFrom (0, 0, channelBuffer, 0, 0, numSamples);
        out.addFrom (1, 0, channelBuffer, 1, 0, numSamples);
    }

    juce::String Track::instrumentName() const
    {
        auto c = currentChain();
        return c != nullptr && c->instrument != nullptr ? c->instrument->name() : juce::String();
    }

    bool Track::hasInstrument() const
    {
        auto c = currentChain();
        return c != nullptr && c->instrument != nullptr && ! c->instrument->isEmpty();
    }

    juce::AudioProcessor* Track::instrumentProcessor() const
    {
        auto c = currentChain();
        return c != nullptr && c->instrument != nullptr ? c->instrument->processor() : nullptr;
    }

    void Track::postMidi (const juce::MidiMessage& message, int samplesFromNow)
    {
        const juce::ScopedLock sl (pendingLock);
        pending.push_back ({ message, juce::jmax (0, samplesFromNow) });
    }

    void Track::flushPendingMidi()
    {
        const juce::ScopedLock sl (pendingLock);
        pending.clear();
    }

    void Track::transportMidi (const juce::MidiMessage& message, int samplesFromNow)
    {
        if (transportPendingCount >= kTransportCapacity)
            return;   // bounded: drop rather than allocate on the audio thread

        transportPending[(size_t) transportPendingCount++] = { message, juce::jmax (0, samplesFromNow) };
    }

    void Track::transportAllNotesOff()
    {
        transportPendingCount = 0;
        transportMidi (juce::MidiMessage::allNotesOff (1), 0);
    }

    void Track::noteOn (int midiNote, float velocity)
    {
        postMidi (juce::MidiMessage::noteOn (1, midiNote, velocity), 0);
    }

    void Track::noteOff (int midiNote)
    {
        postMidi (juce::MidiMessage::noteOff (1, midiNote), 0);
    }

    void Track::allNotesOff()
    {
        postMidi (juce::MidiMessage::allNotesOff (1), 0);
    }

    void Track::playChord (const std::vector<int>& notes, int bassNote,
                           float velocity, int durationMs)
    {
        std::vector<int> all = notes;

        if (bassNote > 0)
            all.push_back (bassNote);

        const int samples = juce::jmax (1, (int) (sr * (double) durationMs / 1000.0));

        for (int n : all)
        {
            postMidi (juce::MidiMessage::noteOn (1, n, velocity), 0);
            postMidi (juce::MidiMessage::noteOff (1, n), samples);
        }
    }

    void Track::pushSynthUndo (const fm::FMPatch& before, const fm::ModConfig& beforeMod,
                               const std::string& key)
    {
        const double now = juce::Time::getMillisecondCounterHiRes();

        // A continuing edit (same control, < 600 ms) updates the existing step
        // instead of piling up one entry per slider tick.
        const bool coalesce = key == synthUndoKey && ! synthUndo.empty()
                              && now - synthUndoTime < 600.0;

        if (! coalesce)
        {
            synthUndo.push_back ({ before, beforeMod });

            if (synthUndo.size() > 100)
                synthUndo.erase (synthUndo.begin());
        }

        synthUndoKey = key;
        synthUndoTime = now;
        synthRedo.clear();
    }

    bool Track::undoSynth()
    {
        if (synthUndo.empty())
            return false;

        synthRedo.push_back ({ synthPatch(), synthModConfig() });

        const auto snapshot = synthUndo.back();
        synthUndo.pop_back();

        synth.setPatch (snapshot.patch);
        synth.setModConfig (snapshot.mod);
        synthUndoKey.clear();
        return true;
    }

    bool Track::redoSynth()
    {
        if (synthRedo.empty())
            return false;

        synthUndo.push_back ({ synthPatch(), synthModConfig() });

        const auto snapshot = synthRedo.back();
        synthRedo.pop_back();

        synth.setPatch (snapshot.patch);
        synth.setModConfig (snapshot.mod);
        synthUndoKey.clear();
        return true;
    }

    void Track::clearSynthHistory()
    {
        synthUndo.clear();
        synthRedo.clear();
        synthUndoKey.clear();
    }

    DuckSettings Track::duckSettings() const noexcept
    {
        DuckSettings s;
        s.keyChannel = duckKey.load();
        s.keyTrack = duckKeyTrack.load();
        s.depthDb = duckDepthDb.load();
        s.thresholdDb = duckThresholdDb.load();
        s.attackMs = duckAttackMs.load();
        s.releaseMs = duckReleaseMs.load();
        return s;
    }

    void Track::setDuck (const DuckSettings& s) noexcept
    {
        // Parameters first, keys last: the audio thread checks the keys to
        // decide whether to duck at all.
        duckDepthDb = juce::jlimit (0.0f, 24.0f, std::isfinite (s.depthDb) ? s.depthDb : 0.0f);
        duckThresholdDb = juce::jlimit (-90.0f, 0.0f, std::isfinite (s.thresholdDb) ? s.thresholdDb : -30.0f);
        duckAttackMs = juce::jlimit (0.1f, 200.0f, std::isfinite (s.attackMs) ? s.attackMs : 5.0f);
        duckReleaseMs = juce::jlimit (5.0f, 2000.0f, std::isfinite (s.releaseMs) ? s.releaseMs : 100.0f);
        duckKey = s.keyChannel >= 0 && s.keyChannel < 24 ? s.keyChannel : -1;
        duckKeyTrack = s.keyTrack >= 0 && s.keyTrack < 16 ? s.keyTrack : -1;
    }

    void Track::applyDuck (const float* key, juce::AudioBuffer<float>& out, int numSamples,
                           int delaySamples) noexcept
    {
        const auto s = duckSettings();

        if (! s.active() || duckGains.empty())
            return;

        const int chunk = (int) duckGains.size();

        for (int done = 0; done < numSamples; done += chunk)
        {
            const int n = juce::jmin (chunk, numSamples - done);
            ducker.process (key != nullptr ? key + done : nullptr, n, s, delaySamples, duckGains.data());

            for (int ch = 0; ch < out.getNumChannels(); ++ch)
                juce::FloatVectorOperations::multiply (out.getWritePointer (ch, done), duckGains.data(), n);
        }
    }

    void Track::idleDuck (const float* key, int numSamples, int delaySamples) noexcept
    {
        const auto s = duckSettings();

        if (! s.active() || duckGains.empty())
            return;

        const int chunk = (int) duckGains.size();

        for (int done = 0; done < numSamples; done += chunk)
            ducker.process (key != nullptr ? key + done : nullptr, juce::jmin (chunk, numSamples - done), s,
                            delaySamples, duckGains.data());
    }

    void Track::applyPitchToMidi (juce::MidiBuffer& midi) noexcept
    {
        auto trackStack = trackPitchStack();
        auto instStack = instrumentPitchStack();
        // Global is applied by AudioEngine before dispatch; here we apply track+instrument.
        // Total semitone transpose for MIDI note numbers (integer part of cents beyond transpose).
        const int totalTranspose = trackStack.transpose + instStack.transpose;
        const float fineCents = trackStack.pitchCents + instStack.pitchCents
                              + PitchStack::hzToCents (trackStack.tuningHz)
                              + PitchStack::hzToCents (instStack.tuningHz);

        if (totalTranspose == 0 && std::abs (fineCents) < 0.5f)
            return;

        // Split fine cents into whole semitones (for note number) + remainder (pitch-bend).
        int wholeSt = totalTranspose + (int) std::round (fineCents / 100.0f);
        float remCents = fineCents - (wholeSt - totalTranspose) * 100.0f;
        // remCents now in [-100,100]; wholeSt is total semitone shift.
        // If wholeSt == 0, only pitch-bend.
        // Pitch-bend range: JUCE uses 14-bit, +-2 semitones default (0..16383, centre 8192).
        // Map remCents (-100..100) onto +-2 semitones (+-200c) => scale 2x.
        // We only inject bend if remainder non-zero.
        const bool needBend = std::abs (remCents) >= 0.5f;
        int bendValue = 8192;
        if (needBend)
        {
            float bendSt = remCents / 100.0f; // -1..1 semitone
            float norm = bendSt / 2.0f; // -0.5..0.5 of +-2st range
            bendValue = 8192 + (int) std::round (norm * 8192.0f);
            bendValue = std::clamp (bendValue, 0, 16383);
        }

        // Build new buffer: transpose note on/off, pass others through.
        // Use temporary vector-ish rebuild via new MidiBuffer copy to avoid iterator invalidation.
        // Note: this allocates on audio thread if midi non-empty (new MidiBuffer).
        // To stay allocation-free, we transform in a pre-sized scratch if available;
        // fallback: rebuild (still bounded, once per block with pitch active).
        juce::MidiBuffer out;
        out.ensureSize (midi.getNumEvents() + (needBend ? 1 : 0) + 8);

        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            const int t = meta.samplePosition;
            if (m.isNoteOn() || m.isNoteOff())
            {
                int note = m.getNoteNumber() + wholeSt;
                if (note < 0 || note > 127)
                    continue; // drop out-of-range notes (clamped transpose)
                if (m.isNoteOn())
                    out.addEvent (juce::MidiMessage::noteOn (m.getChannel(), note, m.getFloatVelocity()), t);
                else
                    out.addEvent (juce::MidiMessage::noteOff (m.getChannel(), note), t);
            }
            else if (m.isPitchWheel())
            {
                // Existing bend: add our remainder on top, clamped.
                int existing = m.getPitchWheelValue(); // 0..16383
                int combined = std::clamp (existing + (bendValue - 8192), 0, 16383);
                out.addEvent (juce::MidiMessage::pitchWheel (m.getChannel(), combined), t);
            }
            else
            {
                out.addEvent (m, t);
            }
        }

        if (needBend)
        {
            // Check if we already emitted a bend; if not, add one.
            bool hasBend = false;
            for (const auto meta : out)
                if (meta.getMessage().isPitchWheel())
                {
                    hasBend = true;
                    break;
                }
            if (! hasBend)
                out.addEvent (juce::MidiMessage::pitchWheel (1, bendValue), 0);
        }

        midi.clear();
        midi.addEvents (out, 0, -1, 0);
    }
}
