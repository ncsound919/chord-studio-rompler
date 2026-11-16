#include "AudioEngine.h"
#include "music/Timeline.h"
#include "Loudness.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace cs
{
    AudioEngine::AudioEngine()
    {
        juce::addDefaultFormatsToManager (formats);

        for (int i = 0; i < kNumTracks; ++i)
        {
            tracks[(size_t) i].name = "Channel " + juce::String (i + 1);
            tracks[(size_t) i].sourceChannel = -1;
            tracks[(size_t) i].sourceBus = 0;
            tracks[(size_t) i].outputBus = -1;
        }

        // Attach the render clock before anything can be published, so every
        // retired chain is reclaimed against the same timeline.
        masterChain.attach (renderClock);
        transportSequence.attach (renderClock);
        audioClipSet.attach (renderClock);

        for (auto& t : tracks)
        {
            t.attachRenderClock (renderClock);
            t.attachPlayHead (&transportPlayHead);
        }

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            submixGain[(size_t) s] = 1.0f;
            submixPan[(size_t) s] = 0.5f;
            submixChains[(size_t) s].attach (renderClock);
            publishSubmix (s, std::make_shared<InsertChain>());
        }

        publishMaster (std::make_shared<InsertChain>());

        // Headless tools (scanner, probe, tests) have no message loop; there the
        // clock never reports "rendering", so retired chains are freed eagerly
        // by publish() itself and no timer is needed.
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            chainCollector.startTimer (500);
    }

    AudioEngine::~AudioEngine()
    {
        chainCollector.stopTimer();
        engineAlive->store (false);

        // The streamer's thread reads transport state through the want
        // provider: stop it before those members go.
        clipStreamer.stopStreaming();
        clipStreamer.setWantProvider (nullptr);
        stretchCache.setOnRendered (nullptr);
        onAudioTake = nullptr;   // the owner is being torn down
        recWriterLive.store (nullptr);
        stop();
        recWriter.reset();
        recDiskThread.stopThread (2000);

        if (peakPool != nullptr)
            peakPool->removeAllJobs (true, 5000);

        // Nothing can be rendering any more: release every parked chain here
        // rather than leaking it with the engine.
        renderClock.setRendering (false);
        collectRetiredChains();
    }

    void AudioEngine::initialisePluginHost (juce::PropertiesFile* properties)
    {
        pluginHost = std::make_unique<PluginHost> (formats, properties);
        pluginHost->restore ("pluginCatalog");
    }

    void AudioEngine::start()
    {
        const juce::String error = deviceManager.initialiseWithDefaultDevices (0, 2);

        if (error.isNotEmpty())
            juce::Logger::writeToLog ("Audio device error: " + error);

        deviceManager.addAudioCallback (this);

        for (const auto& input : juce::MidiInput::getAvailableDevices())
            deviceManager.setMidiInputDeviceEnabled (input.identifier, true);

        deviceManager.addMidiInputDeviceCallback ({}, this);
    }

    bool AudioEngine::setAudioInputEnabled (bool enabled, juce::String& error)
    {
        auto setup = deviceManager.getAudioDeviceSetup();

        if (enabled && setup.inputDeviceName.isEmpty())
        {
            auto* type = deviceManager.getCurrentDeviceTypeObject();
            const auto names = type != nullptr ? type->getDeviceNames (true) : juce::StringArray();

            if (names.isEmpty())
            {
                error = "No audio input device found";
                return false;
            }

            setup.inputDeviceName = names[juce::jmax (0, type->getDefaultDeviceIndex (true))];
        }

        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();

        if (enabled)
            setup.inputChannels.setRange (0, 2, true);

        error = deviceManager.setAudioDeviceSetup (setup, true);

        if (error.isNotEmpty())
            return false;

        if (enabled && ! audioInputEnabled())
        {
            error = "The audio input did not open";
            return false;
        }

        return true;
    }

    bool AudioEngine::audioInputEnabled() const
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        return device != nullptr && device->getActiveInputChannels().countNumberOfSetBits() > 0;
    }

    juce::StringArray AudioEngine::inputSourceNames() const
    {
        juce::StringArray names;
        auto* device = deviceManager.getCurrentAudioDevice();
        const int active = device != nullptr ? device->getActiveInputChannels().getHighestBit() + 1 : 0;

        for (int c = 0; c < active; c += 2)
            names.add (c + 1 < active ? "In " + juce::String (c + 1) + "-" + juce::String (c + 2)
                                      : "In " + juce::String (c + 1));

        names.add ("Resample");
        return names;
    }

    void AudioEngine::stop()
    {
        deviceManager.removeMidiInputDeviceCallback ({}, this);
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();

        for (auto& t : tracks)
            t.clearInstrument();
    }

    void AudioEngine::loadInstrumentAsync (int trackIndex, const juce::String& pluginID,
                                           std::function<void (juce::String)> done)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks) || pluginHost == nullptr)
        {
            if (done) done ("Invalid track or plugin host");
            return;
        }

        pluginHost->instantiateAsync (pluginID, currentSampleRate.load(), currentBlockSize.load(),
            [this, trackIndex, done] (std::shared_ptr<juce::AudioPluginInstance> instance,
                                      juce::PluginDescription desc, juce::String error)
            {
                if (instance == nullptr)
                {
                    if (done) done (error.isNotEmpty() ? error : "Instantiation failed");
                    return;
                }

                tracks[(size_t) trackIndex].setInstrument (std::move (instance), desc,
                                                           currentSampleRate.load(),
                                                           currentBlockSize.load());
                if (done) done ({});
            });
    }

    juce::String AudioEngine::addTrackInsertInstance (int trackIndex,
                                                       std::shared_ptr<juce::AudioPluginInstance> instance,
                                                       const juce::PluginDescription& description)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return "track index out of range";

        if (instance == nullptr)
            return "no plugin instance";

        auto& t = tracks[(size_t) trackIndex];

        if (t.numInserts() >= Track::kMaxInserts)
            return "track insert chain is full";

        t.addInsert (std::move (instance), description,
                     currentSampleRate.load(), currentBlockSize.load());
        return {};
    }

    void AudioEngine::addInsertAsync (int trackIndex, const juce::String& pluginID,
                                      std::function<void (juce::String)> done)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks) || pluginHost == nullptr)
        {
            if (done) done ("Invalid track or plugin host");
            return;
        }

        pluginHost->instantiateAsync (pluginID, currentSampleRate.load(), currentBlockSize.load(),
            [this, trackIndex, done] (std::shared_ptr<juce::AudioPluginInstance> instance,
                                      juce::PluginDescription desc, juce::String error)
            {
                if (instance == nullptr)
                {
                    if (done) done (error.isNotEmpty() ? error : "Instantiation failed");
                    return;
                }

                if (! tracks[(size_t) trackIndex].addInsert (std::move (instance), desc,
                                                              currentSampleRate.load(),
                                                              currentBlockSize.load()))
                {
                    if (done) done ("Track " + juce::String (trackIndex + 1)
                                          + " already has " + juce::String (Track::kMaxInserts)
                                          + " inserts; remove one first");
                    return;
                }

                if (done) done ({});
            });
    }

    void AudioEngine::addMasterInsertAsync (const juce::String& pluginID,
                                            std::function<void (juce::String)> done)
    {
        if (pluginHost == nullptr)
        {
            if (done) done ("Plugin host unavailable");
            return;
        }

        pluginHost->instantiateAsync (pluginID, currentSampleRate.load(), currentBlockSize.load(),
            [this, done] (std::shared_ptr<juce::AudioPluginInstance> instance,
                          juce::PluginDescription desc, juce::String error)
            {
                if (instance == nullptr)
                {
                    if (done) done (error.isNotEmpty() ? error : "Instantiation failed");
                    return;
                }

                auto slot = std::make_shared<PluginSlot> (std::move (instance), desc,
                                                          currentSampleRate.load(),
                                                          currentBlockSize.load());

                auto c = currentMaster();
                auto next = std::make_shared<InsertChain>();

                if (c != nullptr)
                {
                    next->inserts = c->inserts;
                    next->numInserts = c->numInserts;
                }

                if (next->numInserts < kMaxChainInserts)
                {
                    next->inserts[(size_t) next->numInserts] = slot;
                    next->numInserts += 1;
                    publishMaster (next);

                    if (done) done ({});
                }
                else
                {
                    // Reporting success here previously left the caller opening
                    // the editor for the *previous* insert and silently dropping
                    // the plugin that had just been instantiated.
                    if (done) done ("Master chain is full (" + juce::String (kMaxChainInserts)
                                        + " inserts); remove one first");
                }
            });
    }

    juce::String AudioEngine::loadPluginFromFile (int trackIndex, const juce::File& file)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return "Invalid track index";

        const auto path = file.getFullPathName();

        try
        {
            for (auto* format : formats.getFormats())
            {
                if (! format->fileMightContainThisPluginType (path))
                    continue;

                juce::OwnedArray<juce::PluginDescription> types;
                format->findAllTypesForFile (types, path);

                if (types.isEmpty())
                    continue;

                juce::String error;
                auto instance = formats.createPluginInstance (*types[0],
                                                              currentSampleRate.load(),
                                                              currentBlockSize.load(),
                                                              error);

                if (instance == nullptr)
                    return error.isNotEmpty() ? error : juce::String ("Could not instantiate plugin");

                tracks[(size_t) trackIndex].setInstrument (std::shared_ptr<juce::AudioPluginInstance> (std::move (instance)),
                                                           *types[0],
                                                           currentSampleRate.load(),
                                                           currentBlockSize.load());
                return {};
            }
        }
        catch (const std::exception& e)
        {
            return "Plugin threw during load: " + juce::String (e.what());
        }
        catch (...)
        {
            return "Plugin threw during load";
        }

        return "Not a recognised VST3 plugin file";
    }

    void AudioEngine::loadPluginFromFileAsync (int trackIndex, const juce::File& file,
                                               std::function<void (juce::String)> done)
    {
        auto alive = engineAlive;
        auto report = [alive, done] (juce::String error)
        {
            // Hop to the message thread so callers get the same contract as every
            // other *Async method, and so a completion can safely touch the UI.
            juce::MessageManager::callAsync ([alive, done, error = std::move (error)]() mutable
            {
                if (alive->load() && done)
                    done (error);

                done = nullptr;
            });
        };

        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
        {
            report ("Invalid track index");
            return;
        }

        if (pluginPool == nullptr)
            pluginPool = std::make_unique<juce::ThreadPool> (2);

        const auto path = file.getFullPathName();
        const auto sampleRate = currentSampleRate.load();
        const auto blockSize = currentBlockSize.load();

        // Everything expensive happens here, off the message thread:
        // fileMightContainThisPluginType() + findAllTypesForFile() load the
        // module and enumerate its classes, and createPluginInstance() runs
        // IComponent::initialize + activate. Both are third-party code we
        // cannot bound, so they must not run where they freeze the WebView.
        pluginPool->addJob ([this, alive = engineAlive, trackIndex, path, sampleRate,
                             blockSize, report]
        {
            if (! alive->load())
                return;

            juce::PluginDescription description;

            try
            {
                bool foundAnyFormat = false;

                for (auto* format : formats.getFormats())
                {
                    if (format == nullptr
                        || ! format->fileMightContainThisPluginType (path))
                        continue;

                    foundAnyFormat = true;

                    juce::OwnedArray<juce::PluginDescription> types;
                    format->findAllTypesForFile (types, path);

                    if (types.isEmpty())
                        continue;

                    // OwnedArray::operator[] yields a pointer, hence the deref --
                    // same as the sync path's createPluginInstance (*types[0], ...).
                    description = *types[0];
                    break;
                }

                if (description.name.isEmpty())
                {
                    report (foundAnyFormat ? juce::String()
                                           : juce::String ("Not a recognised VST3 plugin file"));
                    return;
                }

                juce::String error;
                auto instance = formats.createPluginInstance (description, sampleRate,
                                                              blockSize, error);

                if (instance == nullptr)
                {
                    report (error.isNotEmpty() ? error
                                               : juce::String ("Could not instantiate plugin"));
                    return;
                }

                // setInstrument() publishes the chain, so it has to be the
                // message thread. PluginSlot's prepareToPlay() is still called
                // there -- see the note on loadPluginFromFileAsync in the header
                // -- but the module load that dominated it is already done.
                juce::MessageManager::callAsync ([this, alive, trackIndex, sampleRate, blockSize,
                                                  instance = std::move (instance),
                                                  description = std::move (description),
                                                  report]() mutable
                {
                    if (! alive->load())
                        return;

                    tracks[(size_t) trackIndex].setInstrument (std::move (instance),
                                                               description,
                                                               sampleRate, blockSize);
                    report ({});
                });
            }
            catch (const std::exception& e)
            {
                report ("Plugin threw during load: " + juce::String (e.what()));
            }
            catch (...)
            {
                report ("Plugin threw during load");
            }
        });
    }

    void AudioEngine::clearTrack (int trackIndex)
    {
        if (juce::isPositiveAndBelow (trackIndex, kNumTracks))
        {
            tracks[(size_t) trackIndex].clearInstrument();

            while (tracks[(size_t) trackIndex].numInserts() > 0)
                tracks[(size_t) trackIndex].removeInsert (0);
        }
    }

    bool AudioEngine::removeInsert (int trackIndex, int index)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return false;

        return tracks[(size_t) trackIndex].removeInsert (index);
    }

    bool AudioEngine::moveInsert (int trackIndex, int from, int to)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return false;

        return tracks[(size_t) trackIndex].moveInsert (from, to);
    }

    bool AudioEngine::removeMasterInsert (int index)
    {
        auto c = currentMaster();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return false;

        auto next = std::make_shared<InsertChain> (*c);

        for (int i = index; i < next->numInserts - 1; ++i)
            next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];

        next->inserts[(size_t) (next->numInserts - 1)] = nullptr;
        next->numInserts -= 1;
        publishMaster (next);
        return true;
    }

    bool AudioEngine::moveMasterInsert (int from, int to)
    {
        auto c = currentMaster();

        if (c == nullptr || ! juce::isPositiveAndBelow (from, c->numInserts)
            || ! juce::isPositiveAndBelow (to, c->numInserts))
            return false;

        auto next = std::make_shared<InsertChain> (*c);
        auto slot = next->inserts[(size_t) from];

        if (from < to)
            for (int i = from; i < to; ++i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];
        else
            for (int i = from; i > to; --i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i - 1)];

        next->inserts[(size_t) to] = slot;
        publishMaster (next);
        return true;
    }

    bool AudioEngine::setMasterInsertBypass (int index, bool bypass)
    {
        auto c = currentMaster();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts)
            || c->inserts[(size_t) index] == nullptr)
            return false;

        c->inserts[(size_t) index]->setBypass (bypass);
        return true;
    }

    bool AudioEngine::addMasterInsertForTest (std::shared_ptr<juce::AudioPluginInstance> instance,
                                              const juce::PluginDescription& description)
    {
        if (instance == nullptr)
            return false;

        const juce::ScopedLock graphLock (renderLock);

        auto slot = std::make_shared<PluginSlot> (std::move (instance), description,
                                                  currentSampleRate.load(), currentBlockSize.load());

        auto next = std::make_shared<InsertChain>();
        auto c = currentMaster();

        if (c != nullptr)
        {
            next->inserts = c->inserts;
            next->numInserts = c->numInserts;
        }

        if (next->numInserts >= kMaxChainInserts)
            return false;

        next->inserts[(size_t) next->numInserts] = std::move (slot);
        next->numInserts += 1;
        publishMaster (std::move (next));
        return true;
    }

    juce::AudioProcessor* AudioEngine::trackProcessor (int trackIndex) const
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return nullptr;

        return tracks[(size_t) trackIndex].instrumentProcessor();
    }

    juce::AudioProcessor* AudioEngine::insertProcessor (int trackIndex, int index) const
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return nullptr;

        auto* slot = tracks[(size_t) trackIndex].insertSlot (index);
        return slot != nullptr ? slot->processor() : nullptr;
    }

    juce::AudioProcessor* AudioEngine::masterInsertProcessor (int index) const
    {
        auto c = currentMaster();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return nullptr;

        return c->inserts[(size_t) index] != nullptr ? c->inserts[(size_t) index]->processor() : nullptr;
    }

    PluginSlot* AudioEngine::masterInsertSlot (int index) const
    {
        auto c = currentMaster();

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return nullptr;

        return c->inserts[(size_t) index].get();
    }

    int AudioEngine::numMasterInserts() const
    {
        auto c = currentMaster();
        return c != nullptr ? c->numInserts : 0;
    }

    std::shared_ptr<const AudioEngine::InsertChain> AudioEngine::currentMaster() const
    {
        return masterChain.current();
    }

    void AudioEngine::publishMaster (std::shared_ptr<const InsertChain> next)
    {
        masterChain.publish (std::move (next));
    }

    void AudioEngine::processMaster (juce::AudioBuffer<float>& mix, int numSamples)
    {
        const auto* c = masterForRead();

        if (c == nullptr)
            return;

        // Cleared per chain per block: an insert that emits MIDI (arpeggiator,
        // chord generator) must not replay its events on the next block.
        emptyMidi.clear();

        for (int i = 0; i < c->numInserts; ++i)
            if (c->inserts[(size_t) i] != nullptr)
                c->inserts[(size_t) i]->processEffect (mix, emptyMidi, numSamples);
    }

    //==========================================================================
    // Submix group buses
    //==========================================================================
    std::shared_ptr<const AudioEngine::InsertChain> AudioEngine::currentSubmix (int submix) const
    {
        if (! juce::isPositiveAndBelow (submix, kNumSubmixes))
            return {};

        return submixChains[(size_t) submix].current();
    }

    const AudioEngine::InsertChain* AudioEngine::liveSubmix (int submix) const noexcept
    {
        if (! juce::isPositiveAndBelow (submix, kNumSubmixes))
            return nullptr;

        return submixChains[(size_t) submix].live();
    }

    void AudioEngine::publishSubmix (int submix, std::shared_ptr<const InsertChain> next)
    {
        if (juce::isPositiveAndBelow (submix, kNumSubmixes))
            submixChains[(size_t) submix].publish (std::move (next));
    }

    void AudioEngine::prepareGraphBuffers (int blockSize)
    {
        // Every buffer the render touches, sized up front. These all used
        // setSize (..., avoidReallocating = true) lazily, which meant the first
        // callback after a device change allocated nine buffers on the audio
        // thread.
        const int n = juce::jmax (32, blockSize);
        graphBlockCapacity = n;

        mixBuffer.setSize (2, n, false, false, false);
        mixBuffer.clear();

        for (auto& b : channelOutBuffers)
        {
            b.setSize (2, n, false, false, false);
            b.clear();
        }

        for (auto& b : submixBuffers)
        {
            b.setSize (2, n, false, false, false);
            b.clear();
        }

        drumBuffer.setSize (2, n, false, false, false);
        drumBuffer.clear();

        for (auto& b : drumSendBuffers)
        {
            b.setSize (2, n, false, false, false);
            b.clear();
        }

        for (auto& b : drumRouteBuffers)
        {
            b.setSize (2, n, false, false, false);
            b.clear();
        }

        duckKeys.setSize (kDrumChannelCount, n, false, false, false);
        duckKeys.clear();

        trackKeys.setSize (kNumTracks, n, false, false, false);
        trackKeys.clear();

        for (auto& b : clipBuffers)
        {
            b.setSize (2, n, false, false, false);
            b.clear();
        }

        clipMixScratch.setSize (2, n, false, false, false);
        clipMixScratch.clear();

        recScratch.setSize (1, n, false, false, false);
        recScratch.clear();
    }

    void AudioEngine::collectRetiredChains()
    {
        masterChain.collect();
        transportSequence.collect();
        audioClipSet.collect();
        finishAudioTakeIfReady();

        for (auto& c : submixChains)
            c.collect();

        for (auto& t : tracks)
            t.collectRetiredChains();

        drumEngine.collectRetiredSnapshots();
    }

    int AudioEngine::submixInsertLatency (int submix) const
    {
        const auto* c = submixForRead (submix);

        if (c == nullptr)
            return 0;

        int total = 0;

        for (int i = 0; i < c->numInserts; ++i)
            if (c->inserts[(size_t) i] != nullptr)
                total += c->inserts[(size_t) i]->latencySamples();

        return total;
    }

    void AudioEngine::processSubmix (int submix, juce::AudioBuffer<float>& buffer, int numSamples)
    {
        const auto* c = submixForRead (submix);

        if (c != nullptr)
        {
            // Cleared per chain per block (see processMaster).
            emptyMidi.clear();

            for (int i = 0; i < c->numInserts; ++i)
                if (c->inserts[(size_t) i] != nullptr)
                    c->inserts[(size_t) i]->processEffect (buffer, emptyMidi, numSamples);
        }

        // A hostile or corrupt project must not poison the whole mix (and the
        // delay lines) with a NaN/Inf: jlimit passes NaN straight through, so
        // guard explicitly. A non-finite gain silences the bus; a non-finite
        // pan centres it. The track path guards its own state the same way.
        const float rawGain = submixGain[(size_t) submix].load();
        const float rawPan = submixPan[(size_t) submix].load();
        const float g = std::isfinite (rawGain) ? rawGain : 0.0f;
        const float p = std::isfinite (rawPan) ? juce::jlimit (0.0f, 1.0f, rawPan) : 0.5f;
        const float targetL = g * std::cos (p * juce::MathConstants<float>::halfPi);
        const float targetR = g * std::sin (p * juce::MathConstants<float>::halfPi);
        const size_t si = (size_t) submix;

        // Ramped like the track faders: a submix fader/pan move (or an Automix
        // pass) is a zipper if applied as a step at the block boundary.
        if (! submixRampPrimed[si])
        {
            submixRampL[si] = targetL;
            submixRampR[si] = targetR;
            submixRampPrimed[si] = true;
        }

        buffer.applyGainRamp (0, 0, numSamples, submixRampL[si], targetL);
        buffer.applyGainRamp (1, 0, numSamples, submixRampR[si], targetR);
        submixRampL[si] = targetL;
        submixRampR[si] = targetR;
    }

    bool AudioEngine::addSubmixInsertAsync (int submix, const juce::String& pluginID,
                                            std::function<void (juce::String)> done)
    {
        if (! juce::isPositiveAndBelow (submix, kNumSubmixes) || pluginHost == nullptr)
        {
            if (done) done ("Invalid submix or plugin host");
            return false;
        }

        pluginHost->instantiateAsync (pluginID, currentSampleRate.load(), currentBlockSize.load(),
            [this, submix, done] (std::shared_ptr<juce::AudioPluginInstance> instance,
                                  juce::PluginDescription desc, juce::String error)
            {
                if (instance == nullptr)
                {
                    if (done) done (error.isNotEmpty() ? error : "Instantiation failed");
                    return;
                }

                auto slot = std::make_shared<PluginSlot> (std::move (instance), desc,
                                                          currentSampleRate.load(),
                                                          currentBlockSize.load());

                auto c = currentSubmix (submix);
                auto next = std::make_shared<InsertChain>();

                if (c != nullptr)
                {
                    next->inserts = c->inserts;
                    next->numInserts = c->numInserts;
                }

                if (next->numInserts < kMaxChainInserts)
                {
                    next->inserts[(size_t) next->numInserts] = slot;
                    next->numInserts += 1;
                    publishSubmix (submix, next);

                    if (done) done ({});
                }
                else
                {
                    if (done) done ("Submix chain is full (" + juce::String (kMaxChainInserts)
                                        + " inserts); remove one first");
                }
            });
        return true;
    }

    bool AudioEngine::removeSubmixInsert (int submix, int index)
    {
        auto c = currentSubmix (submix);

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return false;

        auto next = std::make_shared<InsertChain> (*c);

        for (int i = index; i < next->numInserts - 1; ++i)
            next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];

        next->inserts[(size_t) (next->numInserts - 1)] = nullptr;
        next->numInserts -= 1;
        publishSubmix (submix, next);
        return true;
    }

    bool AudioEngine::moveSubmixInsert (int submix, int from, int to)
    {
        auto c = currentSubmix (submix);

        if (c == nullptr || ! juce::isPositiveAndBelow (from, c->numInserts)
            || ! juce::isPositiveAndBelow (to, c->numInserts))
            return false;

        auto next = std::make_shared<InsertChain> (*c);
        auto slot = next->inserts[(size_t) from];

        if (from < to)
            for (int i = from; i < to; ++i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i + 1)];
        else
            for (int i = from; i > to; --i)
                next->inserts[(size_t) i] = next->inserts[(size_t) (i - 1)];

        next->inserts[(size_t) to] = slot;
        publishSubmix (submix, next);
        return true;
    }

    bool AudioEngine::setSubmixInsertBypass (int submix, int index, bool bypass)
    {
        auto c = currentSubmix (submix);

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts)
            || c->inserts[(size_t) index] == nullptr)
            return false;

        c->inserts[(size_t) index]->setBypass (bypass);
        return true;
    }

    bool AudioEngine::addSubmixInsertForTest (int submix,
                                              std::shared_ptr<juce::AudioPluginInstance> instance,
                                              const juce::PluginDescription& description)
    {
        if (instance == nullptr || ! juce::isPositiveAndBelow (submix, kNumSubmixes))
            return false;

        const juce::ScopedLock graphLock (renderLock);

        auto slot = std::make_shared<PluginSlot> (std::move (instance), description,
                                                  currentSampleRate.load(), currentBlockSize.load());

        auto next = std::make_shared<InsertChain>();
        auto c = currentSubmix (submix);

        if (c != nullptr)
        {
            next->inserts = c->inserts;
            next->numInserts = c->numInserts;
        }

        if (next->numInserts >= kMaxChainInserts)
            return false;

        next->inserts[(size_t) next->numInserts] = std::move (slot);
        next->numInserts += 1;
        publishSubmix (submix, std::move (next));
        return true;
    }

    PluginSlot* AudioEngine::submixInsertSlot (int submix, int index) const
    {
        auto c = currentSubmix (submix);

        if (c == nullptr || ! juce::isPositiveAndBelow (index, c->numInserts))
            return nullptr;

        return c->inserts[(size_t) index].get();
    }

    int AudioEngine::numSubmixInserts (int submix) const
    {
        auto c = currentSubmix (submix);
        return c != nullptr ? c->numInserts : 0;
    }

    juce::AudioProcessor* AudioEngine::submixInsertProcessor (int submix, int index) const
    {
        auto* slot = submixInsertSlot (submix, index);
        return slot != nullptr ? slot->processor() : nullptr;
    }

    void AudioEngine::setChannelRouting (int trackIndex, int sourceChannel, int sourceBus, int outputBus)
    {
        if (! juce::isPositiveAndBelow (trackIndex, kNumTracks))
            return;

        auto& t = tracks[(size_t) trackIndex];

        // Prevent a channel sourcing itself as a return (would double its own output).
        t.sourceChannel = (sourceChannel >= 0 && sourceChannel < kNumTracks
                           && sourceChannel != trackIndex) ? sourceChannel : -1;
        t.sourceBus = juce::jmax (0, sourceBus);
        t.outputBus = (outputBus >= 0 && outputBus < kNumSubmixes) ? outputBus : -1;
    }

    void AudioEngine::StereoDelay::prepare (int maxSamples)
    {
        buffer.setSize (2, juce::jmax (1, maxSamples));
        buffer.clear();
        writePos = 0;
    }

    void AudioEngine::StereoDelay::reset()
    {
        buffer.clear();
        writePos = 0;
    }

    void AudioEngine::StereoDelay::process (juce::AudioBuffer<float>& inOut, int numSamples, int delaySamples)
    {
        const int size = buffer.getNumSamples();

        if (size <= 1 || numSamples <= 0)
            return;

        delaySamples = juce::jlimit (0, size - 1, delaySamples);

        if (delaySamples == 0)
            return;

        for (int i = 0; i < numSamples; ++i)
        {
            const int w = (writePos + i) % size;
            const int r = (writePos + i - delaySamples + size) % size;

            for (int ch = 0; ch < 2; ++ch)
            {
                const float in = inOut.getSample (ch, i);
                inOut.setSample (ch, i, buffer.getSample (ch, r));
                buffer.setSample (ch, w, in);
            }
        }

        writePos = (writePos + numSamples) % size;
    }

    void AudioEngine::prepareOffline (double sampleRate, int blockSize)
    {
        // Reallocates every graph buffer and calls prepareToPlay on the hosted
        // plugins, so it must not overlap a live render.
        const juce::ScopedLock graphLock (renderLock);

        currentSampleRate = sampleRate;
        currentBlockSize = blockSize;

        for (auto& d : delays)
            d.prepare ((int) (sampleRate * 2.0));

        for (auto& d : submixDelays)
            d.prepare ((int) (sampleRate * 2.0));

        drumDelay.prepare ((int) (sampleRate * 2.0));

        for (auto& d : drumSendDelays)
            d.prepare ((int) (sampleRate * 2.0));

        // Without this the route delays keep empty ring buffers and their
        // process() early-returns: routed audio would pass undelayed and
        // misalign with track content on submixes that have input latency.
        for (auto& d : drumRouteDelays)
            d.prepare ((int) (sampleRate * 2.0));

        for (auto& t : tracks)
            t.prepare (sampleRate, blockSize);

        drumEngine.prepare (sampleRate, blockSize);

        // A fresh device starts with the transport parked at the song start.
        transportPlayingFlag = false;
        transportBeatAtomic = 0.0;
        transportBeatLocal = 0.0;
        transportPlayPending = false;
        transportStopPending = false;
        transportLocatePending = false;
        transportSongEnded = false;
        transportLastGen = 0;
        transportNextEvent = 0;

        transportRecordingFlag = false;
        transportBlockStartMs = 0.0;
        transportBlockStartBeat = 0.0;
        activeRecordNotes.fill ({});
        recordFifo.reset();
        click.active = false;
        clickCount = 0;
        countInRunningFlag = false;
        countInDrumStartPending = false;
        prepareGraphBuffers (blockSize);

        auto m = currentMaster();

        if (m != nullptr)
            for (int i = 0; i < m->numInserts; ++i)
                if (m->inserts[(size_t) i] != nullptr)
                    m->inserts[(size_t) i]->prepare (sampleRate, blockSize);

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            auto c = currentSubmix (s);

            if (c != nullptr)
                for (int i = 0; i < c->numInserts; ++i)
                    if (c->inserts[(size_t) i] != nullptr)
                        c->inserts[(size_t) i]->prepare (sampleRate, blockSize);
        }
    }

    AudioEngine::RenderResult AudioEngine::renderInternal (const Sequence& sequence, const juce::File& outFile,
                                                           const RenderOptions& options, bool wantMeasurement)
    {
        // Exclusive ownership of the graph for the whole bounce. Without this the
        // live callback runs renderGraph() on the same buffers and the same
        // plugin instances from the audio thread, which is undefined behaviour
        // under both the JUCE and VST3 threading contracts.
        const juce::ScopedLock graphLock (renderLock);

        // Stop live MIDI input reaching the tracks, and drop anything already
        // queued, so the bounce starts from a clean transport.
        bouncing = true;

        // The bounce *is* a render: the live callback is locked out and will not
        // tick the clock, so this loop has to, or retired chains would be freed
        // while the bounce is still reading them.
        const bool wasRendering = renderClock.isRendering();
        renderClock.setRendering (true);

        const juce::ScopeGuard restoreLiveInput { [this, wasRendering]
        {
            renderClock.setRendering (wasRendering);

            for (auto& t : tracks)
            {
                t.flushPendingMidi();
                t.postMidi (juce::MidiMessage::allNotesOff (1), 0);
            }

            bouncing = false;
        } };

        for (auto& t : tracks)
            t.flushPendingMidi();

        drumEngine.allNotesOff();

        // The drum machine plays its pattern (or chain) from bar 1 at the
        // song tempo for the whole bounce -- previously an export only had
        // drums if the pattern loop happened to be running, from whatever
        // step it was on, at its own tempo.
        const bool hasPattern = drumEngine.hasPatternContent();
        const bool drumsWanted = options.includeDrums && (options.onlyTrack < 0) && hasPattern;

        // A per-track stem drops the drum bus, but a drum-keyed duck on the
        // stem still needs the pattern running to drive its key; the graph
        // renders those keys only (renderGraphDrums' keysOnly).
        bool anyDrumKeyedDuck = false;

        for (const auto& t : tracks)
        {
            const int kd = t.duckKey.load();

            if (t.duckDepthDb.load() > 0.0f && kd >= 0 && kd < kDrumChannelCount)
            {
                anyDrumKeyedDuck = true;
                break;
            }
        }

        const bool playPattern = drumsWanted
                                 || (options.onlyTrack >= 0 && hasPattern && anyDrumKeyedDuck);
        const int onlyTrack = options.onlyTrack;
        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;
        const int bs = currentBlockSize.load() > 0 ? currentBlockSize.load() : 512;
        const double srPerBeat = sr * (60.0 / (double) juce::jmax (20.0, sequence.tempo));
        const int beatsPerBar = sequence.beatsPerBar > 0 ? sequence.beatsPerBar : 4;

        const double lengthBeats = options.lengthBeats > 0.0
                                       ? options.lengthBeats
                                       : (double) sequence.totalBars * beatsPerBar;

        // The pattern stops at the song end; only its tail rings into the
        // release time (it used to loop another bar into the tail). Drum
        // sample positions line up with the output: the drums are delayed by
        // the graph latency that the bounce then skips.
        const auto drumEnd = (int64_t) std::ceil (lengthBeats * srPerBeat);
        const auto drumTransport = drumEngine.beginBounce ((double) sequence.tempo, playPattern, drumEnd);
        const juce::ScopeGuard restoreDrums { [this, drumTransport]
        {
            drumEngine.setTimelineBlock (nullptr, -1, 0.0);
            drumEngine.endBounce (drumTransport);
            clipSpanCount = 0;
            bounceClipSet = nullptr;
        } };

        // The bounce plays the audio clips of the sequence it was given (not
        // whatever the live transport last published). Stretches it needs are
        // rendered now rather than repitched.
        juce::StringArray bounceMissing;
        const auto bounceClips = buildAudioClipSet (sequence, bounceMissing, true);
        bounceClipSet = bounceClips.get();

        const int64_t totalSamples = (int64_t) std::ceil (lengthBeats * srPerBeat)
                                       + (int64_t) std::llround (juce::jmax (0.0, options.tailSeconds) * sr);

        if (totalSamples <= 0)
            return { false, -std::numeric_limits<double>::infinity() };

        struct Ev { int64_t start, end; int track, midi, vel; };
        std::vector<Ev> events;
        events.reserve (sequence.events.size());

        // A render range starts at `startBeat`: event times are shifted so the
        // loop (which always renders from 0) schedules them relative to it, and
        // notes wholly before it are dropped.
        const int64_t startSample = (int64_t) std::llround (juce::jmax (0.0, options.startBeat) * srPerBeat);

        for (const auto& e : sequence.events)
        {
            const double beats = (double) (e.bar - 1) * beatsPerBar + (e.beat - 1.0);
            int64_t start = (int64_t) std::llround (beats * srPerBeat) - startSample;
            const int64_t end = start + (int64_t) std::llround (e.durationBeats * srPerBeat);

            if (end <= 0)
                continue;

            if (start < 0)
                start = 0;

            events.push_back ({ start, end, e.track, e.midi, e.velocity });
        }

        // Render into a temporary sibling and move it over the target only
        // when every write succeeded. Deleting the target first meant a failed
        // or disk-full render destroyed the previous export, and ignoring the
        // write results reported success on a truncated file.
        juce::TemporaryFile temp (outFile, juce::TemporaryFile::useHiddenFile);
        std::unique_ptr<juce::OutputStream> stream = temp.getFile().createOutputStream();

        if (stream == nullptr)
            return { false, -std::numeric_limits<double>::infinity() };

        bool writesOk = true;

        std::unique_ptr<juce::AudioFormat> format;

        switch (options.format)
        {
            case RenderOptions::OutputFormat::Aiff: format = std::make_unique<juce::AiffAudioFormat>(); break;
            case RenderOptions::OutputFormat::Flac: format = std::make_unique<juce::FlacAudioFormat>(); break;
            case RenderOptions::OutputFormat::Ogg:  format = std::make_unique<juce::OggVorbisAudioFormat>(); break;
            default:                                format = std::make_unique<juce::WavAudioFormat>(); break;
        }

        const auto writerOptions = juce::AudioFormatWriterOptions{}
                                       .withSampleRate (sr)
                                       .withNumChannels (2)
                                       .withBitsPerSample (24);

        auto writer = format->createWriterFor (stream, writerOptions);

        if (writer == nullptr)
            return { false, -std::numeric_limits<double>::infinity() };

        juce::AudioBuffer<float> mix (2, bs);

        std::unique_ptr<juce::AudioBuffer<float>> accumulated;

        // -infinity until a measurement actually happens, so a caller can never
        // mistake "not measured" for a real reading.
        double measuredLufs = -std::numeric_limits<double>::infinity();

        if ((options.normalize != NormalizeMode::Off || wantMeasurement)
            && totalSamples <= (int64_t) std::numeric_limits<int>::max())
        {
            accumulated = std::make_unique<juce::AudioBuffer<float>> (2, (int) totalSamples);
            accumulated->clear();
        }

        // Render the same graph the live callback uses, so an export matches what
        // you hear (routing, submixes, plugin delay compensation, drums).
        const int graphLat = masterLatencySamples();
        const int64_t renderTotal = totalSamples + (int64_t) graphLat;

        int64_t written = 0;
        int64_t skip = (int64_t) graphLat + startSample;

        // A bounce starts from silence and must be reproducible and composable:
        // two renders of the same mix have to match, and a stem has to be exactly
        // the audio the full mix contains. The graph is stateful -- FM voices keep
        // their phase, delay lines keep their tails, and faders ramp from their
        // last applied value -- so without this reset the previous render bleeds
        // into this one: a ring-out landed on the next bounce, stems stopped
        // summing to the mix, and mute/solo stopped being exact. (J19 already
        // re-prepared the whole graph by hand for exactly this reason.)
        for (auto& t : tracks)
            t.resetForOfflineRender();

        for (auto& d : delays)       d.reset();
        for (auto& d : submixDelays) d.reset();
        drumDelay.reset();
        for (auto& d : drumSendDelays)  d.reset();
        for (auto& d : drumRouteDelays) d.reset();

        submixRampPrimed.fill (false);
        masterRampPrimed = false;
        masterRampPrimed = false;

        for (int64_t pos = 0; pos < renderTotal; pos += bs)
        {
            const int n = (int) std::min<int64_t> (bs, renderTotal - pos);
            mix.clear();

            for (const auto& e : events)
            {
                if ((onlyTrack >= 0 && e.track != onlyTrack) || isDrumOnlyStem (onlyTrack))
                    continue;

                if (! juce::isPositiveAndBelow (e.track, kNumTracks))
                    continue;

                const int gt = globalTranspose.load (std::memory_order_relaxed);
                const int geMidi = juce::jlimit (0, 127, e.midi + gt);
                if (e.start >= pos && e.start < pos + n)
                    tracks[(size_t) e.track].postMidi (
                        juce::MidiMessage::noteOn (1, geMidi,
                                                   (juce::uint8) juce::jlimit (1, 127, e.vel)),
                        (int) (e.start - pos));

                if (e.end > e.start && e.end >= pos && e.end < pos + n)
                    tracks[(size_t) e.track].postMidi (juce::MidiMessage::noteOff (1, geMidi),
                                                       (int) (e.end - pos));
            }

            if (options.cancel != nullptr && options.cancel->load())
            {
                writesOk = false;   // cancelled: never replace the target
                break;
            }

            // Hosted plugins see the bounce position through the playhead.
            {
                const double posBeats = (double) pos / juce::jmax (1.0e-9, srPerBeat);
                juce::AudioPlayHead::PositionInfo pi;
                pi.setPpqPosition (posBeats);
                pi.setBpm (sequence.tempo);
                juce::AudioPlayHead::TimeSignature ts;
                ts.numerator = beatsPerBar;
                ts.denominator = 4;
                pi.setTimeSignature (ts);
                pi.setIsPlaying (true);
                pi.setBarCount ((int) (posBeats / (double) juce::jmax (1, beatsPerBar)));
                transportPlayHead.setInfo (pi);
            }

            // Drum clips on the timeline drive the drum machine in the bounce
            // exactly as in live playback (same segment math); with none it
            // plays its pattern/chain from bar 1 as before.
            if (playPattern && ! sequence.drumClips.empty())
            {
                DrumSegment found[DrumEngine::kMaxTimelineSegs];
                DrumEngine::TimelineSeg segs[DrumEngine::kMaxTimelineSegs];
                const double rangeStart = (double) pos / juce::jmax (1.0e-9, srPerBeat);
                const double rangeEnd = juce::jmin (rangeStart + (double) n / srPerBeat, lengthBeats);
                const int endSample = juce::jlimit (0, n, (int) std::llround ((rangeEnd - rangeStart) * srPerBeat));
                const int count = computeDrumSegments (sequence.drumClips, rangeStart, rangeEnd, 0, endSample, srPerBeat,
                                                       found, DrumEngine::kMaxTimelineSegs);

                for (int i = 0; i < count; ++i)
                {
                    segs[i].pattern = found[i].pattern;
                    segs[i].startSample = found[i].startSample;
                    segs[i].endSample = found[i].endSample;
                    segs[i].startTick = found[i].beatsIntoClip * (double) kDrumPpq;
                }

                drumEngine.setTimelineBlock (segs, count, (double) sequence.tempo);
            }

            // Audio clips: this chunk's beats, cut at the song length (the
            // tail only rings out what the channel inserts hold).
            {
                const double rangeStart = (double) pos / juce::jmax (1.0e-9, srPerBeat);
                const double rangeEnd = juce::jmin (rangeStart + (double) n / srPerBeat, lengthBeats);
                const int endSample = rangeEnd > rangeStart
                                          ? juce::jlimit (0, n, (int) std::llround ((rangeEnd - rangeStart) * srPerBeat))
                                          : 0;
                clipSamplesPerBeat = srPerBeat;
                clipSpans[0] = { 0, endSample, rangeStart, 0, 0 };
                clipSpanCount = endSample > 0 ? 1 : 0;

                // Offline: read this chunk's audio from disk before rendering
                // it (the live path streams ahead on its own thread instead).
                if (clipSpanCount > 0 && bounceClips != nullptr)
                    prefetchClipsForBounce (*bounceClips, rangeStart, rangeEnd, srPerBeat / sr);
            }

            renderGraph (mix, n, onlyTrack, options.applyMaster);
            renderClock.blockCompleted();

            // Discard the graph's leading latency so the file aligns to bar 1.
            int offset = 0;
            int count = n;

            if (skip > 0)
            {
                const int drop = (int) juce::jmin<int64_t> (skip, (int64_t) count);
                offset += drop;
                count -= drop;
                skip -= drop;
            }

            if (count <= 0)
                continue;

            if (accumulated != nullptr)
            {
                const int dest = (int) juce::jmin<int64_t> (written, (int64_t) accumulated->getNumSamples());
                const int room = accumulated->getNumSamples() - dest;
                const int take = juce::jmin (count, room);

                if (take > 0)
                {
                    accumulated->copyFrom (0, dest, mix, 0, offset, take);
                    accumulated->copyFrom (1, dest, mix, 1, offset, take);
                    written += take;
                }
            }
            else
            {
                writesOk = writer->writeFromAudioSampleBuffer (mix, offset, count) && writesOk;
                written += count;
            }
        }

        if (accumulated != nullptr)
        {
            // Measure the un-normalised bounce first: the automix closed loop
            // feeds this reading back to adjust the master drive, so it must be
            // the level before any export normalization is applied.
            if (wantMeasurement)
            {
                measuredLufs = measureIntegratedLufs (accumulated->getArrayOfReadPointers(),
                                                      accumulated->getNumChannels(),
                                                      accumulated->getNumSamples(),
                                                      sr);
            }

            if (options.normalize == NormalizeMode::Peak)
            {
                const float peak = accumulated->getMagnitude (0, accumulated->getNumSamples());

                if (peak > 0.0f)
                    accumulated->applyGain (1.0f / peak);
            }
            else if (options.normalize == NormalizeMode::Lufs)
            {
                const double integrated = measureIntegratedLufs (accumulated->getArrayOfReadPointers(),
                                                                 accumulated->getNumChannels(),
                                                                 accumulated->getNumSamples(),
                                                                 sr);

                if (std::isfinite (integrated))
                {
                    const double gain = std::pow (10.0, (options.targetLufs - integrated) / 20.0);
                    accumulated->applyGain ((float) gain);

                    const float peak = accumulated->getMagnitude (0, accumulated->getNumSamples());

                    if (peak > 0.999f)
                        accumulated->applyGain (0.999f / peak);
                }
            }

            writesOk = writer->writeFromAudioSampleBuffer (*accumulated, 0, accumulated->getNumSamples()) && writesOk;
        }

        // Close the stream (flushes the header) before moving the file.
        writer.reset();

        if (! writesOk)
            return { false, measuredLufs };

        const bool moved = temp.overwriteTargetFileWithTemporary();
        return { moved, measuredLufs };
    }

    bool AudioEngine::renderSequenceToWav (const Sequence& sequence, const juce::File& outFile,
                                           const RenderOptions& options)
    {
        return renderInternal (sequence, outFile, options, false).ok;
    }

    AudioEngine::RenderResult AudioEngine::renderSequenceToWavMeasured (const Sequence& sequence,
                                                                        const juce::File& outFile,
                                                                        const RenderOptions& options)
    {
        return renderInternal (sequence, outFile, options, true);
    }

    namespace
    {
        // Runs ffmpeg and reports success. ffmpeg is an external process, so a
        // failure can be environmental (a wedged install, a locked output file
        // on Windows) rather than a bug in the audio the host rendered. On
        // failure the child's output tail is kept in `logOut` so the caller --
        // or a failing test -- can say *why* instead of just "ffmpeg failed".
        //
        // A 34-second song encodes in ~1-7 s on an idle box (measured 2026-10-01
        // and 2026-10-04). This budget is deliberately generous so a busy machine
        // still finishes, but it is a backstop, not the thing that makes it work.
        constexpr int kFfmpegTimeoutMs = 600000;

        // Drains the child's stdout/stderr into `sink` until the process exits
        // or the deadline passes, and returns whether it exited.
        //
        // This drain is not optional. ChildProcess::waitForProcessToFinish()
        // polls isRunning() in a sleep(2) loop and never reads the pipe, and
        // ChildProcess keeps its redirected output in a fixed 8 KiB buffer that
        // only readProcessOutput() advances. So a chatty child (ffmpeg prints a
        // ~4 KiB banner plus a progress line roughly twice a second, and \r
        // does not overwrite in a pipe, so it all accumulates) fills that buffer
        // and then blocks forever on write, while the parent sits in the wait
        // not reading. The child has finished the encode and printed its last
        // line, but never exits, so the parent waits out the whole timeout and
        // kills a process that had already succeeded.
        //
        // That is what made chord_journeys fail intermittently on AAC export:
        // ffmpeg reached "muxing overhead"/"Qavg" in ~7 s and was then killed at
        // 600 s having done nothing for 593 s. It was reported as a slow encode
        // and "fixed" twice by raising the timeout (120 s, then 600 s), which
        // only moved the deadline.
        bool waitAndDrainOutput (juce::ChildProcess& process, int timeoutMs,
                                 const std::function<void (const char*, size_t)>& sink)
        {
            const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
            char buffer[4096];

            for (;;)
            {
                bool readAnything = false;

                for (;;)
                {
                    const auto read = process.readProcessOutput (buffer, sizeof (buffer));

                    if (read <= 0)
                        break;

                    sink (buffer, (size_t) read);
                    readAnything = true;
                }

                if (! process.isRunning())
                {
                    // One last pass: the child can leave output buffered after
                    // the handle reports exit.
                    for (;;)
                    {
                        const auto read = process.readProcessOutput (buffer, sizeof (buffer));

                        if (read <= 0)
                            break;

                        sink (buffer, (size_t) read);
                    }

                    return true;
                }

                if (juce::Time::getMillisecondCounter() >= deadline)
                    return false;

                if (! readAnything)
                    juce::Thread::sleep (2);
            }
        }

        bool runFfmpeg (const juce::StringArray& args, juce::String& logOut)
        {
            juce::ChildProcess process;

            juce::StringArray command;
            command.add ("ffmpeg");
            // Scripted use: never let ffmpeg poll stdin ("Press [q] to
            // stop"). JUCE does not redirect the child's stdin, so under a
            // test harness it can inherit a pipe or console that makes the
            // interactive check misbehave; -nostdin detaches it entirely.
            command.add ("-nostdin");
            command.addArray (args);

            if (! process.start (command))
            {
                logOut = "ffmpeg would not start (not on PATH?)";
                return false;
            }

            // Accumulate raw bytes, never juce::String. ffmpeg's output is not
            // guaranteed to be valid 8-bit text, and constructing a String from
            // such bytes trips jassert (isValidString). MemoryOutputStream is
            // what readAllProcessOutput() used internally for the same reason.
            // Bounded because this runs on the message thread and a pathological
            // input can make ffmpeg very chatty.
            constexpr size_t maxLogBytes = 64 * 1024;
            juce::MemoryOutputStream sink;
            size_t totalBytes = 0;

            const auto collect = [&] (const char* text, size_t length)
            {
                totalBytes += length;

                if (sink.getDataSize() < maxLogBytes)
                    sink.write (text, length);
            };

            const bool finished = waitAndDrainOutput (process, kFfmpegTimeoutMs, collect);

            if (! finished)
            {
                // Do not leave the convert running behind the suite: an
                // orphaned encoder burns a core for the rest of the run and
                // slows everything after it.
                process.kill();
                waitAndDrainOutput (process, 2000, collect);
            }

            logOut = sink.toString().trim();

            if (totalBytes > maxLogBytes)
                logOut += "\n... [ffmpeg output truncated, "
                        + juce::String (juce::int64 (totalBytes)) + " bytes total]";

            if (! finished)
            {
                logOut = "ffmpeg did not finish within "
                       + juce::String (kFfmpegTimeoutMs / 1000)
                       + " s. Output so far:\n" + logOut;
                return false;
            }

            if (process.getExitCode() != 0)
            {
                // Keep the tail: a full ffmpeg banner is ~100 lines of noise.
                const int keepFrom = juce::jmax (0, logOut.length() - 2000);
                logOut = "ffmpeg exited with code " + juce::String (process.getExitCode())
                       + ". Output tail:\n" + logOut.substring (keepFrom);
                return false;
            }

            return true;
        }
    }

    bool AudioEngine::convertWavToMp3 (const juce::File& wavFile, const juce::File& mp3File,
                                        juce::String* logOut)
    {
        juce::StringArray args;
        args.add ("-y");
        args.add ("-i");
        args.add (wavFile.getFullPathName());
        args.add ("-b:a");
        args.add ("320k");
        args.add (mp3File.getFullPathName());

        juce::String log;

        if (! runFfmpeg (args, log))
        {
            if (logOut != nullptr)
                *logOut = log;

            return false;
        }

        return true;
    }

    bool AudioEngine::convertWavToAac (const juce::File& wavFile, const juce::File& m4aFile,
                                       juce::String* logOut, int bitrateKbps)
    {
        juce::StringArray args;
        args.add ("-y");
        args.add ("-i");
        args.add (wavFile.getFullPathName());
        args.add ("-c:a");
        args.add ("aac");
        args.add ("-b:a");
        args.add (juce::String (juce::jlimit (64, 512, bitrateKbps)) + "k");
        // Deliberately NOT -movflags +faststart.
        //
        // faststart moves the moov atom to the front by rewriting the finished
        // file in a second full read+write pass. Its only purpose is progressive
        // playback of a remote MP4 over HTTP before the file has downloaded --
        // worthless for a desktop app that writes a local file the user then
        // opens from disk.
        //
        // It was also pathologically slow here. Measured on the same 34 s WAV:
        // 1.3 s idle, but inside a chord_journeys run the encode itself finished
        // in ~7 s and the faststart second pass then took a further ~593 s
        // (ffmpeg reported speed=0.0566x), tripping the export timeout and
        // failing [J2 AAC export]. Writing the file once removes that pass
        // entirely, so the cost stops depending on how busy the machine is.
        //
        // Trade-off: the moov atom ends up at the end of the file. Every desktop
        // player and DAW reads that fine; only "play in a browser before it has
        // finished downloading" regresses.
        args.add (m4aFile.getFullPathName());

        juce::String log;

        if (! runFfmpeg (args, log))
        {
            if (logOut != nullptr)
                *logOut = log;

            return false;
        }

        return true;
    }

    void AudioEngine::playChordOnTrack (int trackIndex, const std::vector<int>& notes,
                                        int bassNote, float velocity, int durationMs)
    {
        if (juce::isPositiveAndBelow (trackIndex, kNumTracks))
            tracks[(size_t) trackIndex].playChord (notes, bassNote, velocity, durationMs);
    }

    void AudioEngine::noteOnTrack (int trackIndex, int note, float velocity)
    {
        if (juce::isPositiveAndBelow (trackIndex, kNumTracks))
        {
            // Global transpose applies to live dispatch (track/instrument applied in Track).
            int n = note + globalTranspose.load (std::memory_order_relaxed);
            if (n < 0 || n > 127)
                return;
            tracks[(size_t) trackIndex].noteOn (n, velocity);
        }
    }

    void AudioEngine::noteOffTrack (int trackIndex, int note)
    {
        if (juce::isPositiveAndBelow (trackIndex, kNumTracks))
        {
            int n = note + globalTranspose.load (std::memory_order_relaxed);
            if (n < 0 || n > 127)
                return;
            tracks[(size_t) trackIndex].noteOff (n);
        }
    }

    void AudioEngine::setLiveSequence (const Sequence& sequence)
    {
        auto next = std::make_shared<Sequence> (sequence);

        // Sorted by start beat once, here on the message thread, so the audio
        // thread walks it with a cursor (O(events in block), not a full rescan).
        const int bpb = next->beatsPerBar > 0 ? next->beatsPerBar : 4;
        std::stable_sort (next->events.begin(), next->events.end(),
                          [bpb] (const NoteEvent& a, const NoteEvent& b)
                          {
                              return ((double) (a.bar - 1) * bpb + (a.beat - 1.0))
                                   < ((double) (b.bar - 1) * bpb + (b.beat - 1.0));
                          });

        liveSequenceEvents.store ((int) next->events.size(), std::memory_order_relaxed);
        next->generation = ++sequenceGenerationCounter;
        transportSequence.publish (std::move (next));
        publishAudioClips (sequence);
    }

    StreamFilePtr AudioEngine::openAudioClipFile (const juce::String& path, juce::String& error)
    {
        // Network paths are refused: a shared project could otherwise make the
        // app open \\host\share\x.wav, which on Windows sends the user's
        // credentials to that host.
        if (path.startsWith ("\\\\") || path.startsWith ("//"))
        {
            error = "network paths are not loaded: " + path;
            return nullptr;
        }

        if (! juce::File::isAbsolutePath (path) || ! juce::File (path).existsAsFile())
        {
            error = "file not found: " + path;
            return nullptr;
        }

        return clipStreamer.open (path, error);
    }

    std::shared_ptr<const AudioClipSet> AudioEngine::buildAudioClipSet (const Sequence& sequence,
                                                                        juce::StringArray& missing,
                                                                        bool renderStretchNow)
    {
        auto set = std::make_shared<AudioClipSet>();
        set->clips.reserve (sequence.audioClips.size());
        const double tempo = juce::jlimit (20.0, 400.0, sequence.tempo);

        for (const auto& a : sequence.audioClips)
        {
            juce::String error;
            const juce::String path (juce::CharPointer_UTF8 (a.path.c_str()));
            auto file = openAudioClipFile (path, error);

            if (file == nullptr)
            {
                missing.addIfNotAlreadyThere (path);
                continue;
            }

            AudioClipVoice v;
            v.channel = a.channel;
            v.startBeat = a.startBeat;
            v.lengthBeats = a.lengthBeats;
            v.offsetSeconds = a.offsetSeconds;
            v.gain = (float) a.gain;
            v.fadeInBeats = a.fadeInBeats;
            v.fadeOutBeats = a.fadeOutBeats;
            v.file = file;
            const bool warped = a.warp != 0 && a.sourceBpm >= 20.0;
            v.srcSecondsPerBeat = warped ? 60.0 / a.sourceBpm : 0.0;

            // Stretch off the source tempo: play the cached pitch-kept render
            // (factor = new length / old). Until it exists the clip repitches.
            if (warped && a.warp == 2 && std::abs (tempo / a.sourceBpm - 1.0) > 1.0e-4)
            {
                const double factor = a.sourceBpm / tempo;
                auto rendered = stretchCache.request (path, factor);

                if (rendered == juce::File() && renderStretchNow)
                    rendered = stretchCache.renderNow (path, factor);

                if (rendered != juce::File())
                {
                    if (auto stretched = openAudioClipFile (rendered.getFullPathName(), error))
                    {
                        v.file = stretched;
                        v.fileScale = factor;
                    }
                }
            }

            set->clips.push_back (std::move (v));
        }

        std::stable_sort (set->clips.begin(), set->clips.end(),
                          [] (const AudioClipVoice& x, const AudioClipVoice& y) { return x.startBeat < y.startBeat; });
        return set;
    }

    juce::StringArray AudioEngine::publishAudioClips (const Sequence& sequence)
    {
        lastClipSequence.audioClips = sequence.audioClips;
        lastClipSequence.tempo = sequence.tempo;

        juce::StringArray missing;
        auto set = buildAudioClipSet (sequence, missing, false);

        {
            const juce::ScopedLock sl (clipCacheLock);
            clipSetForStreamer = set;
            clipTempoForStreamer = juce::jlimit (20.0, 400.0, sequence.tempo);
            clipMissing = missing;
        }

        if (! set->clips.empty())
        {
            if (! streamerStarted)
            {
                streamerStarted = true;
                clipStreamer.setWantProvider ([this] (std::vector<StreamWant>& out) { provideStreamWants (out); });
                // Rendered on the stretch thread; republish on the message thread.
                stretchCache.setOnRendered ([this, alive = engineAlive]
                {
                    juce::MessageManager::callAsync ([this, alive]
                    {
                        if (alive->load())
                            publishAudioClips (lastClipSequence);
                    });
                });
                clipStreamer.startStreaming();
            }
        }

        audioClipSet.publish (std::move (set));
        clipStreamer.collectUnused();
        return missing;
    }

    void AudioEngine::provideStreamWants (std::vector<StreamWant>& out)
    {
        std::shared_ptr<const AudioClipSet> set;
        double tempo = 120.0;

        {
            const juce::ScopedLock sl (clipCacheLock);
            set = clipSetForStreamer;
            tempo = clipTempoForStreamer;
        }

        if (set == nullptr || set->clips.empty())
            return;

        const double realSecondsPerBeat = 60.0 / tempo;
        const double lookBeats = 4.0 / realSecondsPerBeat;   // ~4 s ahead
        constexpr juce::int64 kMargin = 512;

        auto window = [&] (double b0, double b1)
        {
            for (const auto& c : set->clips)
            {
                if (c.startBeat >= b1)
                    break;

                const double a = juce::jmax (b0, c.startBeat);
                const double e = juce::jmin (b1, c.startBeat + c.lengthBeats);

                if (e <= a || c.file == nullptr)
                    continue;

                const double rate = c.file->sampleRate;
                StreamWant w;
                w.file = c.file.get();
                w.firstFrame = (juce::int64) std::floor (clipFileSeconds (c, a, realSecondsPerBeat) * rate) - kMargin;
                w.endFrame = (juce::int64) std::ceil (clipFileSeconds (c, e, realSecondsPerBeat) * rate) + kMargin;
                out.push_back (w);
            }
        };

        // The playhead (playing or parked, so Play starts on loaded audio),
        // then the loop start the next pass will jump to.
        const double now = transportBeatAtomic.load();
        window (juce::jmax (0.0, now - 0.05), now + lookBeats);

        if (transportLoopFlag.load())
        {
            const double ls = transportLoopStart.load();
            window (ls, ls + lookBeats);
        }
    }

    void AudioEngine::prefetchClipsForBounce (const AudioClipSet& set, double beatStart, double beatEnd,
                                              double realSecondsPerBeat)
    {
        for (const auto& c : set.clips)
        {
            if (c.startBeat >= beatEnd)
                break;

            const double a = juce::jmax (beatStart, c.startBeat);
            const double e = juce::jmin (beatEnd, c.startBeat + c.lengthBeats);

            if (e <= a || c.file == nullptr)
                continue;

            const double rate = c.file->sampleRate;
            clipStreamer.prefetchSync (*c.file,
                                       (juce::int64) std::floor (clipFileSeconds (c, a, realSecondsPerBeat) * rate) - 512,
                                       (juce::int64) std::ceil (clipFileSeconds (c, e, realSecondsPerBeat) * rate) + 512);
        }
    }

    void AudioEngine::requestAudioPeaks (const juce::String& path, int buckets,
                                         std::function<void (double, const std::vector<float>&)> done)
    {
        const auto key = path + "|" + juce::String (buckets);
        const auto hit = clipPeakCache.find (key);

        if (hit != clipPeakCache.end())
        {
            done (hit->second.first, hit->second.second);
            return;
        }

        auto& waiting = clipPeakWaiting[key];
        waiting.push_back (std::move (done));

        if (waiting.size() > 1)
            return;   // already computing

        if (peakPool == nullptr)
            peakPool = std::make_unique<juce::ThreadPool> (1);

        // Never touch a network path (see openAudioClipFile).
        const bool network = path.startsWith ("\\\\") || path.startsWith ("//");

        peakPool->addJob ([this, alive = engineAlive, key, path, buckets, network]
        {
            double seconds = 0.0;
            auto peaks = network ? std::vector<float>() : computeFilePeaks (juce::File (path), buckets, seconds);

            juce::MessageManager::callAsync ([this, alive, key, seconds, peaks = std::move (peaks)]
            {
                if (! alive->load())
                    return;

                if (seconds > 0.0)
                    clipPeakCache[key] = { seconds, peaks };

                auto callbacks = std::move (clipPeakWaiting[key]);
                clipPeakWaiting.erase (key);

                for (auto& cb : callbacks)
                    cb (seconds, peaks);
            });
        });
    }

    // --- timeline audio recording -------------------------------------------

    void AudioEngine::setTimelineAudioArm (bool armed, int firstInput, bool stereo)
    {
        recInputFirst = juce::jlimit (0, 63, firstInput);
        recInputStereo = stereo;
        recAudioArmed = armed;
    }

    bool AudioEngine::beginAudioTake (const juce::File& folder, int channel, juce::String& error)
    {
        if (recWriter != nullptr || recFinishing)
        {
            error = "a take is still being written";
            return false;
        }

        if (! folder.createDirectory())
        {
            error = "cannot create " + folder.getFullPathName();
            return false;
        }

        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;
        const int channels = recInputStereo.load() ? 2 : 1;
        const auto file = folder.getNonexistentChildFile ("Take " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav", false);
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());

        if (stream == nullptr)
        {
            error = "cannot write " + file.getFullPathName();
            return false;
        }

        // 32-bit float: an input driven past 0 dBFS (or a hot plugin return)
        // is kept rather than clipped.
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                       .withSampleRate (sr)
                                                       .withNumChannels (channels)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));

        if (writer == nullptr)
        {
            file.deleteFile();
            error = "cannot create a WAV writer";
            return false;
        }

        if (! recDiskThread.isThreadRunning())
            recDiskThread.startThread (juce::Thread::Priority::high);

        recPending = {};
        recPending.file = file;
        recPending.channel = juce::jlimit (0, kNumTracks - 1, channel);
        recPending.sampleRate = sr;
        recPending.tempo = transportPosition().bpm;
        recPending.loopStartBeat = transportLoopStart.load();
        recPending.latencyFrames = deviceLatencyFrames.load();

        recFrames = 0;
        recStartBeat = -1.0;
        recWrapCount = 0;
        recDropped = 0;
        recWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), recDiskThread, 1 << 18);
        recWriterLive.store (recWriter.get(), std::memory_order_release);
        return true;
    }

    void AudioEngine::endAudioTake()
    {
        if (recWriter == nullptr || recFinishing)
            return;

        recWriterLive.store (nullptr, std::memory_order_release);
        recStopTick = renderClock.now();
        recFinishing = true;
        finishAudioTakeIfReady();
    }

    void AudioEngine::finishAudioTakeIfReady()
    {
        if (! recFinishing)
            return;

        // The audio thread may still be inside write() for the block that
        // loaded the pointer before it was cleared: wait two blocks.
        if (renderClock.isRendering() && renderClock.now() < recStopTick + 2)
            return;

        recWriter.reset();   // flushes the FIFO and closes the file
        recFinishing = false;

        auto take = recPending;
        take.frames = recFrames.load();
        take.startBeat = juce::jmax (0.0, recStartBeat.load());
        take.droppedBlocks = recDropped.load();

        for (int i = 0; i < juce::jmin (recWrapCount.load(), (int) recWraps.size()); ++i)
            take.wraps.push_back (recWraps[(size_t) i].load());

        if (take.frames <= 0 || recStartBeat.load() < 0.0)
        {
            take.file.deleteFile();
            return;
        }

        if (onAudioTake)
            onAudioTake (take);
    }

    void AudioEngine::writeAudioTake (const float* const* inputs, int numInputs, int numSamples) noexcept
    {
        auto* w = recWriterLive.load (std::memory_order_acquire);

        if (w == nullptr || ! transportRecordingFlag.load() || ! transportPlayingFlag.load() || numSamples <= 0)
            return;

        const int first = recInputFirst.load();
        const int channels = recInputStereo.load() ? 2 : 1;
        const float* data[2] = { nullptr, nullptr };

        for (int ch = 0; ch < channels; ++ch)
        {
            const int in = first + ch;
            data[ch] = (inputs != nullptr && in < numInputs && inputs[in] != nullptr)
                           ? inputs[in]
                           : recScratch.getReadPointer (0);   // kept zeroed
        }

        if (recStartBeat.load() < 0.0)
            recStartBeat = transportBlockStartBeat.load();
        else if (blockWrapSample >= 0)
        {
            const int n = recWrapCount.load();

            if (n < (int) recWraps.size())
            {
                recWraps[(size_t) n] = recFrames.load() + blockWrapSample;
                recWrapCount = n + 1;
            }
        }

        if (! w->write (data, numSamples))
            recDropped.fetch_add (1);

        recFrames.fetch_add (numSamples);
    }

    juce::StringArray AudioEngine::missingAudioClipFiles() const
    {
        const juce::ScopedLock sl (clipCacheLock);
        return clipMissing;
    }

    void AudioEngine::transportPlay()
    {
        transportStopPending = false;
        transportSongEnded = false;

        const auto* seq = transportSequence.live();
        const int bpb = seq != nullptr && seq->beatsPerBar > 0 ? seq->beatsPerBar : 4;
        const double totalBeats = seq != nullptr ? (double) seq->totalBars * bpb : 0.0;

        // Replaying a finished song restarts from the top (DAW-style), unless a
        // locate was just requested (that position wins).
        if (seq != nullptr && totalBeats > 0.0 && transportBeatAtomic.load() >= totalBeats - 1.0e-6
            && ! transportLocatePending.load())
            transportLocate (0.0);

        transportPlayPending = true;
        transportPlayingFlag = true;   // immediate, non-optional UI feedback

        // Count-in: with recording armed and a pre-roll set, start the clock at
        // -bars*bpb (negative beats) so the click plays before bar 1. The drum
        // sequencer waits for bar 1 (started by the audio thread when the
        // playhead crosses 0), so it does not sound during the pre-roll.
        const int ciBars = countInBars.load();

        if (transportRecordingFlag.load() && ciBars > 0)
        {
            const double start = -(double) ciBars * (double) bpb;
            transportBeatAtomic = start;      // UI shows the count-in position
            transportLocateBeat = start;
            transportLocatePending = true;    // audio thread sets transportBeatLocal
            countInRunningFlag = true;
            countInDrumStartPending = true;
            return;
        }

        countInRunningFlag = false;
        countInDrumStartPending = false;

        drumEngine.setSequencerTempo (seq != nullptr ? seq->tempo : 92.0);
        drumEngine.setSequencerPosition (transportBeatAtomic.load() * (double) kDrumPpq);
        drumEngine.setSequencerPlaying (true);
    }

    void AudioEngine::transportStop()
    {
        // Stopping ends an audio take too (the file is closed once the render
        // is past its last block).
        endAudioTake();

        transportPlayPending = false;
        transportStopPending = true;
        transportPlayingFlag = false;
        drumEngine.setSequencerPlaying (false);

        // Drop anything the message thread already queued (preview chords) so a
        // note cannot outlive the stop.
        for (auto& t : tracks)
            t.flushPendingMidi();
    }

    void AudioEngine::transportLocate (double beat)
    {
        const double b = juce::jmax (0.0, beat);
        transportLocateBeat = b;
        transportBeatAtomic = b;   // immediate for the UI and a following play
        transportLocatePending = true;

        // Move the drum clock with the song, so the pattern stays in phase.
        drumEngine.setSequencerPosition (b * (double) kDrumPpq);
    }

    void AudioEngine::setTransportLoop (bool enabled, double startBeat, double endBeat)
    {
        transportLoopStart = juce::jmax (0.0, startBeat);
        transportLoopEnd = endBeat;
        transportLoopFlag = enabled;
    }

    void AudioEngine::renderMetronome (juce::AudioBuffer<float>& mix, int numSamples)
    {
        const int channels = mix.getNumChannels();

        if (channels <= 0 || (clickCount == 0 && ! click.active))
            return;

        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;
        const int clickLen = juce::jmax (1, (int) (sr * 0.03));   // 30 ms
        int next = 0;

        for (int i = 0; i < numSamples; ++i)
        {
            while (next < clickCount && clickOffsets[next] <= i)
            {
                const bool accent = clickAccent[next];
                click.active = true;
                click.pos = 0;
                click.length = clickLen;
                click.phase = 0.0;
                click.inc = juce::MathConstants<double>::twoPi * (accent ? 1600.0 : 1000.0) / sr;
                click.gain = metronomeGain.load() * (accent ? 0.9f : 0.55f);
                ++next;
            }

            if (! click.active)
                continue;

            const float env = 1.0f - (float) click.pos / (float) click.length;
            const float s = click.gain * env * (float) std::sin (click.phase);

            for (int ch = 0; ch < channels; ++ch)
                mix.addSample (ch, i, s);

            click.phase += click.inc;

            if (++click.pos >= click.length)
                click.active = false;
        }
    }

    AudioEngine::TransportPosition AudioEngine::transportPosition() const
    {
        TransportPosition p;
        p.playing = transportPlayingFlag.load();
        p.looping = transportLoopFlag.load();
        p.songEnded = transportSongEnded.load();
        p.ppqPosition = transportBeatAtomic.load();

        const auto* seq = transportSequence.live();
        p.bpm = seq != nullptr ? seq->tempo : 92.0;
        p.timeSigNumerator = seq != nullptr && seq->beatsPerBar > 0 ? seq->beatsPerBar : 4;
        p.timeSigDenominator = 4;   // the beat is always the quarter note
        const int bpb = p.timeSigNumerator > 0 ? p.timeSigNumerator : 4;
        p.barCount = (int) std::floor (p.ppqPosition / bpb);
        p.loopStartBeats = transportLoopStart.load();
        p.loopEndBeats = transportLoopEnd.load();
        return p;
    }

    void AudioEngine::setTransportRecording (bool recording)
    {
        transportRecordingFlag = recording;

        // Notes still held when recording ends are closed at the playhead, not
        // dropped (they used to vanish, and stale ones leaked into the next take).
        if (! recording)
            closeHeldRecordNotes();
    }

    bool AudioEngine::recordLoopBounds (double& start, double& end) const
    {
        if (! transportLoopFlag.load())
            return false;

        start = transportLoopStart.load();
        end = transportLoopEnd.load();

        if (end <= start)
        {
            const auto* seq = transportSequence.live();
            const int bpb = seq != nullptr && seq->beatsPerBar > 0 ? seq->beatsPerBar : 4;
            end = seq != nullptr ? (double) seq->totalBars * bpb : 0.0;
        }

        return end > start;
    }

    void AudioEngine::closeHeldRecordNotes()
    {
        for (int m = 0; m < 128; ++m)
            recordMidiNoteOff (m);
    }

    std::vector<RecordedNote> AudioEngine::takeRecordedNotes()
    {
        std::vector<RecordedNote> notes;

        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        recordFifo.prepareToRead (recordFifo.getNumReady(), s1, n1, s2, n2);

        for (int i = 0; i < n1; ++i)
            notes.push_back (recordData[(size_t) (s1 + i)]);

        for (int i = 0; i < n2; ++i)
            notes.push_back (recordData[(size_t) (s2 + i)]);

        recordFifo.finishedRead (n1 + n2);
        return notes;
    }

    double AudioEngine::transportBeatAtNow() const
    {
        const double t0 = transportBlockStartMs.load (std::memory_order_relaxed);

        if (t0 <= 0.0)
            return transportBeatAtomic.load (std::memory_order_relaxed);

        const double now = juce::Time::getMillisecondCounterHiRes();
        const double bpm = transportBpm.load (std::memory_order_relaxed);
        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;

        // The player plays to what they hear, which trails the block being
        // rendered by the output latency: date the note there, or every take
        // lands late by that much. Elapsed time is capped so a stale block
        // clock can never run away.
        const double elapsedMs = juce::jlimit (0.0, 500.0, now - t0);
        const double latencyMs = 1000.0 * (double) outputLatencyFrames.load() / sr;
        const double blockBeat = transportBlockStartBeat.load (std::memory_order_relaxed);
        double beat = blockBeat + (elapsedMs - latencyMs) * bpm / 60000.0;

        // Normal playback never dates a note before bar 1, but a count-in
        // pre-roll runs at negative beats so the recorder can tell them apart.
        if (blockBeat >= 0.0)
            beat = juce::jmax (0.0, beat);

        // The block clock runs on past the loop end until the next block
        // wraps it; date notes inside the loop.
        double ls = 0.0, le = 0.0;

        if (recordLoopBounds (ls, le) && beat >= le)
            beat = ls + std::fmod (beat - ls, le - ls);

        return beat;
    }

    void AudioEngine::recordMidiNoteOn (int track, int midi, int velocity)
    {
        if (midi < 0 || midi >= 128)
            return;

        if (! transportRecordingFlag.load() || ! transportPlayingFlag.load())
            return;

        const double startBeat = transportBeatAtNow();

        // A count-in pre-roll (negative beats) or a punch-out region captures
        // nothing.
        if (startBeat < 0.0)
            return;

        // Punch In/Out (MPC): capture only notes struck inside the window.
        if (punchEnabledFlag.load())
        {
            const double pin = punchInBeat.load();
            const double pout = punchOutBeat.load();

            if (startBeat < pin || startBeat >= pout)
                return;
        }

        // A retrigger closes the held note first, so both are captured.
        if (activeRecordNotes[(size_t) midi].on)
            recordMidiNoteOff (midi);

        const juce::SpinLock::ScopedLockType sl (recordLock);
        auto& a = activeRecordNotes[(size_t) midi];
        a.on = true;
        a.track = track;
        a.velocity = juce::jlimit (1, 127, velocity);
        a.startBeat = startBeat;
    }

    void AudioEngine::recordMidiNoteOff (int midi)
    {
        if (midi < 0 || midi >= 128)
            return;

        const juce::SpinLock::ScopedLockType sl (recordLock);
        auto& a = activeRecordNotes[(size_t) midi];

        if (! a.on)
            return;

        a.on = false;
        double endBeat = transportBeatAtNow();

        // Held across a loop wrap: the note ends at the loop end instead of
        // collapsing to a sliver.
        if (endBeat < a.startBeat)
        {
            double ls = 0.0, le = 0.0;
            endBeat = recordLoopBounds (ls, le) ? le : a.startBeat;
        }

        endBeat = juce::jmax (a.startBeat + 1.0e-4, endBeat);

        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        recordFifo.prepareToWrite (1, s1, n1, s2, n2);

        if (n1 + n2 > 0)
        {
            auto& slot = recordData[(size_t) (n1 > 0 ? s1 : s2)];
            slot.track = a.track;
            slot.midi = midi;
            slot.velocity = a.velocity;
            slot.startBeat = a.startBeat;
            slot.endBeat = endBeat;
        }

        recordFifo.finishedWrite (n1 + n2 > 0 ? 1 : 0);
    }

    void AudioEngine::scheduleTransport (int numSamples)
    {
        // Drums and audio clips follow the timeline only for blocks where this
        // function says so.
        drumEngine.setTimelineBlock (nullptr, -1, 0.0);
        clipSpanCount = 0;
        blockWrapSample = -1;
        clickCount = 0;   // metronome triggers are recomputed every block

        const auto* seq = transportSequence.live();
        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;
        const double tempo = seq != nullptr ? juce::jlimit (20.0, 400.0, seq->tempo) : 92.0;
        const int bpb = seq != nullptr && seq->beatsPerBar > 0 ? seq->beatsPerBar : 4;
        const double totalBeats = seq != nullptr ? (double) seq->totalBars * bpb : 0.0;
        const double samplesPerBeat = sr * 60.0 / tempo;

        auto beatOf = [bpb] (const NoteEvent& e)
        {
            return (double) (e.bar - 1) * bpb + (e.beat - 1.0);
        };

        auto aimCursor = [this, seq, &beatOf] (double beat)
        {
            if (seq == nullptr)
            {
                transportNextEvent = 0;
                return;
            }

            transportNextEvent = (int) (std::lower_bound (seq->events.begin(), seq->events.end(), beat,
                                                          [&beatOf] (const NoteEvent& e, double b)
                                                          { return beatOf (e) < b; })
                                         - seq->events.begin());
        };

        // A new/changed arrangement: re-aim the cursor at the playhead. Compare
        // the monotonic publish generation, not the pointer (see transportLastGen).
        const std::uint64_t seqGen = seq != nullptr ? seq->generation : 0;

        if (seqGen != transportLastGen)
        {
            transportLastGen = seqGen;
            aimCursor (transportBeatLocal);
        }

        // Requests are applied at a block boundary.
        // Clip audio is faded, not cut, when the transport stops, locates or
        // starts (a few ms), and around a loop wrap.
        const int clipFade = juce::jlimit (1, juce::jmax (1, numSamples), (int) (sr * 0.005));
        bool clipStopFade = false, clipLocateFade = false, clipStartFade = false;
        const double clipOldBeat = clipPrevEndBeat;

        if (transportStopPending.exchange (false))
        {
            clipStopFade = clipPrevPlaying;
            for (auto& t : tracks)
                t.transportAllNotesOff();

            drumEngine.setSequencerPlaying (false);
            drumEngine.allNotesOff();
            transportPlayingFlag = false;
            transportSongEnded = false;
        }

        if (transportLocatePending.exchange (false))
        {
            clipLocateFade = clipPrevPlaying && ! clipStopFade;
            transportBeatLocal = transportLocateBeat.load();
            transportSongEnded = false;
            aimCursor (transportBeatLocal);

            // Song mode: re-aim the section cursor at the located beat.
            if (songModeFlag.load() && seq != nullptr && ! seq->songSpans.empty())
            {
                songStepLocal = 0;
                songRepeatLeft = 0;

                for (int i = 0; i < (int) seq->songSpans.size(); ++i)
                {
                    const double s = seq->songSpans[(size_t) i].startBeat;
                    const double e = s + seq->songSpans[(size_t) i].lengthBeats;

                    if (transportBeatLocal >= s - 1.0e-9 && transportBeatLocal < e)
                    {
                        songStepLocal = i;
                        songRepeatLeft = seq->songSpans[(size_t) i].repeats - 1;
                        break;
                    }
                }
            }

            for (auto& t : tracks)
                t.transportAllNotesOff();

            drumEngine.allNotesOff();
        }

        if (transportPlayPending.exchange (false))
        {
            clipStartFade = ! clipPrevPlaying;
            transportSongEnded = false;
            aimCursor (transportBeatLocal);

            for (auto& t : tracks)
                t.transportAllNotesOff();

            transportPlayingFlag = true;

            // Song mode: start at the first section.
            if (songModeFlag.load() && seq != nullptr && ! seq->songSpans.empty())
            {
                songStepLocal = 0;
                songRepeatLeft = juce::jlimit (0, 64, seq->songSpans[0].repeats) - 1;
                transportBeatLocal = seq->songSpans[0].startBeat;
                aimCursor (transportBeatLocal);
            }
        }

        // The clock a live-recorded note is dated against (see
        // recordMidiNoteOn / transportBeatAtNow).
        transportBlockStartBeat = transportBeatLocal;
        transportBlockStartMs = juce::Time::getMillisecondCounterHiRes();
        transportBpm = tempo;

        // Publish the transport to hosted plugins for this block, before the
        // graph renders, so their processBlock sees the block's position.
        {
            juce::AudioPlayHead::PositionInfo pi;
            pi.setPpqPosition (transportBeatLocal);
            pi.setBpm (tempo);
            juce::AudioPlayHead::TimeSignature ts;
            ts.numerator = bpb;
            ts.denominator = 4;
            pi.setTimeSignature (ts);
            pi.setIsPlaying (transportPlayingFlag.load());
            pi.setIsLooping (transportLoopFlag.load());
            pi.setBarCount ((int) std::floor (transportBeatLocal / (double) juce::jmax (1, bpb)));

            if (transportLoopFlag.load())
            {
                juce::AudioPlayHead::LoopPoints lp;
                lp.ppqStart = transportLoopStart.load();
                const double le = transportLoopEnd.load();
                lp.ppqEnd = le > lp.ppqStart ? le : totalBeats;
                pi.setLoopPoints (lp);
            }

            transportPlayHead.setInfo (pi);
        }

        if (! transportPlayingFlag.load())
        {
            if (clipStopFade)
            {
                clipSamplesPerBeat = samplesPerBeat;
                clipSpans[0] = { 0, clipFade, clipOldBeat, 0, clipFade };
                clipSpanCount = 1;
            }

            clipPrevPlaying = false;
            return;
        }

        const double b0 = transportBeatLocal;
        const double b1 = b0 + (double) numSamples / samplesPerBeat;

        // A count-in started the clock below bar 1. The moment the block reaches
        // bar 1, start the (free-running) drum sequencer at 0 so it does not
        // sound during the pre-roll. Safe on the audio thread: the drum engine's
        // take-undo flag is atomic and setSequencerPlaying(true) only touches
        // atomics.
        if (countInRunningFlag.load() && b1 >= 0.0)
        {
            drumEngine.setSequencerTempo (tempo);
            drumEngine.setSequencerPosition (0.0);
            drumEngine.setSequencerPlaying (true);
            countInRunningFlag = false;
            countInDrumStartPending = false;
        }

        // Metronome: one click every 1/rate of a beat, accented on the bar's
        // downbeat. Sample-counted here (never a Timer), triggers placed by
        // renderMetronome after the graph.
        if (metronomeOnFlag.load())
        {
            const int rate = juce::jmax (1, metronomeRateSteps.load());
            const long long clicksPerBar = (long long) rate * juce::jmax (1, bpb);
            const long long n0 = (long long) std::ceil (b0 * rate - 1.0e-9);
            const long long n1 = (long long) std::ceil (b1 * rate - 1.0e-9);

            for (long long n = n0; n < n1 && clickCount < kMaxClicksPerBlock; ++n)
            {
                const double beat = (double) n / (double) rate;
                clickOffsets[clickCount] = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                                         (int) std::llround ((beat - b0) * samplesPerBeat));
                clickAccent[clickCount] = (n % clicksPerBar) == 0;
                ++clickCount;
            }
        }

        // A loop wrap inside this block: beats [b0, le) play first, then the
        // pass restarts at the loop start and plays [ls, ls + over) in the
        // rest of the block. The wrapped part used to be skipped (the cursor
        // was re-aimed at the loop start but the next block began past it), so
        // every note within one buffer of the loop start was lost each pass.
        bool wraps = false;
        double loopStart = 0.0, loopEnd = 0.0, over = 0.0;
        double wrapBeat = b1;   // where the current pass ends (a loop or song edge)
        bool songDone = false;

        const bool songPlay = songModeFlag.load() && seq != nullptr && ! seq->songSpans.empty();

        if (songPlay)
        {
            const auto& spans = seq->songSpans;
            songStepLocal = juce::jlimit (0, (int) spans.size() - 1, songStepLocal);
            loopStart = spans[(size_t) songStepLocal].startBeat;
            loopEnd = loopStart + juce::jmax (1.0e-6, spans[(size_t) songStepLocal].lengthBeats);

            if (b1 >= loopEnd)
            {
                wraps = true;
                wrapBeat = loopEnd;
                const double overBeats = b1 - loopEnd;

                if (songRepeatLeft > 0)
                {
                    songRepeatLeft -= 1;   // replay the same section
                }
                else if (songStepLocal + 1 < (int) spans.size())
                {
                    songStepLocal += 1;
                    songRepeatLeft = juce::jlimit (0, 64, spans[(size_t) songStepLocal].repeats) - 1;
                    loopStart = spans[(size_t) songStepLocal].startBeat;
                    loopEnd = loopStart + juce::jmax (1.0e-6, spans[(size_t) songStepLocal].lengthBeats);
                }
                else
                {
                    songDone = true;   // last section, no repeats left
                }

                over = songDone ? 0.0 : juce::jmin (overBeats, juce::jmax (0.0, loopEnd - loopStart));
            }
        }
        else if (transportLoopFlag.load())
        {
            loopStart = transportLoopStart.load();
            loopEnd = transportLoopEnd.load();

            if (loopEnd <= loopStart)
                loopEnd = totalBeats > loopStart ? totalBeats : loopStart + 1.0;

            if (b1 >= loopEnd)
            {
                wraps = true;
                wrapBeat = loopEnd;
                over = std::fmod (b1 - loopEnd, juce::jmax (1.0e-6, loopEnd - loopStart));
            }
        }

        const double firstRangeEnd = wraps ? wrapBeat : b1;
        const int wrapSample = wraps ? juce::jlimit (0, numSamples, (int) std::llround ((wrapBeat - b0) * samplesPerBeat))
                                     : numSamples;

        // Notes whose start lies in [rangeStart, rangeEnd), placed `sampleBase`
        // samples into the block.
        auto emitEvents = [&] (double rangeStart, double rangeEnd, int sampleBase)
        {
            if (seq == nullptr)
                return;

            int i = juce::jlimit (0, (int) seq->events.size(), transportNextEvent);

            for (; i < (int) seq->events.size(); ++i)
            {
                const auto& e = seq->events[(size_t) i];
                const double startBeat = beatOf (e);

                if (startBeat >= rangeEnd)
                    break;

                if (startBeat < rangeStart || e.track < 0 || e.track >= kNumTracks)
                    continue;

                const double durationBeats = juce::jmax (0.01, e.durationBeats);
                const int offset = juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                                 sampleBase + (int) std::llround ((startBeat - rangeStart) * samplesPerBeat));
                const int durSamples = juce::jmax (1, (int) std::llround (durationBeats * samplesPerBeat));
                const int gt = globalTranspose.load (std::memory_order_relaxed);
                const int midi = juce::jlimit (0, 127, e.midi + gt);
                const float velocity = juce::jlimit (0.0f, 1.0f, (float) e.velocity / 127.0f);
                auto& track = tracks[(size_t) e.track];

                if (! track.transportHasRoom (2))
                    continue;   // never queue a note-on without its note-off

                track.transportMidi (juce::MidiMessage::noteOn (1, midi, velocity), offset);
                track.transportMidi (juce::MidiMessage::noteOff (1, midi), offset + durSamples);
            }

            transportNextEvent = i;
        };

        emitEvents (b0, firstRangeEnd, 0);

        if (wraps)
        {
            aimCursor (loopStart);   // the next pass starts at the loop start
            emitEvents (loopStart, loopStart + over, wrapSample);
        }

        // Drums follow the timeline's drum clips when it has any: this block's
        // beat ranges become (pattern, position) segments, sample-accurate at
        // clip edges, loop wraps and locates. With no drum clips the drum
        // machine keeps its own clock and chain.
        if (seq != nullptr && ! seq->drumClips.empty())
        {
            DrumEngine::TimelineSeg drumSegs[DrumEngine::kMaxTimelineSegs];
            DrumSegment found[DrumEngine::kMaxTimelineSegs];
            int count = 0;

            auto addRange = [&] (double rs, double re, int s0, int s1)
            {
                const int n = computeDrumSegments (seq->drumClips, rs, re, s0, s1, samplesPerBeat,
                                                   found, DrumEngine::kMaxTimelineSegs - count);

                for (int i = 0; i < n; ++i)
                {
                    auto& d = drumSegs[count++];
                    d.pattern = found[i].pattern;
                    d.startSample = found[i].startSample;
                    d.endSample = found[i].endSample;
                    d.startTick = found[i].beatsIntoClip * (double) kDrumPpq;
                }
            };

            // The song end cuts the drums as it cuts everything else.
            const double songEnd = (! wraps && totalBeats > 0.0) ? juce::jmin (firstRangeEnd, totalBeats) : firstRangeEnd;
            const int songEndSample = (songEnd < firstRangeEnd)
                                          ? juce::jlimit (0, wrapSample, (int) std::llround ((songEnd - b0) * samplesPerBeat))
                                          : wrapSample;
            addRange (b0, songEnd, 0, songEndSample);

            if (wraps)
                addRange (loopStart, loopStart + over, wrapSample, numSamples);

            drumEngine.setTimelineBlock (drumSegs, count, tempo);
        }

        // Audio clips play the same beat ranges, cut at the song end. A
        // locate fades the old position out under the new one's fade-in.
        {
            const double songEnd = (! wraps && totalBeats > 0.0) ? juce::jmin (firstRangeEnd, totalBeats) : firstRangeEnd;
            const int endSample = (songEnd < firstRangeEnd)
                                      ? juce::jlimit (0, wrapSample, (int) std::llround ((songEnd - b0) * samplesPerBeat))
                                      : wrapSample;
            constexpr int kWrapRamp = 64;
            const bool locateFade = clipLocateFade && clipFade < endSample;
            const int s0 = locateFade ? clipFade : 0;
            clipSamplesPerBeat = samplesPerBeat;
            clipSpanCount = 0;

            if (locateFade)
                clipSpans[clipSpanCount++] = { 0, clipFade, clipOldBeat, 0, clipFade };

            clipSpans[clipSpanCount++] = { s0, endSample, b0 + (double) s0 / samplesPerBeat,
                                           (locateFade || clipStartFade) ? clipFade : 0, wraps ? kWrapRamp : 0 };

            if (wraps)
            {
                clipSpans[clipSpanCount++] = { wrapSample, numSamples, loopStart, kWrapRamp, 0 };
                blockWrapSample = wrapSample;
            }
        }

        double next = b1;

        if (songDone)
        {
            transportBeatLocal = loopEnd;
            transportBeatAtomic = loopEnd;
            transportSongEnded = true;

            for (auto& t : tracks)
                t.transportAllNotesOff();

            drumEngine.setSequencerPlaying (false);
            transportPlayingFlag = false;
            clipPrevPlaying = false;
            return;
        }
        else if (wraps)
        {
            next = loopStart + over;
        }
        else if (totalBeats > 0.0 && next >= totalBeats && ! transportLoopFlag.load() && ! songPlay)
        {
            transportBeatLocal = totalBeats;
            transportBeatAtomic = totalBeats;
            transportSongEnded = true;

            for (auto& t : tracks)
                t.transportAllNotesOff();

            drumEngine.setSequencerPlaying (false);
            transportPlayingFlag = false;
            clipPrevPlaying = false;
            return;
        }

        transportBeatLocal = next;
        transportBeatAtomic = next;
        clipPrevPlaying = true;
        clipPrevEndBeat = next;
    }

    void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
    {
        // Called on the message thread before the callback starts, but a bounce
        // may still be in flight, and this resizes the same buffers.
        const juce::ScopedLock graphLock (renderLock);
        renderClock.setRendering (true);

        const double sr = device->getCurrentSampleRate();
        const int bs = device->getCurrentBufferSizeSamples();
        currentSampleRate = sr;
        currentBlockSize = bs;

        for (auto& d : delays)
            d.prepare ((int) (sr * 2.0));

        for (auto& d : submixDelays)
            d.prepare ((int) (sr * 2.0));

        drumDelay.prepare ((int) (sr * 2.0));

        for (auto& d : drumSendDelays)
            d.prepare ((int) (sr * 2.0));

        for (auto& d : drumRouteDelays)
            d.prepare ((int) (sr * 2.0));

        for (auto& t : tracks)
            t.prepare (sr, bs);

        drumEngine.prepare (sr, bs);
        drumEngine.setOutputLatencySamples (device->getOutputLatencyInSamples());

        // A recorded take arrives this late against the playhead (input +
        // output path); the take's clip skips it so it lines up.
        deviceLatencyFrames = juce::jmax (0, device->getInputLatencyInSamples() + device->getOutputLatencyInSamples());
        outputLatencyFrames = juce::jmax (0, device->getOutputLatencyInSamples());

        // A device change mid-take ends the take at the old rate.
        if (recWriter != nullptr)
            endAudioTake();
        sampler.prepare (sr);
        prepareGraphBuffers (bs);

        auto m = currentMaster();

        if (m != nullptr)
            for (int i = 0; i < m->numInserts; ++i)
                if (m->inserts[(size_t) i] != nullptr)
                    m->inserts[(size_t) i]->prepare (sr, bs);

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            auto c = currentSubmix (s);

            if (c != nullptr)
                for (int i = 0; i < c->numInserts; ++i)
                    if (c->inserts[(size_t) i] != nullptr)
                        c->inserts[(size_t) i]->prepare (sr, bs);
        }
    }

    void AudioEngine::audioDeviceStopped()
    {
        const juce::ScopedLock graphLock (renderLock);
        renderClock.setRendering (false);

        for (auto& t : tracks)
            t.releaseResources();

        drumEngine.release();

        auto m = currentMaster();

        if (m != nullptr)
            for (int i = 0; i < m->numInserts; ++i)
                if (m->inserts[(size_t) i] != nullptr)
                    m->inserts[(size_t) i]->releaseResources();

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            auto c = currentSubmix (s);

            if (c != nullptr)
                for (int i = 0; i < c->numInserts; ++i)
                    if (c->inserts[(size_t) i] != nullptr)
                        c->inserts[(size_t) i]->releaseResources();
        }
    }

    void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                                        int numInputChannels,
                                                        float* const* outputChannelData,
                                                        int numOutputChannels,
                                                        int numSamples,
                                                        const juce::AudioIODeviceCallbackContext&)
    {
        // Flush denormals to zero for the whole audio callback so quiet tails do
        // not stall the DSP.
        const juce::ScopedNoDenormals noDenormals;

        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);

        if (numOutputChannels < 1 || numSamples <= 0)
            return;

        // An offline bounce (or a device reconfigure) owns the graph right now.
        // The outputs are already cleared, so bail out to silence rather than
        // block the audio thread or run processBlock concurrently with it.
        const juce::ScopedTryLock graphLock (renderLock);

        if (! graphLock.isLocked())
        {
            // Fade the last rendered block out over ~3 ms instead of cutting to
            // silence, so a save / plugin restore that holds the graph lock does
            // not click. With no usable previous block, stay silent.
            const float rampLen = juce::jmax (1.0f, (float) sampleRate() * 0.003f);
            const int usable = juce::jmin (numSamples, mixBuffer.getNumSamples());
            const int usableCh = juce::jmin (numOutputChannels, mixBuffer.getNumChannels());

            if (graphGain > 0.0f && usable > 0 && usableCh > 0)
            {
                const float from = graphGain;
                const float to = juce::jmax (0.0f, graphGain - (float) usable / rampLen);

                for (int ch = 0; ch < usableCh; ++ch)
                    if (outputChannelData[ch] != nullptr)
                    {
                        juce::FloatVectorOperations::copy (outputChannelData[ch],
                                                           mixBuffer.getReadPointer (ch), usable);

                        float* dst = outputChannelData[ch];
                        const float inc = (to - from) / (float) usable;
                        float gg = from;

                        for (int i = 0; i < usable; ++i)
                        {
                            dst[i] *= gg;
                            gg += inc;
                        }
                    }

                graphGain = to;
            }

            return;
        }

        const float fadeInFrom = graphGain;
        const bool fadingIn = graphGain < 1.0f;

        // Contract: prepareGraphBuffers sized mixBuffer for this block size.
        // Growth here means a block bigger than prepared -- handled (once),
        // flagged in debug.
        jassert (numSamples <= graphBlockCapacity);

        mixBuffer.setSize (juce::jmin (2, numOutputChannels), numSamples, false, false, true);
        mixBuffer.clear();

        // Advance the live song transport and hand this block's note events to
        // the tracks before the graph drains them.
        scheduleTransport (numSamples);

        // A timeline audio take records the input for the same block.
        writeAudioTake (inputChannelData, numInputChannels, numSamples);

        renderGraph (mixBuffer, numSamples);

        // Metronome click (live only, not in an offline bounce).
        renderMetronome (mixBuffer, numSamples);

        // Sampler input: records the chosen input pair (or this mix, when
        // resampling) and adds the monitored input to the output.
        sampler.process (inputChannelData, numInputChannels, mixBuffer, numSamples);

        if (mixBuffer.getMagnitude (0, numSamples) > 1.0e-5f)
            lastAudibleMs.store (juce::Time::getMillisecondCounter(), std::memory_order_relaxed);

        // Fade back in after the graph lock was held (see the lock-failure path).
        if (fadingIn)
        {
            const float rampLen = juce::jmax (1.0f, (float) sampleRate() * 0.003f);
            const float to = juce::jmin (1.0f, fadeInFrom + (float) numSamples / rampLen);

            for (int ch = 0; ch < mixBuffer.getNumChannels(); ++ch)
                mixBuffer.applyGainRamp (ch, 0, numSamples, fadeInFrom, to);

            graphGain = to;
        }

        for (int ch = 0; ch < numOutputChannels; ++ch)
        {
            if (outputChannelData[ch] == nullptr)
                continue;

            const int src = juce::jmin (ch, mixBuffer.getNumChannels() - 1);
            juce::FloatVectorOperations::copy (outputChannelData[ch],
                                               mixBuffer.getReadPointer (src),
                                               numSamples);
        }

        // This block is done with whatever chains it borrowed.
        renderClock.blockCompleted();
    }

    namespace
    {
        // Deterministic safety soft-limiter: transparent at or below ~-0.4 dBFS,
        // asymptotic to 0 dBFS above it. Guards the master bus (and the device)
        // from hard-clip on dense FM/drum mixes without colouring normal level.
        inline float softLimit (float x) noexcept
        {
            constexpr float t = 0.98f;
            const float a = std::fabs (x);

            if (a <= t)
                return x;

            const float shaped = t + (1.0f - t) * std::tanh ((a - t) / (1.0f - t));
            return std::copysign (shaped, x);
        }
    }

    void AudioEngine::renderGraph (juce::AudioBuffer<float>& mix, int numSamples, int soloChannelOverride,
                                   bool applyMaster)
    {
        // Borrow every channel's chain once, up front: the latency pass, the
        // source render and the insert pass must all describe one snapshot.
        for (auto& t : tracks)
            t.beginRenderBlock();

        // Same for the master/submix group buses: their latency and their
        // processing are read in two different passes of this render.
        borrowGroupChains();

        // Release the borrow on every exit path (including a throw from
        // third-party plugin code) so nothing later dereferences a stale,
        // already-collected snapshot.
        const juce::ScopeGuard releaseBorrows { [this]
        {
            releaseGroupChains();

            for (auto& t : tracks)
                t.endRenderBlock();
        } };

        // Solo state that a full mix would see, independent of a per-track stem
        // override. A keyed duck must read the same key signal in a stem as it
        // does in the full mix, or the stems stop summing back to it.
        const bool realAnySolo = [this]
        {
            for (const auto& t : tracks)
                if (t.solo.load())
                    return true;

            return false;
        }();

        const bool anySolo = soloChannelOverride >= 0 || realAnySolo;

        // Which channels are audible this render: solo isolation, a per-track
        // stem, or the drum-only stems (which silence every channel).
        const bool drumOnlyStem = isDrumOnlyStem (soloChannelOverride);
        bool audible[kNumTracks] = {};

        for (int t = 0; t < kNumTracks; ++t)
            audible[t] = drumOnlyStem
                             ? false
                             : (soloChannelOverride >= 0 ? (t == soloChannelOverride)
                                                         : (! anySolo || tracks[(size_t) t].solo.load()));

        // Track-keyed ducks whose key track is inaudible only because this is a
        // per-track stem (`audible[t]` false but the full mix would play it).
        // Those are processed for their post-insert key without being routed.
        bool keyTracks[kNumTracks] = {};

        for (const auto& t : tracks)
        {
            if (t.duckDepthDb.load() <= 0.0f)
                continue;

            const int kt = t.duckKeyTrack.load();

            if (kt >= 0 && kt < kNumTracks && (! realAnySolo || tracks[(size_t) kt].solo.load()))
                keyTracks[kt] = true;
        }

        // Any armed drum-keyed duck needs the machine to run (keys only) even
        // when the drum bus itself is not in this render.
        bool drumKeysNeeded = false;

        for (const auto& t : tracks)
        {
            const int kd = t.duckKey.load();

            if (t.duckDepthDb.load() > 0.0f && kd >= 0 && kd < kDrumChannelCount)
            {
                drumKeysNeeded = true;
                break;
            }
        }

        // Phase A: render each channel's own instrument / synth into its bus,
        // and the timeline's audio clips for this block.
        renderGraphSources (numSamples);
        renderGraphAudioClips (numSamples);

        // Delay compensation for this block, and the submix buses cleared and
        // ready to receive (drums add sends into them below).
        const GraphLatency lat = computeGraphLatencyValues();
        prepareSubmixBuffers (numSamples);

        // The drum keys are per-block: clear the lanes some duck reads up front
        // so a render that does not run the machine (a soloed mix, or a stem
        // with no drum key) reads silence rather than last block's transient.
        for (const auto& t : tracks)
        {
            const int kd = t.duckKey.load();

            if (t.duckDepthDb.load() > 0.0f && kd >= 0 && kd < kDrumChannelCount
                && kd < duckKeys.getNumChannels())
                duckKeys.clear (kd, 0, numSamples);
        }

        // Drums are omitted from per-track stems (soloChannelOverride >= 0),
        // unless a drum-keyed duck needs the pattern for its key. A track solo
        // isolates the mix, so it silences the drum machine too -- otherwise
        // "solo" would leave the drums playing over the soloed channel.
        const bool perTrackStem = soloChannelOverride >= 0;
        const bool drumsInThisRender = soloChannelOverride < 0 && ! realAnySolo;

        if (drumsInThisRender)
            renderGraphDrums (numSamples, soloChannelOverride, lat.submixInMax, lat.masterMax, false);
        else if (perTrackStem && drumKeysNeeded)
            renderGraphDrums (numSamples, soloChannelOverride, lat.submixInMax, lat.masterMax, true);

        // Phase B, pass 1: inserts into every audible channel's output buffer
        // (and any inaudible track used as a duck key).
        renderGraphChannelInserts (numSamples, audible, keyTracks);

        // Phase B, pass 2: duck then route (with the track-key snapshot).
        renderGraphDuckAndRoute (mix, numSamples, lat, audible, keyTracks);

        // Phase C: submix group buses.
        renderGraphSubmixes (mix, numSamples, lat);

        if (drumsInThisRender)
            for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                mix.addFrom (ch, 0, drumBuffer, juce::jmin (ch, 1), 0, numSamples);

        if (applyMaster)
        {
            processMaster (mix, numSamples);

            const float rawMaster = masterGain.load();
            const float masterTarget = std::isfinite (rawMaster) ? rawMaster : 0.0f;

            // Ramp the master fader across the block (see processSubmix); a step
            // here clicks on any fader move.
            if (! masterRampPrimed)
            {
                masterRamp = masterTarget;
                masterRampPrimed = true;
            }

            for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                mix.applyGainRamp (ch, 0, numSamples, masterRamp, masterTarget);

            masterRamp = masterTarget;

            // Safety limiter so a hot mix cannot hard-clip at the device.
            for (int ch = 0; ch < mix.getNumChannels(); ++ch)
            {
                auto* d = mix.getWritePointer (ch);

                for (int i = 0; i < numSamples; ++i)
                    d[i] = softLimit (d[i]);
            }
        }
    }

    int AudioEngine::resolveOwnerChannel (int t) const noexcept
    {
        int c = tracks[(size_t) t].sourceChannel.load();

        for (int guard = 0; c >= 0 && c < kNumTracks && guard < kNumTracks; ++guard)
        {
            const int next = tracks[(size_t) c].sourceChannel.load();

            if (next < 0)
                return c;

            c = next;
        }

        return t;
    }

    AudioEngine::GraphLatency AudioEngine::computeGraphLatencyValues() const noexcept
    {
        GraphLatency lat;

        // Latency per channel = (resolved) source instrument latency + inserts.
        for (int t = 0; t < kNumTracks; ++t)
        {
            const int owner = resolveOwnerChannel (t);
            const int instLat = owner != t || tracks[(size_t) t].sourceChannel.load() < 0
                                    ? tracks[(size_t) owner].instrumentLatencySamples()
                                    : tracks[(size_t) t].instrumentLatencySamples();
            const int insertLat = tracks[(size_t) t].totalLatencySamples()
                                    - tracks[(size_t) t].instrumentLatencySamples();
            lat.channel[t] = instLat + insertLat;
        }

        for (int t = 0; t < kNumTracks; ++t)
        {
            const int ob = tracks[(size_t) t].outputBus.load();

            if (ob >= 0 && ob < kNumSubmixes)
                lat.submixInMax[ob] = juce::jmax (lat.submixInMax[ob], lat.channel[t]);
        }

        for (int s = 0; s < kNumSubmixes; ++s)
            lat.submixLatency[s] = lat.submixInMax[s] + submixInsertLatency (s);

        for (int t = 0; t < kNumTracks; ++t)
            if (tracks[(size_t) t].outputBus.load() < 0)
                lat.masterMax = juce::jmax (lat.masterMax, lat.channel[t]);

        for (int s = 0; s < kNumSubmixes; ++s)
            lat.masterMax = juce::jmax (lat.masterMax, lat.submixLatency[s]);

        return lat;
    }

    void AudioEngine::prepareSubmixBuffers (int numSamples)
    {
        for (int s = 0; s < kNumSubmixes; ++s)
        {
            // Against the prepared capacity: a short block shrinks the buffer
            // in place, so getNumSamples() is not the limit.
            jassert (numSamples <= graphBlockCapacity);
            submixBuffers[(size_t) s].setSize (2, numSamples, false, false, true);
            submixBuffers[(size_t) s].clear();
        }
    }

    void AudioEngine::renderGraphSources (int numSamples)
    {
        // Channels acting as returns have no source of their own; drop their
        // buses so nothing can read stale audio from them.
        for (int t = 0; t < kNumTracks; ++t)
        {
            if (tracks[(size_t) t].sourceChannel.load() < 0)
                tracks[(size_t) t].renderSource (numSamples);
            else
                tracks[(size_t) t].clearBuses();
        }
    }

    void AudioEngine::renderGraphAudioClips (int numSamples)
    {
        for (auto& t : clipTouched)
            t = false;

        if (clipSpanCount <= 0)
            return;

        const AudioClipSet* set = bouncing.load() ? bounceClipSet : audioClipSet.live();

        if (set == nullptr || set->clips.empty())
            return;

        jassert (numSamples <= graphBlockCapacity);

        for (auto& b : clipBuffers)
        {
            b.setSize (2, numSamples, false, false, true);
            b.clear();
        }

        const double sr = currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0;
        const int missed = renderAudioClips (*set, clipSpans, clipSpanCount, clipSamplesPerBeat, sr,
                                             clipBuffers.data(), clipTouched, kNumTracks);

        if (missed > 0)
            clipUnderruns.fetch_add (missed, std::memory_order_relaxed);
    }

    void AudioEngine::renderGraphChannelInserts (int numSamples, const bool* audible, const bool* keyTracks)
    {
        // sourceView is hoisted and reused via referToBusBuffer (pointer
        // semantics, no copy): the previous per-channel value assignment was a
        // deep AudioBuffer copy -- malloc+memcpy on the audio thread per block.
        juce::AudioBuffer<float> sourceView;

        for (int t = 0; t < kNumTracks; ++t)
        {
            // An audible channel, or an inaudible one kept only so a keyed duck
            // on a per-track stem can read its post-insert signal.
            if (! audible[t] && ! (keyTracks != nullptr && keyTracks[t]))
                continue;

            const int owner = resolveOwnerChannel (t);
            const int sb = tracks[(size_t) t].sourceBus.load();
            const juce::AudioBuffer<float>* source = nullptr;

            if (tracks[(size_t) t].sourceChannel.load() < 0)
            {
                if (tracks[(size_t) t].referToBusBuffer (sb, sourceView))
                    source = &sourceView;
            }
            else if (owner >= 0 && owner < kNumTracks)
            {
                if (tracks[(size_t) owner].referToBusBuffer (sb, sourceView))
                    source = &sourceView;
            }

            // Timeline audio clips on this channel join its source ahead of
            // the inserts, so they get the channel's plugins, fader and sends.
            if (clipTouched[t])
            {
                clipMixScratch.setSize (2, numSamples, false, false, true);
                clipMixScratch.clear();

                if (source != nullptr && source->getNumSamples() >= numSamples)
                    for (int ch = 0; ch < juce::jmin (2, source->getNumChannels()); ++ch)
                        clipMixScratch.addFrom (ch, 0, *source, ch, 0, numSamples);

                for (int ch = 0; ch < 2; ++ch)
                    clipMixScratch.addFrom (ch, 0, clipBuffers[(size_t) t], ch, 0, numSamples);

                source = &clipMixScratch;
            }

            tracks[(size_t) t].processChannel (source, channelOutBuffers[(size_t) t], numSamples);
        }
    }

    void AudioEngine::renderGraphDrums (int numSamples, int soloChannelOverride,
                                        const int* submixInMax, int masterMax, bool keysOnly)
    {
        jassert (numSamples <= graphBlockCapacity);
        drumBuffer.setSize (2, numSamples, false, false, true);
        drumBuffer.clear();

        for (auto& b : drumSendBuffers)
        {
            b.setSize (2, numSamples, false, false, true);
            b.clear();
        }

        for (auto& b : drumRouteBuffers)
        {
            b.setSize (2, numSamples, false, false, true);
            b.clear();
        }

        DrumRenderTap tap;
        tap.onlyChannel = drumChannelOfStem (soloChannelOverride);
        tap.keys = &duckKeys;

        for (const auto& t : tracks)
        {
            const int key = t.duckKey.load();

            if (key >= 0 && key < kDrumChannelCount && t.duckDepthDb.load() > 0.0f)
                tap.keyMask |= (1u << key);
        }

        DrumChannelRoutes routes;
        routes.sums = drumRouteBuffers.data();
        routes.numSums = kNumSubmixes;
        // keysOnly: run the machine to fill `tap.keys`, but neither the bus nor
        // the sends/routes may reach the mix (this is a per-track stem).
        drumEngine.render (drumBuffer, numSamples,
                           keysOnly ? nullptr : &drumSendBuffers,
                           &tap,
                           keysOnly ? nullptr : &routes);

        if (keysOnly)
            return;

        for (int k = 0; k < 2 && k < kNumSubmixes; ++k)
        {
            drumSendDelays[(size_t) k].process (drumSendBuffers[(size_t) k], numSamples, submixInMax[k]);
            submixBuffers[(size_t) k].addFrom (0, 0, drumSendBuffers[(size_t) k], 0, 0, numSamples);
            submixBuffers[(size_t) k].addFrom (1, 0, drumSendBuffers[(size_t) k], 1, 0, numSamples);
        }

        // Routed drum channels join their submix with the same input-delay
        // treatment as the pad sends, so they line up with track content.
        for (int s = 0; s < kNumSubmixes; ++s)
        {
            drumRouteDelays[(size_t) s].process (drumRouteBuffers[(size_t) s], numSamples, submixInMax[s]);
            submixBuffers[(size_t) s].addFrom (0, 0, drumRouteBuffers[(size_t) s], 0, 0, numSamples);
            submixBuffers[(size_t) s].addFrom (1, 0, drumRouteBuffers[(size_t) s], 1, 0, numSamples);
        }

        drumDelay.process (drumBuffer, numSamples, masterMax);
    }

    void AudioEngine::renderGraphDuckAndRoute (juce::AudioBuffer<float>& mix, int numSamples,
                                               const GraphLatency& lat, const bool* audible,
                                               const bool* keyTracks)
    {
        const int* channelLatency = lat.channel;

        // Snapshot the track keys: post-insert, pre-duck mono of every track
        // some duck reads this block. A key track that a per-track stem kept
        // alive (`keyTracks`) is read here too, so the stem's duck matches the
        // full mix. An inaudible key track contributes silence, never stale
        // audio from an earlier block.
        for (int k = 0; k < kNumTracks; ++k)
        {
            bool needed = false;

            for (const auto& t : tracks)
            {
                if (t.duckKeyTrack.load() == k && t.duckDepthDb.load() > 0.0f)
                {
                    needed = true;
                    break;
                }
            }

            if (! needed)
                continue;

            trackKeys.clear (k, 0, numSamples);

            if ((audible[k] || (keyTracks != nullptr && keyTracks[k]))
                && channelOutBuffers[(size_t) k].getNumChannels() > 0)
            {
                trackKeys.addFrom (k, 0, channelOutBuffers[(size_t) k], 0, 0, numSamples, 0.5f);

                if (channelOutBuffers[(size_t) k].getNumChannels() > 1)
                    trackKeys.addFrom (k, 0, channelOutBuffers[(size_t) k], 1, 0, numSamples, 0.5f);
            }
        }

        // Sidechain ducking. A drum key is the undelayed drum signal and the
        // gain is delayed by this channel's latency, as before. A track key is
        // that track's post-insert output, which already carries its own
        // insert latency, so the gain only needs the difference. That
        // difference is `channelLatency[t] - channelLatency[keyTrack]`; when
        // the key track is more latent this is negative, and a gain lane can
        // only be delayed, not advanced, so it is floored at 0 and the dip
        // lands up to that many samples late. Making it exact needs a
        // graph-wide pre-roll, not a longer delay line. No key produced this
        // block (the machine has no pattern, no depth) and the ducker releases;
        // a per-track stem now produces the keys it needs above. When both keys
        // are set, the track key wins.
        const auto duckKeyFor = [&] (int t) -> const float*
        {
            const auto& tr = tracks[(size_t) t];

            if (tr.duckDepthDb.load() <= 0.0f)
                return nullptr;

            const int kt = tr.duckKeyTrack.load();

            if (kt >= 0 && kt < kNumTracks)
                return trackKeys.getReadPointer (kt);

            const int kd = tr.duckKey.load();

            if (kd >= 0 && kd < kDrumChannelCount)
                return duckKeys.getReadPointer (kd);

            return nullptr;
        };

        const auto duckDelayFor = [&] (int t)
        {
            const int kt = tracks[(size_t) t].duckKeyTrack.load();

            if (kt >= 0 && kt < kNumTracks)
                return juce::jmax (0, channelLatency[t] - channelLatency[kt]);

            return channelLatency[t];
        };

        // A configured ducker runs even when its key is missing (a stem
        // render): the null key releases the envelope, exactly as before.
        const auto duckArmed = [&] (int t)
        {
            const auto& tr = tracks[(size_t) t];

            if (tr.duckDepthDb.load() <= 0.0f)
                return false;

            const int kt = tr.duckKeyTrack.load();

            if (kt >= 0 && kt < kNumTracks)
                return true;

            const int kd = tr.duckKey.load();
            return kd >= 0 && kd < kDrumChannelCount;
        };

        // Phase B, pass 2: duck, then route.
        for (int t = 0; t < kNumTracks; ++t)
        {
            if (! audible[t])
            {
                // Keep a hidden track's ducker running on this block's key,
                // so unmuting it does not replay a stale envelope.
                if (duckArmed (t))
                    tracks[(size_t) t].idleDuck (duckKeyFor (t), numSamples, duckDelayFor (t));

                continue;
            }

            if (duckArmed (t))
                tracks[(size_t) t].applyDuck (duckKeyFor (t), channelOutBuffers[(size_t) t], numSamples, duckDelayFor (t));

            const int ob = tracks[(size_t) t].outputBus.load();

            if (ob >= 0 && ob < kNumSubmixes)
            {
                delays[(size_t) t].process (channelOutBuffers[(size_t) t], numSamples,
                                            juce::jmax (0, lat.submixInMax[ob] - channelLatency[t]));
                submixBuffers[(size_t) ob].addFrom (0, 0, channelOutBuffers[(size_t) t], 0, 0, numSamples);
                submixBuffers[(size_t) ob].addFrom (1, 0, channelOutBuffers[(size_t) t], 1, 0, numSamples);
            }
            else
            {
                delays[(size_t) t].process (channelOutBuffers[(size_t) t], numSamples,
                                            juce::jmax (0, lat.masterMax - channelLatency[t]));

                const int mixChannels = mix.getNumChannels();

                for (int ch = 0; ch < mixChannels; ++ch)
                    mix.addFrom (ch, 0, channelOutBuffers[(size_t) t], ch, 0, numSamples);
            }
        }
    }

    void AudioEngine::renderGraphSubmixes (juce::AudioBuffer<float>& mix, int numSamples,
                                           const GraphLatency& lat)
    {
        for (int s = 0; s < kNumSubmixes; ++s)
        {
            processSubmix (s, submixBuffers[(size_t) s], numSamples);
            submixDelays[(size_t) s].process (submixBuffers[(size_t) s], numSamples,
                                              juce::jmax (0, lat.masterMax - lat.submixLatency[s]));

            const int mixChannels = mix.getNumChannels();

            for (int ch = 0; ch < mixChannels; ++ch)
                mix.addFrom (ch, 0, submixBuffers[(size_t) s], ch, 0, numSamples);
        }
    }

    int AudioEngine::masterLatencySamples() const
    {
        // Outside a render block this reads the atomic live pointers (the export
        // worker must not copy RtPublisher::active, which races publication) and
        // no block is active while the bounce holds renderLock, so the snapshot
        // cannot be reclaimed mid-read.
        return computeGraphLatencyValues().masterMax;
    }

    void AudioEngine::panic()
    {
        for (auto& t : tracks)
            t.allNotesOff();
    }

    void AudioEngine::handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& message)
    {
        midiActivityTicks.fetch_add (1, std::memory_order_relaxed);

        // Only touch the lock when the source actually changes; the common case
        // is a single device delivering every message.
        if (source != nullptr && source != lastMidiSource.load (std::memory_order_relaxed))
        {
            lastMidiSource.store (source, std::memory_order_relaxed);
            const juce::SpinLock::ScopedLockType sl (midiSourceLock);
            lastMidiSourceName = source->getName();
        }

        if (midiFilter && midiFilter (message))
            return;

        // The drum channel (10, as MIDI export writes it): notes play pads by
        // each pad's Pad note, so an exported .mid, an external sequencer or a
        // generic pad controller drives the same pads the program says. (A
        // mapped controller's pads were consumed by midiFilter above.)
        if (message.getChannel() == 10 && (message.isNoteOn() || message.isNoteOff()) && ! bouncing.load())
        {
            if (const int pad = drumEngine.padForNote (message.getNoteNumber()); pad >= 0)
            {
                if (message.isNoteOn())
                {
                    const float velocity = message.getFloatVelocity();
                    const double hitMs = juce::Time::getMillisecondCounterHiRes();
                    drumEngine.triggerPadFromMidi (pad, velocity);

                    // Recording writes patterns, which belong to the message thread.
                    juce::MessageManager::callAsync ([this, pad, velocity, hitMs]
                    {
                        drumEngine.recordHit (pad, velocity, hitMs);
                    });
                }
                else
                {
                    drumEngine.releasePadFromMidi (pad);
                }

                return;
            }
        }

        // Drum-channel aftertouch rides the repeat velocity of held pads.
        if (message.getChannel() == 10 && ! bouncing.load())
        {
            if (message.isAftertouch())
            {
                if (const int pad = drumEngine.padForNote (message.getNoteNumber()); pad >= 0)
                {
                    drumEngine.setRepeatPressure (pad, (float) message.getAfterTouchValue() / 127.0f);
                    return;
                }
            }
            else if (message.isChannelPressure())
            {
                drumEngine.setRepeatPressure (-1, (float) message.getChannelPressureValue() / 127.0f);
                return;
            }
        }

        const int target = liveTargetTrack.load();

        if (! bouncing.load() && juce::isPositiveAndBelow (target, kNumTracks))
        {
            auto msg = message;
            // Global transpose: shift note on/off by globalTranspose.
            if (msg.isNoteOn() || msg.isNoteOff())
            {
                int n = msg.getNoteNumber() + globalTranspose.load (std::memory_order_relaxed);
                if (n < 0 || n > 127)
                    return;
                if (msg.isNoteOn())
                    msg = juce::MidiMessage::noteOn (msg.getChannel(), n, msg.getFloatVelocity());
                else
                    msg = juce::MidiMessage::noteOff (msg.getChannel(), n);
            }
            tracks[(size_t) target].postMidi (msg, 0);

            // Arrangement recording: capture the note on the song timeline.
            const int recTrack = juce::jlimit (0, kNumTracks - 1, target);

            if (msg.isNoteOn())
                recordMidiNoteOn (recTrack, msg.getNoteNumber(), msg.getVelocity());
            else if (msg.isNoteOff())
                recordMidiNoteOff (msg.getNoteNumber());
        }

        if (onLiveMidi)
            juce::MessageManager::callAsync ([this, message]
            {
                if (onLiveMidi)
                    onLiveMidi (message);
            });
    }

    juce::String AudioEngine::getLastMidiInputName() const
    {
        const juce::SpinLock::ScopedLockType sl (midiSourceLock);
        return lastMidiSourceName;
    }

    std::unique_ptr<juce::XmlElement> AudioEngine::createProjectState() const
    {
        // getStateInformation runs inside third-party plugin code. Serialising
        // while the audio thread is inside processBlock is forbidden by the VST3
        // spec, so the graph is held still for the read (the audio callback
        // try-locks and outputs silence on contention).
        const juce::ScopedLock graphLock (renderLock);

        auto project = std::make_unique<juce::XmlElement> ("project");
        project->setAttribute ("version", kProjectFormatVersion);

        for (int i = 0; i < kNumTracks; ++i)
        {
            const auto& t = tracks[(size_t) i];
            auto* tx = project->createNewChildElement ("track");
            tx->setAttribute ("index", i);
            tx->setAttribute ("gain", (double) t.gain.load());
            tx->setAttribute ("pan", (double) t.pan.load());
            tx->setAttribute ("mute", t.mute.load());
            tx->setAttribute ("solo", t.solo.load());
            tx->setAttribute ("name", t.name);
            tx->setAttribute ("sourceChannel", t.sourceChannel.load());

            // Pitch: track scope + instrument scope (global lives under <pitch>).
            auto ts = t.trackPitchStack();
            tx->setAttribute ("transpose", ts.transpose);
            tx->setAttribute ("pitchCents", (double) ts.pitchCents);
            tx->setAttribute ("tuningHz", (double) ts.tuningHz);
            auto is = t.instrumentPitchStack();
            tx->setAttribute ("instTranspose", is.transpose);
            tx->setAttribute ("instPitchCents", (double) is.pitchCents);
            tx->setAttribute ("instTuningHz", (double) is.tuningHz);

            if (t.duckKey.load() >= 0 || t.duckKeyTrack.load() >= 0)
            {
                tx->setAttribute ("duckKey", t.duckKey.load());
                tx->setAttribute ("duckKeyTrack", t.duckKeyTrack.load());
                tx->setAttribute ("duckDepth", (double) t.duckDepthDb.load());
                tx->setAttribute ("duckThreshold", (double) t.duckThresholdDb.load());
                tx->setAttribute ("duckAttack", (double) t.duckAttackMs.load());
                tx->setAttribute ("duckRelease", (double) t.duckReleaseMs.load());
            }
            tx->setAttribute ("sourceBus", t.sourceBus.load());
            tx->setAttribute ("outputBus", t.outputBus.load());

            {
                const auto patch = t.synthPatch();
                auto* sx = tx->createNewChildElement ("synth");
                sx->setAttribute ("name", juce::String (patch.name));
                sx->setAttribute ("patch", juce::String (patch.serialize()));
                sx->setAttribute ("mod", juce::String (t.synthModConfig().serialize()));
            }

            if (auto* slot = t.instrumentSlot())
                if (auto xml = slot->stateToXml())
                    tx->addChildElement (xml.release());

            auto* inserts = tx->createNewChildElement ("inserts");

            for (int s = 0; s < t.numInserts(); ++s)
                if (auto* slot = t.insertSlot (s))
                    if (auto xml = slot->stateToXml())
                        inserts->addChildElement (xml.release());
        }

        auto* master = project->createNewChildElement ("master");
        master->setAttribute ("gain", (double) masterGain.load());

        // Global pitch scope.
        auto* pitchXml = project->createNewChildElement ("pitch");
        auto g = globalPitchStack();
        pitchXml->setAttribute ("transpose", g.transpose);
        pitchXml->setAttribute ("pitchCents", (double) g.pitchCents);
        pitchXml->setAttribute ("tuningHz", (double) g.tuningHz);
        auto m = currentMaster();

        if (m != nullptr)
            for (int i = 0; i < m->numInserts; ++i)
                if (m->inserts[(size_t) i] != nullptr)
                    if (auto xml = m->inserts[(size_t) i]->stateToXml())
                        master->addChildElement (xml.release());

        auto* submixes = project->createNewChildElement ("submixes");

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            auto* sx = submixes->createNewChildElement ("submix");
            sx->setAttribute ("index", s);
            sx->setAttribute ("gain", (double) submixGain[(size_t) s].load());
            sx->setAttribute ("pan", (double) submixPan[(size_t) s].load());

            auto c = currentSubmix (s);

            if (c != nullptr)
                for (int i = 0; i < c->numInserts; ++i)
                    if (c->inserts[(size_t) i] != nullptr)
                        if (auto xml = c->inserts[(size_t) i]->stateToXml())
                            sx->addChildElement (xml.release());
        }

        return project;
    }

    bool AudioEngine::restoreSlot (const juce::XmlElement& xml,
                                   std::shared_ptr<juce::AudioPluginInstance>& instanceOut,
                                   juce::PluginDescription& descriptionOut)
    {
        if (pluginHost == nullptr)
            return false;

        const auto found = pluginHost->findByID (xml.getStringAttribute ("id"));

        if (! found.has_value())
            return false;

        try
        {
            juce::String error;
            auto instance = formats.createPluginInstance (*found,
                                                          currentSampleRate.load(),
                                                          currentBlockSize.load(),
                                                          error);

            if (instance == nullptr)
                return false;

            instanceOut = std::shared_ptr<juce::AudioPluginInstance> (std::move (instance));
            descriptionOut = *found;
            return true;
        }
        catch (...)
        {
            // Third-party construction threw: skip the slot rather than
            // unwinding into the message loop.
            return false;
        }
    }

    AudioEngine::ProjectLoadResult AudioEngine::applyProjectState (const juce::XmlElement& project)
    {
        if (! project.hasTagName ("project"))
            return ProjectLoadResult::notAProject;

        // Reject-forward: a project written by a newer build may use fields
        // this one doesn't understand. Refuse before touching any state so the
        // user is not left with a half-loaded project. Older/absent versions
        // are treated as compatible (there is only v1 so far); future schema
        // changes add a migration branch keyed on this number.
        const int version = project.getIntAttribute ("version", kProjectFormatVersion);

        if (version > kProjectFormatVersion)
            return ProjectLoadResult::tooNew;

        // Any in-flight restore from a previous project is now stale: the
        // generation bump makes its callback drop the instance instead of
        // applying it over this project.
        ++projectLoadGeneration;
        pendingLoads.clear();
        projectLoadIssues.clear();

        // A slot whose plugin is not in the catalogue cannot ever instantiate,
        // so its failure is known before the async queue starts. Record it now
        // (the slot is simply left empty) and only queue what can load.
        const auto queueSlot = [this] (int kind, int track, int submix,
                                       const juce::String& id, const juce::String& xml)
        {
            juce::String label = "unknown plugin";

            if (auto parsed = juce::parseXML (xml))
                if (parsed->getStringAttribute ("name").isNotEmpty())
                    label = parsed->getStringAttribute ("name");

            if (pluginHost == nullptr || ! pluginHost->findByID (id).has_value())
            {
                projectLoadIssues.add (label + " (not installed)");
                return;
            }

            pendingLoads.push_back ({ kind, track, submix, id, xml });
        };

        // A project replaces the whole mixer: reset every track first so a file
        // that omits a track cannot leave the previous project's gain, routing,
        // instrument or inserts in place.
        for (int i = 0; i < kNumTracks; ++i)
        {
            auto& t = tracks[(size_t) i];
            t.gain = 1.0f;
            t.pan = 0.5f;
            t.mute = false;
            t.solo = false;
            t.name = "Channel " + juce::String (i + 1);
            t.sourceChannel = -1;
            t.sourceBus = 0;
            t.outputBus = -1;
            t.setPitch (0, 0.0f, 440.0f);
            t.setInstrumentPitch (0, 0.0f, 440.0f);
            t.setSynthPatch (fm::FMPatch {});
            t.setSynthModConfig (fm::ModConfig {});
            t.clearInstrument();

            while (t.numInserts() > 0)
                t.removeInsert (0);

            t.clearSynthHistory();
        }

        // Global pitch reset; restored below from <pitch> if present (v3).
        setGlobalPitch (0, 0.0f, 440.0f);

        // Empty the chains first so stale plugins are gone before the async load.
        publishMaster (std::make_shared<InsertChain>());

        for (int s = 0; s < kNumSubmixes; ++s)
        {
            submixGain[(size_t) s] = 1.0f;
            submixPan[(size_t) s] = 0.5f;
            publishSubmix (s, std::make_shared<InsertChain>());
        }

        for (auto* tx : project.getChildWithTagNameIterator ("track"))
        {
            const int i = tx->getIntAttribute ("index", -1);

            if (! juce::isPositiveAndBelow (i, kNumTracks))
                continue;

            auto& t = tracks[(size_t) i];
            t.gain = (float) tx->getDoubleAttribute ("gain", 1.0);
            t.pan = (float) tx->getDoubleAttribute ("pan", 0.5);
            t.mute = tx->getBoolAttribute ("mute", false);
            t.solo = tx->getBoolAttribute ("solo", false);

            // Pitch (v3): clamp via setPitch; absent attrs = defaults.
            t.setPitch ((int) tx->getIntAttribute ("transpose", 0),
                        (float) tx->getDoubleAttribute ("pitchCents", 0.0),
                        (float) tx->getDoubleAttribute ("tuningHz", 440.0));
            // Instrument pitch is restored after async instantiate via stored attrs on tx;
            // applied immediately to a placeholder slot if present, else queued in pitch xml below.
            t.setInstrumentPitch ((int) tx->getIntAttribute ("instTranspose", 0),
                                  (float) tx->getDoubleAttribute ("instPitchCents", 0.0),
                                  (float) tx->getDoubleAttribute ("instTuningHz", 440.0));
            const auto name = tx->getStringAttribute ("name");

            if (name.isNotEmpty())
                t.name = name;

            t.sourceChannel = tx->getIntAttribute ("sourceChannel", -1);

            // Untrusted input: setDuck clamps every field and drops bad keys.
            // Older projects have no duckKeyTrack attribute; it defaults off.
            DuckSettings duck;
            duck.keyChannel = tx->getIntAttribute ("duckKey", -1);
            duck.keyTrack = tx->getIntAttribute ("duckKeyTrack", -1);
            duck.depthDb = (float) tx->getDoubleAttribute ("duckDepth", 0.0);
            duck.thresholdDb = (float) tx->getDoubleAttribute ("duckThreshold", -30.0);
            duck.attackMs = (float) tx->getDoubleAttribute ("duckAttack", 5.0);
            duck.releaseMs = (float) tx->getDoubleAttribute ("duckRelease", 100.0);
            t.setDuck (duck);
            // sourceBus indexes a channel pair inside the owner's instrument
            // buffer; a negative or overflowing value must never reach the
            // audio thread (Track::referToBusBuffer also re-checks).
            t.sourceBus = juce::jlimit (0, Track::kMaxMultiOutChannels / 2 - 1,
                                        tx->getIntAttribute ("sourceBus", 0));
            t.outputBus = tx->getIntAttribute ("outputBus", -1);

            // Clamp routing: no self-source, no out-of-range destination.
            if (t.sourceChannel.load() < 0 || t.sourceChannel.load() >= kNumTracks
                || t.sourceChannel.load() == i)
                t.sourceChannel = -1;

            if (t.outputBus.load() < 0 || t.outputBus.load() >= kNumSubmixes)
                t.outputBus = -1;

            t.clearInstrument();

            if (auto* synthXml = tx->getChildByName ("synth"))
            {
                fm::FMPatch patch;
                const auto encoded = synthXml->getStringAttribute ("patch");

                if (encoded.isNotEmpty())
                {
                    fm::FMPatch decoded;

                    if (fm::FMPatch::deserialize (encoded.toStdString(), decoded))
                        patch = decoded;
                }

                const auto patchName = synthXml->getStringAttribute ("name");

                if (patchName.isNotEmpty())
                    patch.setName (patchName.toStdString());

                t.setSynthPatch (patch);

                const auto modText = synthXml->getStringAttribute ("mod");

                if (modText.isNotEmpty())
                {
                    fm::ModConfig modConfig;

                    if (modConfig.deserialize (modText.toStdString()))
                        t.setSynthModConfig (modConfig);
                }
            }

            // A freshly loaded project must not inherit undo history from the
            // previous one.
            t.clearSynthHistory();

            while (t.numInserts() > 0)
                t.removeInsert (0);

            if (auto* instXml = tx->getChildByName ("slot"))
                queueSlot (0, i, 0, instXml->getStringAttribute ("id"), instXml->toString());

            if (auto* inserts = tx->getChildByName ("inserts"))
                for (auto* slotXml : inserts->getChildWithTagNameIterator ("slot"))
                    queueSlot (1, i, 0, slotXml->getStringAttribute ("id"), slotXml->toString());
        }

        // Global pitch (v3).
        if (auto* pitchXml = project.getChildByName ("pitch"))
        {
            setGlobalPitch ((int) pitchXml->getIntAttribute ("transpose", 0),
                            (float) pitchXml->getDoubleAttribute ("pitchCents", 0.0),
                            (float) pitchXml->getDoubleAttribute ("tuningHz", 440.0));
        }

        if (auto* masterXml = project.getChildByName ("master"))
        {
            // v1/v2 files without the attribute keep the default level.
            if (masterXml->hasAttribute ("gain"))
                masterGain = (float) juce::jlimit (0.0, 1.5, masterXml->getDoubleAttribute ("gain", 0.85));
        }

        if (auto* masterXml = project.getChildByName ("master"))
            for (auto* slotXml : masterXml->getChildWithTagNameIterator ("slot"))
                queueSlot (2, 0, 0, slotXml->getStringAttribute ("id"), slotXml->toString());

        if (auto* submixesXml = project.getChildByName ("submixes"))
        {
            for (auto* sx : submixesXml->getChildWithTagNameIterator ("submix"))
            {
                const int s = sx->getIntAttribute ("index", -1);

                if (! juce::isPositiveAndBelow (s, kNumSubmixes))
                    continue;

                // A hand-edited or corrupt project can carry NaN/Inf. Reject it
                // here so the audio thread never has to; processSubmix also
                // guards at read time as a backstop.
                const double g = sx->getDoubleAttribute ("gain", 1.0);
                const double p = sx->getDoubleAttribute ("pan", 0.5);
                submixGain[(size_t) s] = std::isfinite (g) ? (float) juce::jlimit (0.0, 1.5, g) : 1.0f;
                submixPan[(size_t) s] = std::isfinite (p) ? (float) juce::jlimit (0.0, 1.0, p) : 0.5f;

                for (auto* slotXml : sx->getChildWithTagNameIterator ("slot"))
                    queueSlot (3, 0, s, slotXml->getStringAttribute ("id"), slotXml->toString());
            }
        }

        // A project file is untrusted input: cap the restore queue so a file
        // with thousands of <slot> elements cannot queue unbounded async
        // plugin instantiations.
        constexpr size_t kMaxPendingLoads = 256;

        if (pendingLoads.size() > kMaxPendingLoads)
        {
            projectLoadIssues.add ("more than " + juce::String ((int) kMaxPendingLoads)
                                       + " plugins in the project; later slots were not restored");
            pendingLoads.resize (kMaxPendingLoads);
        }

        pumpPendingLoads();
        return ProjectLoadResult::ok;
    }

    void AudioEngine::deliverProjectLoadIssuesIfIdle()
    {
        if (! pendingLoads.empty() || projectLoadIssues.isEmpty())
            return;

        auto issues = projectLoadIssues;
        projectLoadIssues.clear();

        if (onProjectLoadIssues)
            onProjectLoadIssues (issues);
    }

    void AudioEngine::pumpPendingLoads()
    {
        // A human-readable label for a slot, used when it fails to restore.
        const auto recordIssue = [this] (const QueuedSlotLoad& item, const juce::String& why)
        {
            juce::String label;

            if (auto parsed = juce::parseXML (item.xml))
                label = parsed->getStringAttribute ("name");

            if (label.isEmpty())
                label = item.id.isNotEmpty() ? item.id : juce::String ("plugin");

            projectLoadIssues.addIfNotAlreadyThere (label + " (" + why + ")");
        };

        // Iterate rather than recurse: a project whose plugins are all missing
        // used to unwind one stack frame per skipped slot.
        while (pluginHost != nullptr && ! pendingLoads.empty())
        {
            const auto item = pendingLoads.front();
            pendingLoads.erase (pendingLoads.begin());

            const auto found = pluginHost->findByID (item.id);

            if (! found.has_value())
            {
                recordIssue (item, "not installed");
                continue;
            }

            const auto desc = *found;
            const auto generation = projectLoadGeneration;
            const double sr = currentSampleRate.load();
            const int bs = currentBlockSize.load();

            formats.createPluginInstanceAsync (desc, sr, bs,
                [this, item, desc, sr, bs, generation, recordIssue] (std::unique_ptr<juce::AudioPluginInstance> instance,
                                                                     const juce::String& error)
                {
                    // A newer project replaced this one while the plugin was
                    // loading: applying it now would write an old slot into the
                    // new project. Drop it; the new load drives its own queue.
                    if (generation != projectLoadGeneration)
                        return;

                    bool applied = false;
                    juce::String why = error.isNotEmpty() ? error : juce::String ("failed to load");

                    try
                    {
                        if (instance != nullptr)
                        {
                        // setStateInformation must not race the graph: no plugin is
                        // live yet, but the slot is published inside this scope, so
                        // hold the render still across publish + restore.
                        const juce::ScopedLock graphLock (renderLock);

                        auto shared = std::shared_ptr<juce::AudioPluginInstance> (std::move (instance));

                        if (item.kind == 0 && juce::isPositiveAndBelow (item.track, kNumTracks))
                        {
                            auto& t = tracks[(size_t) item.track];
                            t.setInstrument (shared, desc, sr, bs);

                            if (auto* slot = t.instrumentSlot())
                                if (auto xml = juce::parseXML (item.xml))
                                    slot->restoreFromXml (*xml);

                            applied = true;
                        }
                        else if (item.kind == 1 && juce::isPositiveAndBelow (item.track, kNumTracks))
                        {
                            auto& t = tracks[(size_t) item.track];

                            if (! t.addInsert (shared, desc, sr, bs))
                            {
                                // Without this the insertSlot(numInserts() - 1) below
                                // resolved to the *last existing* insert on a full
                                // track, so restoring the new plugin's state blob
                                // overwrote a plugin the user already had.
                                why = "insert chain is full";
                            }
                            else
                            {
                                if (auto* slot = t.insertSlot (t.numInserts() - 1))
                                    if (auto xml = juce::parseXML (item.xml))
                                        slot->restoreFromXml (*xml);

                                applied = true;
                            }
                        }
                        else if (item.kind == 2 || (item.kind == 3 && juce::isPositiveAndBelow (item.submix, kNumSubmixes)))
                        {
                            auto slot = std::make_shared<PluginSlot> (shared, desc, sr, bs);

                            if (auto xml = juce::parseXML (item.xml))
                                slot->restoreFromXml (*xml);

                            auto c = item.kind == 2 ? currentMaster() : currentSubmix (item.submix);
                            auto next = std::make_shared<InsertChain>();

                            if (c != nullptr)
                            {
                                next->inserts = c->inserts;
                                next->numInserts = c->numInserts;
                            }

                            if (next->numInserts < kMaxChainInserts)
                            {
                                next->inserts[(size_t) next->numInserts] = slot;
                                next->numInserts += 1;

                                if (item.kind == 2)
                                    publishMaster (next);
                                else
                                    publishSubmix (item.submix, next);

                                applied = true;
                            }
                            else
                            {
                                why = "insert chain is full";
                            }
                        }
                    } // if (instance != nullptr)
                    } // try
                    catch (...)
                    {
                        // State blobs come from the project file (untrusted) and
                        // are handed to third-party plugin code: a throw here must
                        // skip the slot, never unwind into the message loop.
                        why = "threw while restoring";
                    }

                    if (! applied)
                        recordIssue (item, why);

                    pumpPendingLoads();
                });

            // One instantiation in flight at a time; its callback pumps the
            // next (or delivers the issues once the queue drains).
            return;
        }

        deliverProjectLoadIssuesIfIdle();
    }
}
