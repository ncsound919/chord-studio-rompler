#include "XpmFile.h"
#include "DrumProgram.h"
#include "util/SafeParse.h"

namespace cs
{
    namespace
    {
        juce::String textOf (const juce::XmlElement& parent, const char* tag,
                             const juce::String& fallback)
        {
            if (auto* e = parent.getChildByName (tag))
                return e->getAllSubText();

            return fallback;
        }

        float floatOf (const juce::XmlElement& parent, const char* tag, float fallback)
        {
            if (auto* e = parent.getChildByName (tag))
                return (float) e->getAllSubText().getDoubleValue();

            return fallback;
        }

        int intOf (const juce::XmlElement& parent, const char* tag, int fallback)
        {
            if (auto* e = parent.getChildByName (tag))
                return e->getAllSubText().getIntValue();

            return fallback;
        }

        bool boolOf (const juce::XmlElement& parent, const char* tag, bool fallback)
        {
            if (auto* e = parent.getChildByName (tag))
                return e->getAllSubText().equalsIgnoreCase ("True");

            return fallback;
        }

        juce::String six (float value)
        {
            return juce::String (value, 6);
        }

        void add (juce::XmlElement& parent, const char* tag, const juce::String& value)
        {
            parent.createNewChildElement (tag)->addTextElement (value);
        }

        juce::String lfoTypeName (int type)
        {
            switch (type)
            {
                case 1:  return "Triangle";
                case 2:  return "Saw";
                case 3:  return "Square";
                case 4:  return "S&H";
                default: return "Sine";
            }
        }

        void writeLayer (juce::XmlElement& layer, const DrumLayer& l, bool active)
        {
            add (layer, "Active", active ? "True" : "False");
            add (layer, "Volume", six (l.volume));
            add (layer, "Pan", six (l.pan));
            add (layer, "Pitch", "0.000000");
            add (layer, "TuneCoarse", juce::String (l.tuneCoarse));
            add (layer, "TuneFine", six (l.tuneFine));
            add (layer, "VelStart", juce::String (l.velStart));
            add (layer, "VelEnd", juce::String (l.velEnd));
            // MPC convention: one-shots leave SampleStart/SampleEnd at 0 and put
            // the playable region in SliceStart/SliceEnd.
            add (layer, "SampleStart", "0");
            add (layer, "SampleEnd", "0");
            // The loop flag itself was never written, so a looping pad
            // exported to .xpm and reimported came back as a one-shot with its
            // loop points intact but ignored. MPC's own encoding is 1 = forward,
            // 2 = ping-pong, so a ping-pong loop survives the trip to hardware.
            add (layer, "LoopMode", juce::String (! l.loop ? 0 : (l.loopMode == 1 ? 2 : 1)));
            add (layer, "LoopStart", juce::String (l.loopStart));
            add (layer, "LoopEnd", juce::String (l.loopEnd < 0 ? 0 : l.loopEnd));
            add (layer, "LoopCrossfadeLength", "0");
            add (layer, "LoopTune", "0");
            add (layer, "RootNote", juce::String (l.rootNote));
            add (layer, "KeyTrack", l.keyTrack ? "True" : "False");
            add (layer, "SampleName", l.sampleName);
            add (layer, "PitchRandom", six (l.pitchRandom));
            add (layer, "VolumeRandom", six (l.volumeRandom));
            add (layer, "PanRandom", six (l.panRandom));
            add (layer, "OffsetRandom", six (l.offsetRandom));
            add (layer, "SampleFile", l.samplePath);
            add (layer, "SliceIndex", juce::String (l.sliceIndex));
            add (layer, "Direction", juce::String (l.direction));
            add (layer, "Offset", juce::String (l.offset));
            add (layer, "SliceStart", juce::String (l.sliceStart > 0 ? l.sliceStart
                                                             : (l.sampleStart > 0 ? l.sampleStart : 0)));
            add (layer, "SliceEnd", juce::String (l.sliceEnd >= 0 ? l.sliceEnd
                                                                  : (l.sampleEnd >= 0 ? l.sampleEnd : 0)));
            add (layer, "SliceLoopStart", "0");
            add (layer, "SliceLoop", juce::String (l.sliceLoop));
            add (layer, "SliceLoopCrossFadeLength", juce::String (l.sliceLoopCrossfadeSamples));
            add (layer, "SliceTailPosition", "0.500000");
            add (layer, "SliceTailLength", "0.000000");
            // ChordStudio sampler extensions. Namespaced so MPC ignores them and
            // we do not have to guess MPC's own crossfade/envelope units.
            add (layer, "ChordStudioLoopMode", juce::String (l.loopMode));
            add (layer, "ChordStudioLoopCrossfade", juce::String (l.loopCrossfadeSamples));
            add (layer, "ChordStudioAttackMs", juce::String (l.attackMs, 4));
            add (layer, "ChordStudioReleaseMs", juce::String (l.releaseMs, 4));
        }

        void readLayerXml (const juce::XmlElement& layer, DrumLayer& l)
        {
            l.active = boolOf (layer, "Active", l.active);
            l.volume = juce::jlimit (0.0f, 2.0f, floatOf (layer, "Volume", l.volume));
            l.pan = juce::jlimit (0.0f, 1.0f, floatOf (layer, "Pan", l.pan));
            l.tuneCoarse = juce::jlimit (-64, 64, intOf (layer, "TuneCoarse", l.tuneCoarse));
            l.tuneFine = juce::jlimit (-1.0f, 1.0f, floatOf (layer, "TuneFine", l.tuneFine));
            l.velStart = juce::jlimit (0, 127, intOf (layer, "VelStart", l.velStart));
            l.velEnd = juce::jlimit (l.velStart, 127, intOf (layer, "VelEnd", l.velEnd));
            l.direction = intOf (layer, "Direction", l.direction) == 1 ? 1 : 0;
            l.sampleStart = juce::jmax (0, intOf (layer, "SampleStart", l.sampleStart));

            const int sampleEnd = intOf (layer, "SampleEnd", 0);
            l.sampleEnd = sampleEnd > 0 ? sampleEnd : -1;

            // Slice fields are the authoritative sample extents in genuine MPC
            // one-shots (SampleStart/SampleEnd are always 0). Always store the
            // raw slice values for round-trip; the playable region is derived
            // below so the sampler plays the slice region.
            l.sliceStart = juce::jmax (0, intOf (layer, "SliceStart", l.sliceStart));
            const int sliceEnd = intOf (layer, "SliceEnd", -1);
            l.sliceEnd = sliceEnd >= 0 ? sliceEnd : -1;
            l.sliceIndex = juce::jmax (0, intOf (layer, "SliceIndex", l.sliceIndex));
            l.sliceLoop = juce::jlimit (0, 3, intOf (layer, "SliceLoop", l.sliceLoop));
            l.sliceLoopCrossfadeSamples =
                juce::jlimit (-1, 100000, intOf (layer, "SliceLoopCrossFadeLength", l.sliceLoopCrossfadeSamples));
            l.offset = juce::jmax (0, intOf (layer, "Offset", l.offset));

            // Genuine MPC files write SampleStart=0 and SampleEnd=0 always and
            // put the real playable region in SliceStart/SliceEnd. Fall back to
            // the slice extents when the sample fields are 0 so the pad plays
            // its slice instead of a one-sample click.
            if (l.sampleStart == 0 && l.sampleEnd <= 0)
            {
                l.sampleStart = l.sliceStart;
                l.sampleEnd = l.sliceEnd > 0 ? l.sliceEnd : -1;
            }

            l.pitchRandom = juce::jlimit (0.0f, 1.0f, floatOf (layer, "PitchRandom", l.pitchRandom));
            l.volumeRandom = juce::jlimit (0.0f, 1.0f, floatOf (layer, "VolumeRandom", l.volumeRandom));
            l.panRandom = juce::jlimit (0.0f, 1.0f, floatOf (layer, "PanRandom", l.panRandom));
            l.offsetRandom = juce::jlimit (0.0f, 1.0f, floatOf (layer, "OffsetRandom", l.offsetRandom));

            l.loop = intOf (layer, "LoopMode", l.loop ? 1 : 0) != 0;
            l.loopStart = juce::jmax (0, intOf (layer, "LoopStart", l.loopStart));

            const int loopEnd = intOf (layer, "LoopEnd", 0);
            l.loopEnd = loopEnd > 0 ? loopEnd : -1;

            l.rootNote = juce::jlimit (0, 127, intOf (layer, "RootNote", l.rootNote));
            l.keyTrack = boolOf (layer, "KeyTrack", l.keyTrack);
            l.sampleName = textOf (layer, "SampleName", l.sampleName).toStdString();
            l.samplePath = textOf (layer, "SampleFile", l.samplePath).toStdString();

            // ChordStudio sampler extensions (absent in genuine MPC files). A
            // genuine MPC file has no ChordStudioLoopMode, so ping-pong is
            // inferred from its `LoopMode` value (2 = ping-pong) instead of
            // silently downgrading every imported ping-pong loop to forward.
            const int mpcLoopMode = intOf (layer, "LoopMode", 0);
            l.loopMode = intOf (layer, "ChordStudioLoopMode", mpcLoopMode == 2 ? 1 : 0) == 1 ? 1 : 0;
            l.loopCrossfadeSamples = juce::jmax (0, intOf (layer, "ChordStudioLoopCrossfade",
                                                           l.loopCrossfadeSamples));
            l.attackMs = juce::jlimit (0.0, 2000.0,
                                       (double) floatOf (layer, "ChordStudioAttackMs", (float) l.attackMs));
            l.releaseMs = juce::jlimit (0.0, 5000.0,
                                        (double) floatOf (layer, "ChordStudioReleaseMs", (float) l.releaseMs));
        }

        void writeInstrument (juce::XmlElement& inst, int number, const DrumPad& pad, bool active)
        {
            inst.setAttribute ("number", number);

            add (inst, "CueBusEnable", "False");

            auto* route = inst.createNewChildElement ("AudioRoute");
            route->createNewChildElement ("AudioRoute")->addTextElement (juce::String (pad.audioRoute));
            route->createNewChildElement ("AudioRouteSubIndex")->addTextElement ("0");
            route->createNewChildElement ("AudioRouteChannelBitmap")->addTextElement ("3");
            route->createNewChildElement ("InsertsEnabled")->addTextElement ("True");

            add (inst, "Send1", six (pad.send1));
            add (inst, "Send2", six (pad.send2));
            add (inst, "Send3", "0.000000");
            add (inst, "Send4", "0.000000");
            add (inst, "Volume", six (pad.volume));
            add (inst, "Mute", pad.mute ? "True" : "False");
            add (inst, "Solo", pad.solo ? "True" : "False");
            add (inst, "Pan", six (pad.pan));
            add (inst, "AutomationFilter", "1");
            add (inst, "FilterKeytrack", six (pad.filterKeytrack));
            add (inst, "FilterType", juce::String (pad.filterType));
            add (inst, "Cutoff", six (pad.filterCutoff01));
            add (inst, "Resonance", six (pad.filterResonance01));
            add (inst, "FilterEnvAmt", six (pad.filterEnvAmount));
            add (inst, "AfterTouchToFilter", six (pad.afterTouchToFilter));
            add (inst, "VelocityToFilter", six (pad.velocityToFilter));
            add (inst, "VelocityToFilterEnvelope", six (pad.velocityToFilterEnvelope));
            add (inst, "VelocityToStart", six (pad.velocityToStart));
            add (inst, "VelocityToFilterAttack", six (pad.velocityToFilterAttack));
            add (inst, "FilterAttack", six ((float) (pad.filterEnv.attackMs / 1000.0)));
            add (inst, "FilterDecay", six ((float) (pad.filterEnv.decayMs / 1000.0)));
            add (inst, "FilterSustain", six ((float) pad.filterEnv.sustain));
            add (inst, "FilterRelease", six ((float) (pad.filterEnv.releaseMs / 1000.0)));
            add (inst, "FilterAttackCurve", six ((float) pad.filterEnv.attackCurve));
            add (inst, "FilterDecayCurve", six ((float) pad.filterEnv.decayCurve));
            add (inst, "FilterReleaseCurve", six ((float) pad.filterEnv.releaseCurve));
            add (inst, "FilterHold", six ((float) (pad.filterEnv.holdMs / 1000.0)));
            add (inst, "FilterDecayType", pad.filterEnv.decayType ? "True" : "False");
            add (inst, "FilterADEnvelope", pad.filterEnv.adEnvelope ? "True" : "False");
            add (inst, "VolumeHold", six ((float) (pad.ampEnv.holdMs / 1000.0)));
            add (inst, "VolumeDecayType", pad.ampEnv.decayType ? "True" : "False");
            add (inst, "VolumeADEnvelope", pad.ampEnv.adEnvelope ? "True" : "False");
            add (inst, "VolumeAttack", six ((float) (pad.ampEnv.attackMs / 1000.0)));
            add (inst, "VolumeDecay", six ((float) (pad.ampEnv.decayMs / 1000.0)));
            add (inst, "VolumeSustain", six ((float) pad.ampEnv.sustain));
            add (inst, "VolumeRelease", six ((float) (pad.ampEnv.releaseMs / 1000.0)));
            add (inst, "VolumeAttackCurve", six ((float) pad.ampEnv.attackCurve));
            add (inst, "VolumeDecayCurve", six ((float) pad.ampEnv.decayCurve));
            add (inst, "VolumeReleaseCurve", six ((float) pad.ampEnv.releaseCurve));
            add (inst, "PitchHold", six ((float) (pad.pitchEnv.holdMs / 1000.0)));
            add (inst, "PitchDecayType", pad.pitchEnv.decayType ? "True" : "False");
            add (inst, "PitchADEnvelope", pad.pitchEnv.adEnvelope ? "True" : "False");
            add (inst, "PitchAttack", six ((float) (pad.pitchEnv.attackMs / 1000.0)));
            add (inst, "PitchDecay", six ((float) (pad.pitchEnv.decayMs / 1000.0)));
            add (inst, "PitchSustain", six ((float) pad.pitchEnv.sustain));
            add (inst, "PitchRelease", six ((float) (pad.pitchEnv.releaseMs / 1000.0)));
            add (inst, "PitchAttackCurve", six ((float) pad.pitchEnv.attackCurve));
            add (inst, "PitchDecayCurve", six ((float) pad.pitchEnv.decayCurve));
            add (inst, "PitchReleaseCurve", six ((float) pad.pitchEnv.releaseCurve));
            add (inst, "PitchEnvAmount", six (pad.pitchEnvAmount));
            add (inst, "VelocityToPitch", six (pad.velocityToPitch));
            add (inst, "VelocityToVolumeAttack", six (pad.velocityToVolumeAttack));
            add (inst, "VelocitySensitivity", six (pad.velocitySensitivity));
            add (inst, "VelocityToPan", six (pad.velocityToPan));
            add (inst, "RandomizationScale", six (pad.randomizationScale));
            add (inst, "AttackRandom", six (pad.attackRandom));
            add (inst, "DecayRandom", six (pad.decayRandom));
            add (inst, "CutoffRandom", six (pad.cutoffRandom));
            add (inst, "ResonanceRandom", six (pad.resonanceRandom));
            add (inst, "DecayRandom", "0.000000");
            add (inst, "CutoffRandom", "0.000000");
            add (inst, "ResonanceRandom", "0.000000");

            auto* lfo = inst.createNewChildElement ("LFO");
            lfo->setAttribute ("LfoNum", "0");
            add (*lfo, "Type", lfoTypeName (pad.lfoType));
            add (*lfo, "Rate", six ((float) pad.lfoRate));
            add (*lfo, "Sync", juce::String (pad.lfoSync));
            add (*lfo, "Reset", pad.lfoReset ? "True" : "False");
            add (*lfo, "LfoPitch", six ((float) pad.lfoPitch));
            add (*lfo, "LfoCutoff", six ((float) pad.lfoCutoff));
            add (*lfo, "LfoVolume", six ((float) pad.lfoVolume));
            add (*lfo, "LfoPan", six ((float) pad.lfoPan));

            inst.createNewChildElement ("DrumPadEffects");
            add (inst, "TuneCoarse", juce::String (pad.pitch));
            add (inst, "TuneFine", "0");
            add (inst, "Mono", pad.mono ? "True" : "False");
            add (inst, "Polyphony", juce::String (pad.polyphony));
            add (inst, "LowNote", juce::String (pad.lowNote));
            add (inst, "HighNote", juce::String (pad.highNote));
            add (inst, "IgnoreBaseNote", "False");
            add (inst, "ZonePlay", "1");
            add (inst, "MuteGroup", juce::String (pad.muteGroup));
            add (inst, "MuteTarget1", juce::String (pad.muteTargets[0]));
            add (inst, "MuteTarget2", juce::String (pad.muteTargets[1]));
            add (inst, "MuteTarget3", juce::String (pad.muteTargets[2]));
            add (inst, "MuteTarget4", juce::String (pad.muteTargets[3]));
            add (inst, "SimultTarget1", juce::String (pad.simultTargets[0]));
            add (inst, "SimultTarget2", juce::String (pad.simultTargets[1]));
            add (inst, "SimultTarget3", juce::String (pad.simultTargets[2]));
            add (inst, "SimultTarget4", juce::String (pad.simultTargets[3]));
            add (inst, "TriggerMode", pad.triggerMode == DrumTriggerMode::Gate ? "1" : "0");
            add (inst, "WarpTempo", six ((float) pad.warpTempo));
            add (inst, "BpmLock", pad.bpmLock ? "True" : "False");
            add (inst, "WarpEnable", pad.warpEnable ? "True" : "False");
            add (inst, "StretchPercentage", juce::String (pad.stretchPct));
            // ChordStudio extension, namespaced so MPC ignores it and the raw
            // MPC FilterType index is never guessed at.
            add (inst, "ChordStudioFilterShape", juce::String (pad.csFilterShape));
            // Mono glide time (ms). No MPC drum-program field is known to hold
            // it, so it travels as a namespaced extension rather than a guess.
            add (inst, "ChordStudioGlideMs", juce::String (pad.glideMs));

            auto* layers = inst.createNewChildElement ("Layers");

            for (int layerNumber = 1; layerNumber <= kDrumLayerCount; ++layerNumber)
            {
                auto* layer = layers->createNewChildElement ("Layer");
                layer->setAttribute ("number", layerNumber);

                const DrumLayer& src = layerNumber == 1
                                           ? pad.layer
                                           : pad.altLayers[(size_t) (layerNumber - 2)];
                const bool layerActive = layerNumber == 1 ? active : (active && src.active);
                writeLayer (*layer, src, layerActive);
            }
        }

        juce::String programPadsJson()
        {
            juce::String pads;

            for (int i = 0; i < 128; ++i)
            {
                if (i > 0)
                    pads << ",";

                pads << "\"value" << i << "\":0";
            }

            return "{\"ProgramPads-v2.10\":{\"Universal\":{\"value0\":true},"
                   "\"Type\":{\"value0\":4},\"universalPad\":7775,\"pads\":{"
                   + pads + "},\"UnusedPads\":{\"value0\":1}}}";
        }
    }

    bool importXpm (const juce::File& file, DrumProgramSettings& out, juce::String& error)
    {
        error.clear();

        if (! file.existsAsFile())
        {
            error = "File not found: " + file.getFullPathName();
            return false;
        }

        // An .xpm is untrusted input: refuse to parse unbounded files into
        // memory at all. 32MB is far beyond any legitimate program.
        constexpr juce::int64 kMaxXpmFileBytes = 32 * 1024 * 1024;

        if (file.getSize() > kMaxXpmFileBytes)
        {
            error = "Program file too large";
            return false;
        }

        const auto text = file.loadFileAsString();

        if (safe::xmlDepthExceeds (text, safe::kMaxXmlDepth))
        {
            error = "Not a valid .xpm (XML) file";
            return false;
        }

        auto doc = juce::XmlDocument::parse (text);

        if (doc == nullptr)
        {
            error = "Not a valid .xpm (XML) file";
            return false;
        }

        auto* program = doc->getChildByName ("Program");

        if (program == nullptr)
        {
            error = "Missing <Program> element";
            return false;
        }

        out = makeDefaultDrumProgram();

        if (auto* instruments = program->getChildByName ("Instruments"))
        {
            int padIndex = 0;

            for (auto* instrument : instruments->getChildIterator())
            {
                if (padIndex >= kDrumPadCount)
                    break;

                if (instrument == nullptr || ! instrument->hasTagName ("Instrument"))
                    continue;

                auto& pad = out.pads[padIndex];

                pad.volume = juce::jlimit (0.0f, 2.0f, floatOf (*instrument, "Volume", pad.volume));
                pad.pan = juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "Pan", pad.pan));
                pad.mute = boolOf (*instrument, "Mute", pad.mute);
                pad.solo = boolOf (*instrument, "Solo", pad.solo);
                pad.mono = boolOf (*instrument, "Mono", pad.mono);
                // An .xpm is untrusted input -- it can come from any MPC or be
                // hand-edited. Pad indices were already range-checked; these
                // fields were not, and they feed voice allocation and velocity
                // matching directly.
                pad.polyphony = juce::jlimit (0, kDrumMaxPolyphony,
                                              intOf (*instrument, "Polyphony", pad.polyphony));
                pad.muteGroup = juce::jlimit (0, kDrumMaxMuteGroup,
                                              intOf (*instrument, "MuteGroup", pad.muteGroup));
                pad.pitch = juce::jlimit (-64, 64, intOf (*instrument, "TuneCoarse", pad.pitch));
                pad.send1 = juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "Send1", pad.send1));
                pad.send2 = juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "Send2", pad.send2));
                pad.outputChannel = padIndex % kDrumChannelCount;

                const int trigger = intOf (*instrument, "TriggerMode", 0);
                pad.triggerMode = trigger == 1 ? DrumTriggerMode::Gate : DrumTriggerMode::OneShot;

                // Per-pad sound design + passthrough. MPC's FilterType is an
                // opaque index into its own menu, so it round-trips raw.
                pad.filterType = juce::jlimit (0, 255, intOf (*instrument, "FilterType", pad.filterType));
                pad.filterCutoff01 = juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "Cutoff", pad.filterCutoff01));
                pad.filterResonance01 =
                    juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "Resonance", pad.filterResonance01));
                pad.filterEnvAmount =
                    juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "FilterEnvAmt", pad.filterEnvAmount));
                pad.filterKeytrack =
                    juce::jlimit (-1.0f, 1.0f, floatOf (*instrument, "FilterKeytrack", pad.filterKeytrack));
                pad.afterTouchToFilter =
                    juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "AfterTouchToFilter", pad.afterTouchToFilter));
                pad.velocityToFilter =
                    juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "VelocityToFilter", pad.velocityToFilter));
                pad.velocityToFilterEnvelope = juce::jlimit (0.0f, 1.0f,
                    floatOf (*instrument, "VelocityToFilterEnvelope", pad.velocityToFilterEnvelope));
                pad.velocityToStart =
                    juce::jlimit (0.0f, 1.0f, floatOf (*instrument, "VelocityToStart", pad.velocityToStart));
                pad.csFilterShape = juce::jlimit (0, 5, intOf (*instrument, "ChordStudioFilterShape",
                                                               pad.csFilterShape));
                pad.glideMs = juce::jlimit (0.0, 5000.0,
                    (double) floatOf (*instrument, "ChordStudioGlideMs", (float) pad.glideMs));

                // MPC's FilterType index is opaque, so an imported kit's filter
                // is inaudible unless we pick a shape. When the pad carries real
                // filter data and no ChordStudioFilterShape extension, default to
                // LP4 (MPC's common "Low 4"): the filter now actually closes as
                // MPC intended instead of silently bypassing. Cutoff 1.0 is the
                // fully-open default, so pads whose filter was never touched stay
                // inaudible (the renderer bypasses at cutoff >= 0.9999).
                if (pad.csFilterShape == 0
                    && (pad.filterType != 0 || pad.filterCutoff01 < 0.999f
                        || pad.filterResonance01 > 0.001f || pad.filterEnvAmount > 0.001f))
                    pad.csFilterShape = 2;

                // MPC stores envelope segment times in a 0..1 seconds-ish range;
                // the model keeps them in milliseconds.
                pad.filterEnv.attackMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "FilterAttack", (float) (pad.filterEnv.attackMs / 1000.0)));
                pad.filterEnv.decayMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "FilterDecay", (float) (pad.filterEnv.decayMs / 1000.0)));
                pad.filterEnv.sustain = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "FilterSustain", (float) pad.filterEnv.sustain));
                pad.filterEnv.releaseMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "FilterRelease", (float) (pad.filterEnv.releaseMs / 1000.0)));
                pad.filterEnv.attackCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "FilterAttackCurve", (float) pad.filterEnv.attackCurve));
                pad.filterEnv.decayCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "FilterDecayCurve", (float) pad.filterEnv.decayCurve));
                pad.filterEnv.releaseCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "FilterReleaseCurve", (float) pad.filterEnv.releaseCurve));
                pad.filterEnv.holdMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "FilterHold", (float) (pad.filterEnv.holdMs / 1000.0)));
                pad.filterEnv.decayType = boolOf (*instrument, "FilterDecayType", pad.filterEnv.decayType);
                pad.filterEnv.adEnvelope = boolOf (*instrument, "FilterADEnvelope", pad.filterEnv.adEnvelope);

                pad.ampEnv.attackMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "VolumeAttack", (float) (pad.ampEnv.attackMs / 1000.0)));
                pad.ampEnv.decayMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "VolumeDecay", (float) (pad.ampEnv.decayMs / 1000.0)));
                pad.ampEnv.sustain = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "VolumeSustain", (float) pad.ampEnv.sustain));
                pad.ampEnv.releaseMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "VolumeRelease", (float) (pad.ampEnv.releaseMs / 1000.0)));
                pad.ampEnv.holdMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "VolumeHold", (float) (pad.ampEnv.holdMs / 1000.0)));
                pad.ampEnv.attackCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "VolumeAttackCurve", (float) pad.ampEnv.attackCurve));
                pad.ampEnv.decayCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "VolumeDecayCurve", (float) pad.ampEnv.decayCurve));
                pad.ampEnv.releaseCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "VolumeReleaseCurve", (float) pad.ampEnv.releaseCurve));
                pad.ampEnv.decayType = boolOf (*instrument, "VolumeDecayType", pad.ampEnv.decayType);
                pad.ampEnv.adEnvelope = boolOf (*instrument, "VolumeADEnvelope", pad.ampEnv.adEnvelope);

                pad.pitchEnv.attackMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "PitchAttack", (float) (pad.pitchEnv.attackMs / 1000.0)));
                pad.pitchEnv.decayMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "PitchDecay", (float) (pad.pitchEnv.decayMs / 1000.0)));
                pad.pitchEnv.sustain = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "PitchSustain", (float) pad.pitchEnv.sustain));
                pad.pitchEnv.releaseMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "PitchRelease", (float) (pad.pitchEnv.releaseMs / 1000.0)));
                pad.pitchEnv.holdMs = juce::jlimit (0.0, 60000.0,
                    1000.0 * (double) floatOf (*instrument, "PitchHold", (float) (pad.pitchEnv.holdMs / 1000.0)));
                pad.pitchEnv.attackCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "PitchAttackCurve", (float) pad.pitchEnv.attackCurve));
                pad.pitchEnv.decayCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "PitchDecayCurve", (float) pad.pitchEnv.decayCurve));
                pad.pitchEnv.releaseCurve = juce::jlimit (0.0, 1.0,
                    (double) floatOf (*instrument, "PitchReleaseCurve", (float) pad.pitchEnv.releaseCurve));
                pad.pitchEnv.decayType = boolOf (*instrument, "PitchDecayType", pad.pitchEnv.decayType);
                pad.pitchEnv.adEnvelope = boolOf (*instrument, "PitchADEnvelope", pad.pitchEnv.adEnvelope);
                pad.pitchEnvAmount = juce::jlimit (0.0f, 1.0f,
                                                   floatOf (*instrument, "PitchEnvAmount", pad.pitchEnvAmount));

                pad.velocitySensitivity = juce::jlimit (0.0f, 1.0f,
                                                        floatOf (*instrument, "VelocitySensitivity", pad.velocitySensitivity));
                pad.velocityToPitch = juce::jlimit (0.0f, 1.0f,
                                                    floatOf (*instrument, "VelocityToPitch", pad.velocityToPitch));
                pad.velocityToVolumeAttack = juce::jlimit (0.0f, 1.0f,
                    floatOf (*instrument, "VelocityToVolumeAttack", pad.velocityToVolumeAttack));
                pad.velocityToPan = juce::jlimit (0.0f, 1.0f,
                                                  floatOf (*instrument, "VelocityToPan", pad.velocityToPan));
                pad.randomizationScale = juce::jlimit (0.0f, 1.0f,
                                                       floatOf (*instrument, "RandomizationScale", pad.randomizationScale));
                pad.attackRandom = juce::jlimit (0.0f, 1.0f,
                                                 floatOf (*instrument, "AttackRandom", pad.attackRandom));
                pad.decayRandom = juce::jlimit (0.0f, 1.0f,
                                                floatOf (*instrument, "DecayRandom", pad.decayRandom));
                pad.cutoffRandom = juce::jlimit (0.0f, 1.0f,
                                                 floatOf (*instrument, "CutoffRandom", pad.cutoffRandom));
                pad.resonanceRandom = juce::jlimit (0.0f, 1.0f,
                                                    floatOf (*instrument, "ResonanceRandom", pad.resonanceRandom));
                pad.velocityToFilterAttack = juce::jlimit (0.0f, 1.0f,
                                                           floatOf (*instrument, "VelocityToFilterAttack",
                                                                    pad.velocityToFilterAttack));

                pad.muteTargets[0] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "MuteTarget1", pad.muteTargets[0]));
                pad.muteTargets[1] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "MuteTarget2", pad.muteTargets[1]));
                pad.muteTargets[2] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "MuteTarget3", pad.muteTargets[2]));
                pad.muteTargets[3] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "MuteTarget4", pad.muteTargets[3]));
                pad.simultTargets[0] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "SimultTarget1", pad.simultTargets[0]));
                pad.simultTargets[1] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "SimultTarget2", pad.simultTargets[1]));
                pad.simultTargets[2] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "SimultTarget3", pad.simultTargets[2]));
                pad.simultTargets[3] = juce::jlimit (0, kDrumPadCount, intOf (*instrument, "SimultTarget4", pad.simultTargets[3]));

                pad.warpTempo = juce::jlimit (1.0, 400.0, (double) floatOf (*instrument, "WarpTempo", (float) pad.warpTempo));
                pad.bpmLock = boolOf (*instrument, "BpmLock", pad.bpmLock);
                pad.warpEnable = boolOf (*instrument, "WarpEnable", pad.warpEnable);
                pad.stretchPct = juce::jlimit (1, 2000, intOf (*instrument, "StretchPercentage", pad.stretchPct));

                pad.lowNote = juce::jlimit (0, 127, intOf (*instrument, "LowNote", pad.lowNote));
                pad.highNote = juce::jlimit (0, 127, intOf (*instrument, "HighNote", pad.highNote));

                if (auto* route = instrument->getChildByName ("AudioRoute"))
                    pad.audioRoute = juce::jlimit (0, 255, intOf (*route, "AudioRoute", pad.audioRoute));

                if (auto* lfo = instrument->getChildByName ("LFO"))
                {
                    const juce::String type = textOf (*lfo, "Type", lfoTypeName (pad.lfoType));
                    pad.lfoType = type == "Sine" ? 0 : type == "Triangle" ? 1
                                  : type == "Saw" ? 2 : type == "Square" ? 3
                                  : type == "S&H" ? 4 : 0;
                    pad.lfoRate = juce::jlimit (0.0, 1000.0, (double) floatOf (*lfo, "Rate", (float) pad.lfoRate));
                    pad.lfoSync = juce::jlimit (0, 16, intOf (*lfo, "Sync", pad.lfoSync));
                    pad.lfoReset = boolOf (*lfo, "Reset", pad.lfoReset);
                    pad.lfoPitch = juce::jlimit (-100.0, 100.0, (double) floatOf (*lfo, "LfoPitch", (float) pad.lfoPitch));
                    pad.lfoCutoff = juce::jlimit (-100.0, 100.0, (double) floatOf (*lfo, "LfoCutoff", (float) pad.lfoCutoff));
                    pad.lfoVolume = juce::jlimit (-100.0, 100.0, (double) floatOf (*lfo, "LfoVolume", (float) pad.lfoVolume));
                    pad.lfoPan = juce::jlimit (-100.0, 100.0, (double) floatOf (*lfo, "LfoPan", (float) pad.lfoPan));
                }

                if (auto* layers = instrument->getChildByName ("Layers"))
                {
                    // MPC pads carry up to four velocity layers. The layer is
                    // identified by its `number` attribute (1 = primary), not by
                    // the order the elements happen to appear in.
                    for (auto* layerXml : layers->getChildIterator())
                    {
                        if (layerXml == nullptr || ! layerXml->hasTagName ("Layer"))
                            continue;

                        const int number = layerXml->getIntAttribute ("number", 0);

                        if (number < 1 || number > kDrumLayerCount)
                            continue;

                        DrumLayer* target = number == 1
                                                ? &pad.layer
                                                : &pad.altLayers[(size_t) (number - 2)];
                        readLayerXml (*layerXml, *target);
                    }
                }

                ++padIndex;
            }
        }

        if (auto* noteMap = program->getChildByName ("PadNoteMap"))
        {
            for (auto* padNote : noteMap->getChildIterator())
            {
                if (padNote == nullptr || ! padNote->hasTagName ("PadNote"))
                    continue;

                const int number = padNote->getIntAttribute ("number", 0);

                if (number < 1 || number > kDrumPadCount)
                    continue;

                if (auto* note = padNote->getChildByName ("Note"))
                    out.pads[number - 1].padNote =
                        juce::jlimit (0, 127, note->getAllSubText().getIntValue());
            }
        }

        return true;
    }

    bool exportXpm (const DrumProgramSettings& program, const juce::File& file,
                    const juce::String& programName, juce::String& error)
    {
        error.clear();

        juce::XmlElement root ("MPCVObject");

        auto* version = root.createNewChildElement ("Version");
        version->createNewChildElement ("File_Version")->addTextElement ("2.1");
        version->createNewChildElement ("Application")->addTextElement ("MPC-V");
        version->createNewChildElement ("Application_Version")->addTextElement ("2.10.0.82");
        version->createNewChildElement ("Platform")->addTextElement ("Windows");

        auto* prog = root.createNewChildElement ("Program");
        prog->setAttribute ("type", "Drum");
        prog->createNewChildElement ("ProgramName")->addTextElement (programName);
        prog->createNewChildElement ("ProgramPads-v2.10")->addTextElement (programPadsJson());
        add (*prog, "CueBusEnable", "False");

        auto* route = prog->createNewChildElement ("AudioRoute");
        route->createNewChildElement ("AudioRoute")->addTextElement ("2");
        route->createNewChildElement ("AudioRouteSubIndex")->addTextElement ("0");
        route->createNewChildElement ("AudioRouteChannelBitmap")->addTextElement ("3");
        route->createNewChildElement ("InsertsEnabled")->addTextElement ("True");

        add (*prog, "Send1", "0.000000");
        add (*prog, "Send2", "0.000000");
        add (*prog, "Send3", "0.000000");
        add (*prog, "Send4", "0.000000");
        add (*prog, "Volume", "0.760870");
        add (*prog, "Mute", "False");
        add (*prog, "Solo", "False");
        add (*prog, "Pan", "0.500000");
        add (*prog, "AutomationFilter", "1");
        add (*prog, "Pitch", "0.000000");
        add (*prog, "TuneCoarse", "0");
        add (*prog, "TuneFine", "0");
        add (*prog, "Mono", "False");
        add (*prog, "Program_Polyphony", juce::String (program.programPolyphony));
        add (*prog, "PortamentoTime", "0.000000");
        add (*prog, "PortamentoLegato", "False");
        add (*prog, "PortamentoQuantized", "False");
        add (*prog, "Program.Xfader.Route", "0");

        auto* instruments = prog->createNewChildElement ("Instruments");

        for (int i = 0; i < kDrumPadCount; ++i)
        {
            auto* inst = instruments->createNewChildElement ("Instrument");

            // A pad counts as loaded when any of its four layers is active or
            // named; an unloaded pad (a default DrumPad{}) is written inactive
            // so MPC shows pads 65-128 as empty rather than as silent hits.
            const auto& p = program.pads[i];
            bool active = p.layer.active || ! p.layer.sampleName.empty();

            for (const auto& alt : p.altLayers)
                active = active || alt.active || ! alt.sampleName.empty();

            writeInstrument (*inst, i + 1, p, active);
        }

        auto* noteMap = prog->createNewChildElement ("PadNoteMap");

        for (int i = 0; i < kDrumPadCount; ++i)
        {
            auto* padNote = noteMap->createNewChildElement ("PadNote");
            padNote->setAttribute ("number", i + 1);

            const int note = i < kDrumPadCount ? program.pads[i].padNote : defaultPadNote (i);
            padNote->createNewChildElement ("Note")->addTextElement (juce::String (note));
        }

        prog->createNewChildElement ("PadGroupMap");
        prog->createNewChildElement ("QLinkAssignments");

        if (! root.writeTo (file, juce::XmlElement::TextFormat {}))
        {
            error = "Could not write " + file.getFullPathName();
            return false;
        }

        return true;
    }
}
