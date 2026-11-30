#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "SamplePlayerVoice.h"
#include "RootNote.h"
#include "SampleAnalysis.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace romp
{
    RomplerAudioProcessor::RomplerAudioProcessor()
        : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
    {
        formats.registerBasicFormats();

        synth.setNoteStealingEnabled (true);
        synth.addSound (new RomplerSound());

        for (int i = 0; i < (int) voiceArray.size(); ++i)
        {
            auto* v = new SamplePlayerVoice();
            voiceArray[(size_t) i] = v;
            synth.addVoice (v);
        }

        cacheParamPointers();

        lastGenMode = (int) p.genMode->load();
        startTimerHz (1);   // reclaim retired buffers, poll genMode
    }

    void RomplerAudioProcessor::timerCallback()
    {
        const double now = juce::Time::getMillisecondCounterHiRes();

        auto sweep = [now] (auto& pool)
        {
            for (auto it = pool.begin(); it != pool.end();)
            {
                // Only free once the grace period has passed and no voice holds a
                // reference (use_count()==1 means the pin is the sole owner).
                if (now - it->retiredAt > kReclaimGraceMs && it->ptr.use_count() == 1)
                    it = pool.erase (it);
                else
                    ++it;
            }
        };

        sweep (retiredSources);
        sweep (retiredPools);

        const int gm = (int) p.genMode->load();

        if (gm != lastGenMode)
        {
            lastGenMode = gm;

            if ((GenMode) gm != GenMode::off)
                buildPool();
        }

        updateReportedLatency();
    }

    void RomplerAudioProcessor::cacheParamPointers()
    {
        p.volume          = apvts.getRawParameterValue ("volume");
        p.attack          = apvts.getRawParameterValue ("attack");
        p.decay           = apvts.getRawParameterValue ("decay");
        p.sustain         = apvts.getRawParameterValue ("sustain");
        p.release         = apvts.getRawParameterValue ("release");
        p.loopStart       = apvts.getRawParameterValue ("loopStart");
        p.loopEnd         = apvts.getRawParameterValue ("loopEnd");
        p.crossfade       = apvts.getRawParameterValue ("crossfade");
        p.crossfadeCurve  = apvts.getRawParameterValue ("crossfadeCurve");
        p.grainSize       = apvts.getRawParameterValue ("grainSize");
        p.density         = apvts.getRawParameterValue ("density");
        p.spray           = apvts.getRawParameterValue ("spray");
        p.spread          = apvts.getRawParameterValue ("spread");
        p.grainDrift      = apvts.getRawParameterValue ("grainDrift");
        p.grainWindow     = apvts.getRawParameterValue ("grainWindow");
        p.genProbability  = apvts.getRawParameterValue ("genProbability");
        p.sustainMode     = apvts.getRawParameterValue ("sustainMode");
        p.pitchMode       = apvts.getRawParameterValue ("pitchMode");
        p.genMode         = apvts.getRawParameterValue ("genMode");
        p.loopEnabled     = apvts.getRawParameterValue ("loopEnabled");

        p.filterType      = apvts.getRawParameterValue ("filterType");
        p.filterCutoff    = apvts.getRawParameterValue ("filterCutoff");
        p.filterReso      = apvts.getRawParameterValue ("filterReso");
        p.filterDrive     = apvts.getRawParameterValue ("filterDrive");
        p.filterEnvAmount = apvts.getRawParameterValue ("filterEnvAmount");
        p.filterKeyTrack  = apvts.getRawParameterValue ("filterKeyTrack");
        p.filterAttack    = apvts.getRawParameterValue ("filterAttack");
        p.filterDecay     = apvts.getRawParameterValue ("filterDecay");
        p.filterSustain   = apvts.getRawParameterValue ("filterSustain");
        p.filterRelease   = apvts.getRawParameterValue ("filterRelease");
        p.lfo1Rate        = apvts.getRawParameterValue ("lfo1Rate");
        p.lfo1Shape       = apvts.getRawParameterValue ("lfo1Shape");
        p.lfo1Depth       = apvts.getRawParameterValue ("lfo1Depth");
        p.lfo2Rate        = apvts.getRawParameterValue ("lfo2Rate");
        p.lfo2Shape       = apvts.getRawParameterValue ("lfo2Shape");
        p.lfo2Depth       = apvts.getRawParameterValue ("lfo2Depth");

        for (int i = 0; i < kNumModSlots; ++i)
        {
            const juce::String n (i + 1);
            p.modSource[(size_t) i] = apvts.getRawParameterValue ("mod" + n + "Source");
            p.modDest[(size_t) i]   = apvts.getRawParameterValue ("mod" + n + "Dest");
            p.modAmount[(size_t) i] = apvts.getRawParameterValue ("mod" + n + "Amount");
        }
    }

    RomplerAudioProcessor::~RomplerAudioProcessor()
    {
        BandCoordinator::getInstance().unregister (instanceId);
        stopTimer();
    }

    juce::AudioProcessorValueTreeState::ParameterLayout
    RomplerAudioProcessor::createParameterLayout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;

        auto addFloat = [&layout] (const juce::String& id, const juce::String& name,
                                   float min, float max, float def, float skew = 1.0f)
        {
            layout.add (std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID { id, 1 }, name,
                juce::NormalisableRange<float> (min, max, 0.0f, skew), def));
        };

        addFloat ("volume",    "Volume",    0.0f,   1.0f,   0.8f,  0.5f);
        addFloat ("attack",    "Attack",    0.0f,   2.0f,   0.005f, 0.4f);
        addFloat ("decay",     "Decay",     0.0f,   2.0f,   0.2f,  0.4f);
        addFloat ("sustain",   "Sustain",   0.0f,   1.0f,   0.8f);
        addFloat ("release",   "Release",   0.0f,   5.0f,   0.4f,  0.4f);
        addFloat ("loopStart", "Loop Start", 0.0f,  1.0f,   0.0f);
        addFloat ("loopEnd",   "Loop End",  0.0f,   1.0f,   1.0f);
        addFloat ("crossfade", "Crossfade", 0.0f,   0.5f,   0.02f);
        addFloat ("grainSize", "Grain Size", 5.0f,  500.0f, 80.0f, 0.5f);
        addFloat ("density",   "Density",   1.0f,   200.0f, 20.0f, 0.5f);
        addFloat ("spray",     "Spray",     0.0f,   1.0f,   0.2f);
        addFloat ("spread",    "Spread",    0.0f,   1.0f,   0.5f);
        addFloat ("grainDrift", "Drift",    0.0f,   1.0f,   0.0f);

        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "grainWindow", 1 }, "Grain Window",
            juce::StringArray { "Hann", "Tukey" }, 0));

        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "crossfadeCurve", 1 }, "Crossfade Curve",
            juce::StringArray { "Gain", "Power" }, 0));

        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { "loopEnabled", 1 }, "Loop", false));

        // --- filter -------------------------------------------------------
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "filterType", 1 }, "Filter Type",
            juce::StringArray { "Low Pass", "Band Pass", "High Pass" }, 0));

        addFloat ("filterCutoff",  "Cutoff",      20.0f, 20000.0f, 18000.0f, 0.25f);
        addFloat ("filterReso",    "Resonance",   0.1f,  10.0f,    0.7f,    0.5f);
        addFloat ("filterDrive",   "Drive",       0.0f,  1.0f,     0.0f);
        addFloat ("filterEnvAmount", "Filter Env", -1.0f, 1.0f,    0.0f);
        addFloat ("filterKeyTrack", "Key Track",  0.0f,  1.0f,     0.0f);
        addFloat ("filterAttack",  "F Attack",    0.0f,  2.0f,     0.005f,  0.4f);
        addFloat ("filterDecay",   "F Decay",     0.0f,  2.0f,     0.2f,    0.4f);
        addFloat ("filterSustain", "F Sustain",   0.0f,  1.0f,     0.8f);
        addFloat ("filterRelease", "F Release",   0.0f,  5.0f,     0.4f,    0.4f);

        // --- LFOs ---------------------------------------------------------
        const juce::StringArray lfoShapes { "Sine", "Triangle", "Saw", "Square" };

        addFloat ("lfo1Rate",  "LFO1 Rate",  0.01f, 30.0f, 2.0f, 0.3f);
        addFloat ("lfo1Depth", "LFO1 Depth", 0.0f,  1.0f,  0.0f);
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "lfo1Shape", 1 }, "LFO1 Shape", lfoShapes, 0));

        addFloat ("lfo2Rate",  "LFO2 Rate",  0.01f, 30.0f, 0.5f, 0.3f);
        addFloat ("lfo2Depth", "LFO2 Depth", 0.0f,  1.0f,  0.0f);
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "lfo2Shape", 1 }, "LFO2 Shape", lfoShapes, 0));

        // --- mod matrix ---------------------------------------------------
        const juce::StringArray modSources { "None", "LFO1", "LFO2", "Filter Env",
                                             "Amp Env", "Velocity", "Mod Wheel", "Key Track" };
        const juce::StringArray modDests { "None", "Cutoff", "Resonance", "Pitch",
                                           "Level", "Grain Size", "Grain Density" };

        for (int i = 0; i < kNumModSlots; ++i)
        {
            const juce::String n (i + 1);
            layout.add (std::make_unique<juce::AudioParameterChoice> (
                juce::ParameterID { "mod" + n + "Source", 1 }, "Mod " + n + " Source", modSources, 0));
            layout.add (std::make_unique<juce::AudioParameterChoice> (
                juce::ParameterID { "mod" + n + "Dest", 1 }, "Mod " + n + " Dest", modDests, 0));
            addFloat ("mod" + n + "Amount", "Mod " + n + " Amount", -1.0f, 1.0f, 0.0f);
        }

        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "sustainMode", 1 }, "Sustain Mode",
            juce::StringArray { "Loop", "Crossfade", "Granular" }, 0));

        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "pitchMode", 1 }, "Pitch Mode",
            juce::StringArray { "Chromatic", "Time Preserve" }, 0));

        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "genMode", 1 }, "Generative Mode",
            juce::StringArray { "Off", "Random", "Cycle" }, 0));

        addFloat ("genProbability", "Variation", 0.0f, 1.0f, 0.5f);

        return layout;
    }

    void RomplerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
    {
        synth.setCurrentPlaybackSampleRate (sampleRate);

        const int channels = juce::jmax (1, getTotalNumOutputChannels());

        for (auto* v : voiceArray)
            if (v != nullptr)
                v->prepare (sampleRate, juce::jmax (1, samplesPerBlock), channels);

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = (juce::uint32) juce::jmax (1, samplesPerBlock);
        spec.numChannels = (juce::uint32) channels;

        limiter.prepare (spec);
        limiter.setThreshold (-1.0f);
        limiter.setRelease (50.0f);
        limiter.reset();

        dcX.fill (0.0f);
        dcY.fill (0.0f);

        // Analog rails and output stage. Noise/hum sit far below the music
        // (-104 dBFS / -112 dBFS) so they read as "alive", not as a fault.
        psu.prepare ((float) sampleRate);
        psu.reset();

        for (int ch = 0; ch < 2; ++ch)
        {
            outputStage[(size_t) ch].prepare ((float) sampleRate, 8.0f, 18000.0f);
            outputStage[(size_t) ch].setNoise (-104.0f, -112.0f);
        }

        // Decorrelate the two noise generators; a shared seed is mono hiss.
        outputStage[1].noise.seed (0x51ED2701u);

        updateReportedLatency();
    }

    void RomplerAudioProcessor::updateReportedLatency()
    {
        // Instruments cannot be MIDI-compensated by the host, so report the
        // stretch latency only when the time-preserving path is actually in use.
        // setLatencySamples is a no-op when the value is unchanged; it is called
        // only from the message thread (prepareToPlay / timer).
        const bool useStretch = ((PitchMode) (int) p.pitchMode->load() == PitchMode::timePreserve)
                                && ((SustainMode) (int) p.sustainMode->load() != SustainMode::granular);

        const int latency = (useStretch && voiceArray[0] != nullptr)
                                ? voiceArray[0]->getStretchLatencySamples()
                                : 0;

        if (latency != getLatencySamples())
            setLatencySamples (latency);
    }

    void RomplerAudioProcessor::releaseResources()
    {
    }

    bool RomplerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
    {
        const auto& out = layouts.getMainOutputChannelSet();
        return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
    }

    void RomplerAudioProcessor::pushParamsToVoices()
    {
        juce::ADSR::Parameters adsrParams;
        adsrParams.attack  = p.attack->load();
        adsrParams.decay   = p.decay->load();
        adsrParams.sustain = p.sustain->load();
        adsrParams.release = p.release->load();

        const auto sustainMode = (SustainMode) (int) p.sustainMode->load();
        const auto pitchMode   = (PitchMode)   (int) p.pitchMode->load();
        const double loopStart = (double) p.loopStart->load();
        const double loopEnd   = (double) p.loopEnd->load();
        const double crossfade = (double) p.crossfade->load();
        const int crossfadeCurve = (int) p.crossfadeCurve->load();

        GrainCloudParams grain;
        grain.grainSizeMs = (double) p.grainSize->load();
        grain.density     = (double) p.density->load();
        grain.spray       = (double) p.spray->load();
        grain.spread      = (double) p.spread->load();
        grain.drift       = (double) p.grainDrift->load();
        grain.window      = (int) p.grainWindow->load();
        grain.timePreserve = (pitchMode == PitchMode::timePreserve);

        const auto genMode = (GenMode) (int) p.genMode->load();
        const float genProbability = p.genProbability->load();
        const bool loopEnabled = p.loopEnabled->load() > 0.5f;

        FilterSettings filter;
        filter.type         = (FilterType) (int) p.filterType->load();
        filter.cutoffHz     = (double) p.filterCutoff->load();
        filter.resonance    = (double) p.filterReso->load();
        filter.drive        = (double) p.filterDrive->load();
        filter.envAmountOct = (double) p.filterEnvAmount->load() * 4.0;   // +/- 4 octaves
        filter.keyTrack     = (double) p.filterKeyTrack->load();

        juce::ADSR::Parameters fenv;
        fenv.attack  = p.filterAttack->load();
        fenv.decay   = p.filterDecay->load();
        fenv.sustain = p.filterSustain->load();
        fenv.release = p.filterRelease->load();

        LfoSettings lfo1 { (double) p.lfo1Rate->load(), (int) p.lfo1Shape->load(), p.lfo1Depth->load() };
        LfoSettings lfo2 { (double) p.lfo2Rate->load(), (int) p.lfo2Shape->load(), p.lfo2Depth->load() };

        ModMatrix mods;

        for (int i = 0; i < kNumModSlots; ++i)
        {
            mods[(size_t) i].source = (ModSource) (int) p.modSource[(size_t) i]->load();
            mods[(size_t) i].dest   = (ModDest)   (int) p.modDest[(size_t) i]->load();
            mods[(size_t) i].amount = p.modAmount[(size_t) i]->load();
        }

        const float modWheel = (float) synth.getCachedController (1, 1) / 127.0f;

        // Per-voice component spread. The panel "Drift" control sets it; even
        // at 0 the board keeps a 30% spread so the instrument is never
        // mathematically perfect.
        const float drift = juce::jlimit (0.0f, 1.0f, p.grainDrift->load());
        const float componentSpread = 0.30f + 0.70f * drift;

        for (auto* v : voiceArray)
        {
            if (v == nullptr)
                continue;

            v->setComponentSpread (componentSpread);
            v->setAdsrParameters (adsrParams);
            v->setFilterEnvParameters (fenv);
            v->setSustainMode (sustainMode);
            v->setPitchMode (pitchMode);
            v->setLoopEnabled (loopEnabled);
            v->setLoopPoints (loopStart, loopEnd);
            v->setCrossfade (crossfade);
            v->setCrossfadeCurve (crossfadeCurve);
            v->setGranularParams (grain);
            v->setGenerativeMode (genMode, genProbability);
            v->setFilterSettings (filter);
            v->setLfoSettings (0, lfo1);
            v->setLfoSettings (1, lfo2);
            v->setModMatrix (mods);
            v->setModWheel (modWheel);
        }
    }

    void RomplerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();

        // Publish the current sample to idle voices. Sounding voices keep the
        // buffer they started with (see SamplePlayerVoice::setSource).
        auto* rawSource = liveSource.load (std::memory_order_acquire);
        auto* rawPool = livePool.load (std::memory_order_acquire);

        for (auto* v : voiceArray)
        {
            if (v == nullptr)
                continue;

            v->setSource (rawSource);
            v->setPool (rawPool);
        }

        pushParamsToVoices();

        // Band relay: follow leader progression/chord state (low-rate, non-blocking).
        bandSyncCounter += buffer.getNumSamples();
        if (bandSyncCounter >= 4096)
        {
            bandSyncCounter = 0;
            if (bandFollow && ! bandLeader)
            {
                auto leader = BandCoordinator::getInstance().getLeaderState (bandId);
                if (leader.instanceId.isNotEmpty() && leader.instanceId != instanceId && leader.progression.isObject())
                {
                    chordProgression.fromVar (leader.progression);
                }
            }
        }

        // Chord progression: input detection/remap, UI triggers, and sequencer.
        {
            juce::MidiBuffer remappedMidi;
            chordProgression.processInputMidi (midiMessages, remappedMidi, buffer.getNumSamples());

            juce::MidiBuffer chordMidi;
            chordProgression.drainTriggerEvents (chordMidi, buffer.getNumSamples());
            chordProgression.processSequencer (chordMidi, buffer.getNumSamples(),
                                               getSampleRate(), getPlayHead());
            chordMidi.addEvents (remappedMidi, 0, buffer.getNumSamples(), 0);
            midiMessages.swapWith (chordMidi);
        }

        // One supply for the whole engine: tick it with the current voice
        // demand, then hand every voice the same rail offsets for this block.
        // The supply model is defined per sample, so advance it once per
        // sample (a sqrt and a lerp each) rather than once per block: a
        // per-block tick would stretch the 4 ms attack by the block length.
        {
            float demand = 0.0f;

            for (auto* v : voiceArray)
                if (v != nullptr && v->isVoiceActive())
                    demand += v->getActivityLevel() * 0.26f;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                psu.tick (demand);

            for (auto* v : voiceArray)
                if (v != nullptr)
                    v->setPowerSupply (psu);
        }

        synth.renderNextBlock (buffer, midiMessages, 0, buffer.getNumSamples());

        buffer.applyGain (p.volume->load());

        // DC blocker (one-pole, ~5 Hz) then a brickwall-ish limiter so extreme
        // grain density/size can't hard-clip the output.
        const int numCh = buffer.getNumChannels();
        const int numS = buffer.getNumSamples();
        constexpr float r = 0.9995f;

        for (int ch = 0; ch < juce::jmin (numCh, 2); ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            float x1 = dcX[(size_t) ch], y1 = dcY[(size_t) ch];

            for (int i = 0; i < numS; ++i)
            {
                const float x = d[i];
                const float y = x - x1 + r * y1;
                x1 = x;
                y1 = y;
                d[i] = y;
            }

            dcX[(size_t) ch] = x1;
            dcY[(size_t) ch] = y1;
        }

        juce::dsp::AudioBlock<float> block (buffer);
        juce::dsp::ProcessContextReplacing<float> ctx (block);
        limiter.process (ctx);

        // Analog master output stage: coupling cap, transformer core
        // saturation (low frequencies drive the core hardest), hiss, mains
        // hum, and the supply rails as a final hard limit.
        const float fs = (float) juce::jmax (8000.0, getSampleRate());
        const float drive = juce::jlimit (0.0f, 1.0f, 0.12f * p.volume->load());

        for (int ch = 0; ch < juce::jmin (numCh, 2); ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            auto& stage = outputStage[(size_t) ch];

            for (int i = 0; i < numS; ++i)
            {
                // The stage owns the coupling cap, leakage-inductance HF loss,
                // transformer core, noise and rails.
                d[i] = stage.process (d[i], drive, fs);
            }
        }
    }

    juce::AudioProcessorEditor* RomplerAudioProcessor::createEditor()
    {
        return new RomplerAudioProcessorEditor (*this);
    }

    // --- sample loading (message thread) --------------------------------------

    SampleSourcePtr RomplerAudioProcessor::decodeFile (const juce::File& file, juce::String& error)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr)
        {
            error = "Unsupported or unreadable file: " + file.getFileName();
            return {};
        }

        const juce::int64 totalSamples = reader->lengthInSamples;

        if (totalSamples <= 0)
        {
            error = "Empty file: " + file.getFileName();
            return {};
        }

        const int numChannels = juce::jmax (1, (int) reader->numChannels);
        const int numSamples = (int) juce::jmin<juce::int64> (totalSamples, std::numeric_limits<int>::max());

        auto source = std::make_shared<SampleSource>();
        source->sampleRate = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
        source->name = file.getFileNameWithoutExtension();
        source->sourcePath = file.getFullPathName();

        // Root order: explicit filename note (piano_C4.wav, piano_060.wav),
        // then pitch analysis, then C4 as the last resort. Analysis is what
        // makes a folder of unlabelled one-shots play in tune.
        bool explicitRoot = false;
        int root = rootNoteFromFileName (source->name, 60, &explicitRoot);

        if (! explicitRoot)
        {
            const int detected = detectRootNote (source->buffer, source->sampleRate);

            if (detected >= 0)
                root = detected;
        }

        source->rootNote = root;
        source->rootExplicit = explicitRoot;
        source->buffer.setSize (numChannels, numSamples);
        reader->read (&source->buffer, 0, numSamples, 0, true, true);

        buildMipmaps (*source);

        return source;
    }

    void RomplerAudioProcessor::publishSource (const SampleSourcePtr& newSource)
    {
        if (heldSource != nullptr)
            retiredSources.push_back ({ heldSource, juce::Time::getMillisecondCounterHiRes() });

        heldSource = newSource;
        liveSource.store (newSource.get(), std::memory_order_release);
    }

    void RomplerAudioProcessor::computePeaks (const SampleSource& source)
    {
        peakMin.assign (kPeakBuckets, 0.0f);
        peakMax.assign (kPeakBuckets, 0.0f);

        const int n = source.numSamples();
        const int channels = source.numChannels();

        if (n <= 0 || channels <= 0)
            return;

        for (int b = 0; b < kPeakBuckets; ++b)
        {
            const int start = (int) ((juce::int64) b * n / kPeakBuckets);
            const int end = juce::jmax (start + 1, (int) ((juce::int64) (b + 1) * n / kPeakBuckets));

            float lo = 1.0e9f, hi = -1.0e9f;

            for (int ch = 0; ch < channels; ++ch)
                for (int i = start; i < end && i < n; ++i)
                {
                    const float v = source.buffer.getSample (ch, i);
                    lo = juce::jmin (lo, v);
                    hi = juce::jmax (hi, v);
                }

            if (lo > hi) { lo = 0.0f; hi = 0.0f; }
            peakMin[b] = lo;
            peakMax[b] = hi;
        }
    }

    void RomplerAudioProcessor::loadSampleFile (const juce::File& file)
    {
        juce::String error;
        auto source = decodeFile (file, error);

        if (source == nullptr)
        {
            lastError = error;
            return;
        }

        computePeaks (*source);
        publishSource (source);

        loadedSampleName = source->name;
        lastError.clear();

        const int idx = folderFiles.indexOf (file);

        if (idx >= 0)
            browserIndex = idx;
    }

    void RomplerAudioProcessor::refreshFolder()
    {
        folderFiles.clear();

        if (currentFolder.isDirectory())
        {
            const juce::String wildcards = "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3";

            std::vector<juce::File> files;

            // Recursive so libraries organised into subfolders are visible.
            for (const auto& entry : juce::RangedDirectoryIterator (currentFolder, true, wildcards,
                                                                    juce::File::findFiles))
            {
                // Skip convolution impulse responses: they are reverb IRs, not
                // playable notes. (Kept in Overlay-Reverb, not rompler.)
                const auto parent = entry.getFile().getParentDirectory().getFileName();
                if (parent.equalsIgnoreCase ("IR Samples")
                    || parent.equalsIgnoreCase ("IRs")
                    || parent.equalsIgnoreCase ("IR"))
                    continue;

                files.push_back (entry.getFile());

                if ((int) files.size() >= kMaxScanFiles)
                    break;
            }

            std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
            {
                return a.getFullPathName().compareIgnoreCase (b.getFullPathName()) < 0;
            });

            for (const auto& f : files)
                folderFiles.add (f);
        }

        browserIndex = 0;

        if (folderFiles.isEmpty())
        {
            lastError = currentFolder.isDirectory() ? "No audio files in this folder"
                                                    : "Folder not found";
            return;
        }

        loadSampleFile (folderFiles[0]);
        updatePlayMode();

        if ((GenMode) (int) p.genMode->load() != GenMode::off)
            buildPool();
        else
            buildAutoMap();
    }

    void RomplerAudioProcessor::updatePlayMode()
    {
        // Category folders decide the articulation: bass and lead are mono and
        // cut off, everything else stacks. The browser selection still works
        // either way; this only changes note allocation.
        const auto path = currentFolder.getFullPathName();

        const bool mono = path.containsIgnoreCase ("bass")
                       || path.containsIgnoreCase ("lead");

        synth.setMono (mono);
        synth.setSoftLimit (mono ? 1 : 16);
    }

    void RomplerAudioProcessor::buildAutoMap()
    {
        auto retirePool = [this]
        {
            if (heldPool != nullptr)
            {
                retiredPools.push_back ({ heldPool, juce::Time::getMillisecondCounterHiRes() });
                heldPool.reset();
            }

            livePool.store (nullptr, std::memory_order_release);
        };

        const int n = folderFiles.size();

        if (n < 2 || n > 256)
        {
            retirePool();
            autoMapInfo = n > 256 ? "set too large to auto-map - open a subfolder" : juce::String();
            return;
        }

        struct Candidate { int root = 60; int index = 0; };
        std::vector<Candidate> candidates;

        for (int i = 0; i < n; ++i)
        {
            const auto f = folderFiles[i];
            bool explicitRoot = false;
            int r = rootNoteFromFileName (f.getFileNameWithoutExtension(), -1, &explicitRoot);

            if (! explicitRoot)
                r = detectRootNoteFromFile (f, formats);

            if (r >= 0)
                candidates.push_back ({ r, i });
        }

        if (candidates.size() < 2)
        {
            retirePool();
            autoMapInfo = "no pitched samples found";
            return;
        }

        std::sort (candidates.begin(), candidates.end(),
                   [] (const Candidate& a, const Candidate& b) { return a.root < b.root; });

        std::vector<Candidate> unique;

        for (const auto& c : candidates)
            if (unique.empty() || unique.back().root != c.root)
                unique.push_back (c);

        if (unique.size() < 2)
        {
            retirePool();
            autoMapInfo = "set has only one root";
            return;
        }

        // Keep the map bounded: 24 zones is enough for smooth chromatic
        // playback and keeps memory/analysis time predictable.
        const int kZones = 24;
        std::vector<Candidate> chosen;

        if ((int) unique.size() <= kZones)
        {
            chosen = unique;
        }
        else
        {
            for (int j = 0; j < kZones; ++j)
            {
                const size_t idx = (size_t) std::lround ((double) j * (double) (unique.size() - 1)
                                                        / (double) (kZones - 1));
                chosen.push_back (unique[idx]);
            }
        }

        auto view = std::make_shared<SamplePoolView>();

        for (const auto& c : chosen)
        {
            juce::String error;

            if (auto s = decodeFile (folderFiles[c.index], error))
            {
                view->sources.push_back (s);
                KeyZone z;
                z.source = s;
                z.root = s->rootNote;
                view->zones.push_back (z);
            }
        }

        if (view->zones.size() < 2)
        {
            retirePool();
            autoMapInfo = "auto-map failed (no decoded zones)";
            return;
        }

        std::sort (view->zones.begin(), view->zones.end(),
                   [] (const KeyZone& a, const KeyZone& b) { return a.root < b.root; });

        for (size_t i = 0; i < view->zones.size(); ++i)
        {
            const int root = view->zones[i].root;
            const int prev = i == 0 ? root - 12 : view->zones[i - 1].root;
            const int next = i + 1 == view->zones.size() ? root + 12 : view->zones[i + 1].root;

            view->zones[i].low  = i == 0 ? 0 : (prev + root + 1) / 2;
            view->zones[i].high = i + 1 == view->zones.size() ? 127 : (root + next) / 2;
        }

        view->autoMapped = true;
        retirePool();
        heldPool = view;
        livePool.store (view.get(), std::memory_order_release);

        autoMapInfo = "auto-mapped " + juce::String ((int) view->zones.size())
                    + " zones from " + juce::String ((int) candidates.size()) + " pitched files";
    }

    void RomplerAudioProcessor::buildPool()
    {
        auto view = std::make_shared<SamplePoolView>();

        const int count = juce::jmin (kGenPoolSize, folderFiles.size());

        for (int i = 0; i < count; ++i)
        {
            juce::String error;

            if (auto source = decodeFile (folderFiles[i], error))
                view->sources.push_back (source);
        }

        if (heldPool != nullptr)
            retiredPools.push_back ({ heldPool, juce::Time::getMillisecondCounterHiRes() });

        heldPool = view;
        livePool.store (view.get(), std::memory_order_release);
    }

    void RomplerAudioProcessor::loadFolder (const juce::File& folder)
    {
        currentFolder = folder;
        refreshFolder();
    }

    void RomplerAudioProcessor::selectBrowserSample (int index)
    {
        if (folderFiles.isEmpty())
            return;

        browserIndex = juce::jlimit (0, folderFiles.size() - 1, index);
        loadSampleFile (folderFiles[browserIndex]);
    }

    void RomplerAudioProcessor::stepBrowserSample (int delta)
    {
        if (folderFiles.isEmpty())
            return;

        const int count = folderFiles.size();
        selectBrowserSample ((browserIndex + (delta % count) + count) % count);
    }

    void RomplerAudioProcessor::setBandLeader (bool v)
    {
        bandLeader = v;
        if (bandLeader)
            BandCoordinator::getInstance().setLeader (bandId, instanceId);
        publishBandState();
    }

    void RomplerAudioProcessor::publishBandState() const
    {
        BandMemberState m;
        m.instanceId = instanceId;
        m.bandId = bandId;
        m.role = bandRole;
        m.instrument = bandInstrument;
        m.isLeader = bandLeader;
        m.followBand = bandFollow;
        m.lastSeenMs = juce::Time::getMillisecondCounterHiRes();
        auto snap = chordProgression.getSnapshot();
        m.hasChord = true;
        m.keyRoot = snap.keyRoot;
        m.keyScale = snap.keyScale;
        m.styleIndex = snap.styleIndex;
        m.currentStep = snap.currentStep;
        m.length = snap.length;
        m.detectedSymbol = chordProgression.getDetectedChord().symbol;
        m.progression = chordProgression.toVar();
        BandCoordinator::getInstance().registerOrUpdate (m);
    }

    juce::var RomplerAudioProcessor::getBandStateVar() const
    {
        auto snap = BandCoordinator::getInstance().getSnapshot (bandId, instanceId);
        auto* root = new juce::DynamicObject();
        root->setProperty ("bandId", bandId);
        root->setProperty ("role", bandRole);
        root->setProperty ("instrument", bandInstrument);
        root->setProperty ("isLeader", bandLeader);
        root->setProperty ("followBand", bandFollow);
        root->setProperty ("instanceId", instanceId);
        root->setProperty ("hasLeader", snap.hasLeader);
        root->setProperty ("leaderId", snap.leader.instanceId);
        root->setProperty ("leaderRole", snap.leader.role);
        root->setProperty ("leaderInstrument", snap.leader.instrument);
        root->setProperty ("leaderDetected", snap.leader.detectedSymbol);
        juce::Array<juce::var> members;
        for (const auto& m : snap.members)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("instanceId", m.instanceId);
            o->setProperty ("role", m.role);
            o->setProperty ("instrument", m.instrument);
            o->setProperty ("isLeader", m.isLeader);
            o->setProperty ("followBand", m.followBand);
            o->setProperty ("detectedSymbol", m.detectedSymbol);
            o->setProperty ("currentStep", m.currentStep);
            o->setProperty ("isSelf", m.instanceId == instanceId);
            members.add (juce::var (o));
        }
        root->setProperty ("members", members);
        return juce::var (root);
    }

    juce::var RomplerAudioProcessor::buildUiState() const
    {
        auto* root = new juce::DynamicObject();

        root->setProperty ("sampleName", loadedSampleName.isNotEmpty() ? loadedSampleName : juce::String ("-"));
        root->setProperty ("folder", currentFolder.getFullPathName());
        root->setProperty ("browserIndex", browserIndex);
        root->setProperty ("numSamples", folderFiles.size());
        root->setProperty ("error", lastError);
        root->setProperty ("autoMapInfo", autoMapInfo);
        root->setProperty ("mono", synth.isMono());
        root->setProperty ("sustainMode", (int) apvts.getRawParameterValue ("sustainMode")->load());
        root->setProperty ("pitchMode", (int) apvts.getRawParameterValue ("pitchMode")->load());
        root->setProperty ("genMode", (int) apvts.getRawParameterValue ("genMode")->load());

        juce::Array<juce::var> fileNames;

        // Relative path, not just the filename: a bank can contain the same
        // sample name in several folders (e.g. multiple Vinyl Rhodes sets), and
        // the browser must keep them distinguishable.
        for (const auto& f : folderFiles)
        {
            auto rel = f.getRelativePathFrom (currentFolder);
            fileNames.add (rel.upToLastOccurrenceOf (".", false, false));
        }

        root->setProperty ("files", fileNames);

        int activeVoices = 0;

        for (int i = 0; i < synth.getNumVoices(); ++i)
            if (synth.getVoice (i)->isVoiceActive())
                ++activeVoices;

        root->setProperty ("activeVoices", activeVoices);
        root->setProperty ("voiceCount", synth.getNumVoices());

        juce::Array<juce::var> minArr, maxArr;

        for (float v : peakMin) minArr.add (v);
        for (float v : peakMax) maxArr.add (v);

        root->setProperty ("peaksMin", minArr);
        root->setProperty ("peaksMax", maxArr);

        auto* params = new juce::DynamicObject();

        for (auto* param : getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
                params->setProperty (ranged->paramID, ranged->getValue());

        root->setProperty ("params", juce::var (params));
        root->setProperty ("chord", chordProgression.toVar());
        publishBandState();
        root->setProperty ("band", getBandStateVar());

        return juce::var (root);
    }

    // --- state ----------------------------------------------------------------

    void RomplerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
    {
        auto state = apvts.copyState();
        state.setProperty ("folder", currentFolder.getFullPathName(), nullptr);
        state.setProperty ("browserIndex", browserIndex, nullptr);
        if (auto chordJson = juce::JSON::toString (chordProgression.toVar()); chordJson.isNotEmpty())
            state.setProperty ("chordState", chordJson, nullptr);
        state.setProperty ("bandId", bandId, nullptr);
        state.setProperty ("bandRole", bandRole, nullptr);
        state.setProperty ("bandInstrument", bandInstrument, nullptr);
        state.setProperty ("bandLeader", bandLeader, nullptr);
        state.setProperty ("bandFollow", bandFollow, nullptr);

        if (auto xml = state.createXml())
            copyXmlToBinary (*xml, destData);
    }

    void RomplerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

        if (xml == nullptr)
            return;

        auto state = juce::ValueTree::fromXml (*xml);

        if (! state.isValid())
            return;

        apvts.replaceState (state);

        const auto chordJson = state.getProperty ("chordState").toString();
        if (chordJson.isNotEmpty())
            chordProgression.fromVar (juce::JSON::parse (chordJson));
        bandId = state.getProperty ("bandId", bandId).toString();
        bandRole = state.getProperty ("bandRole", bandRole).toString();
        bandInstrument = state.getProperty ("bandInstrument", bandInstrument).toString();
        bandLeader = (bool) state.getProperty ("bandLeader", bandLeader);
        bandFollow = (bool) state.getProperty ("bandFollow", bandFollow);
        publishBandState();

        const juce::File folder (state.getProperty ("folder").toString());

        if (folder.isDirectory())
        {
            currentFolder = folder;
            refreshFolder();
            selectBrowserSample ((int) state.getProperty ("browserIndex", 0));
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new romp::RomplerAudioProcessor();
}
