#include "DrumKitFile.h"
#include "DrumProgram.h"
#include "util/SafeParse.h"
#include "util/SafePath.h"

#include <cmath>

namespace cs
{
    namespace
    {
        // Legacy row: one digit per step, 0 = off, 1-9 = level. Kept so kits
        // stay readable by older builds; the exact velocities are in "velN".
        juce::String velocityRow (const StepSequencer& pattern, int pad)
        {
            juce::String row;

            for (int step = 0; step < pattern.length(); ++step)
            {
                const float velocity = pattern.stepVelocity (pad, step);
                const int digit = velocity <= 0.0f ? 0 : juce::jlimit (1, 9, (int) std::lround (velocity * 9.0f));
                // Append the character, not its code: `row << (cond ? '0' :
                // (juce_wchar) ...)` promoted to int and wrote "48" per empty
                // step, so every saved pattern reloaded with all steps on.
                row += juce::String::charToString ((juce::juce_wchar) ('0' + digit));
            }

            return row;
        }

        // Exact per-step velocities: comma-separated, 0 = off.
        juce::String exactVelocityRow (const StepSequencer& pattern, int pad)
        {
            juce::StringArray values;

            for (int step = 0; step < pattern.length(); ++step)
            {
                const float velocity = pattern.stepVelocity (pad, step);
                values.add (velocity <= 0.0f ? juce::String ("0") : juce::String ((double) velocity, 8));
            }

            return values.joinIntoString (",");
        }

        void readExactVelocityRow (StepSequencer& pattern, int pad, const juce::String& row)
        {
            juce::StringArray values;
            values.addTokens (row.substring (0, 16 * kDrumMaxSteps), ",", {});

            for (int step = 0; step < values.size() && step < pattern.length(); ++step)
            {
                const float v = values[step].getFloatValue();

                if (std::isfinite (v) && v > 0.0f)
                    pattern.setStep (pad, step, true, juce::jlimit (0.0f, 1.0f, v));
            }
        }

        void readVelocityRow (StepSequencer& pattern, int pad, juce::String row)
        {
            // Rows written by the broken writer above hold the decimal code of
            // each digit ("48" = off, "49".."57" = 1..9). They are exactly
            // twice the pattern length and made only of such pairs; decode
            // them instead of reading every digit as a hit.
            if (row.length() == 2 * pattern.length() && row.containsOnly ("0123456789"))
            {
                juce::String decoded;
                bool pairs = true;

                for (int i = 0; i + 1 < row.length() && pairs; i += 2)
                {
                    const int code = row.substring (i, i + 2).getIntValue();
                    pairs = code >= 48 && code <= 57;
                    decoded += juce::String::charToString ((juce::juce_wchar) code);
                }

                if (pairs)
                    row = decoded;
            }

            for (int step = 0; step < row.length() && step < pattern.length(); ++step)
            {
                const auto c = row[step];
                const int digit = (int) (c - '0');

                if (digit > 0 && digit <= 9)
                    pattern.setStep (pad, step, true, (float) digit / 9.0f);
            }
        }

        // Secondary layer serialization (layers 2..4). Layer 1 keeps the flat
        // pad attributes for backward compatibility; the rest are child
        // elements so an existing kit still loads.
        void setLayerAttrs (juce::XmlElement& e, const DrumLayer& l)
        {
            e.setAttribute ("active", l.active);
            e.setAttribute ("volume", l.volume);
            e.setAttribute ("pan", l.pan);
            e.setAttribute ("tuneCoarse", l.tuneCoarse);
            e.setAttribute ("tuneFine", l.tuneFine);
            e.setAttribute ("velStart", l.velStart);
            e.setAttribute ("velEnd", l.velEnd);
            e.setAttribute ("direction", l.direction);
            e.setAttribute ("sampleStart", l.sampleStart);
            e.setAttribute ("sampleEnd", l.sampleEnd);
            e.setAttribute ("loopStart", l.loopStart);
            e.setAttribute ("loopEnd", l.loopEnd);
            e.setAttribute ("loop", l.loop);
            e.setAttribute ("loopMode", l.loopMode);
            e.setAttribute ("loopCrossfade", l.loopCrossfadeSamples);
            e.setAttribute ("attackMs", l.attackMs);
            e.setAttribute ("releaseMs", l.releaseMs);
            e.setAttribute ("rootNote", l.rootNote);
            e.setAttribute ("keyTrack", l.keyTrack);
            e.setAttribute ("sampleName", juce::String (l.sampleName));
            e.setAttribute ("sliceStart", l.sliceStart);
            e.setAttribute ("sliceEnd", l.sliceEnd);
            e.setAttribute ("offset", l.offset);
            e.setAttribute ("pitchRandom", l.pitchRandom);
            e.setAttribute ("volumeRandom", l.volumeRandom);
            e.setAttribute ("panRandom", l.panRandom);
            e.setAttribute ("offsetRandom", l.offsetRandom);
        }

        void getLayerAttrs (const juce::XmlElement& e, DrumLayer& l)
        {
            l.active = e.getBoolAttribute ("active", l.active);
            l.volume = juce::jlimit (0.0f, 2.0f, (float) e.getDoubleAttribute ("volume", l.volume));
            l.pan = juce::jlimit (0.0f, 1.0f, (float) e.getDoubleAttribute ("pan", l.pan));
            l.tuneCoarse = juce::jlimit (-64, 64, e.getIntAttribute ("tuneCoarse", l.tuneCoarse));
            l.tuneFine = juce::jlimit (-1.0f, 1.0f, (float) e.getDoubleAttribute ("tuneFine", l.tuneFine));
            l.velStart = juce::jlimit (0, 127, e.getIntAttribute ("velStart", l.velStart));
            l.velEnd = juce::jlimit (l.velStart, 127, e.getIntAttribute ("velEnd", l.velEnd));
            l.direction = e.getIntAttribute ("direction", l.direction) == 1 ? 1 : 0;
            l.sampleStart = juce::jmax (0, e.getIntAttribute ("sampleStart", l.sampleStart));

            const int sampleEnd = e.getIntAttribute ("sampleEnd", 0);
            l.sampleEnd = sampleEnd > 0 ? sampleEnd : -1;

            l.loopStart = juce::jmax (0, e.getIntAttribute ("loopStart", l.loopStart));

            const int loopEnd = e.getIntAttribute ("loopEnd", 0);
            l.loopEnd = loopEnd > 0 ? loopEnd : -1;

            l.loop = e.getBoolAttribute ("loop", l.loop);
            l.loopMode = e.getIntAttribute ("loopMode", l.loopMode) == 1 ? 1 : 0;
            l.loopCrossfadeSamples = juce::jmax (0, e.getIntAttribute ("loopCrossfade", l.loopCrossfadeSamples));
            l.attackMs = juce::jlimit (0.0, 2000.0, e.getDoubleAttribute ("attackMs", l.attackMs));
            l.releaseMs = juce::jlimit (0.0, 5000.0, e.getDoubleAttribute ("releaseMs", l.releaseMs));
            l.rootNote = juce::jlimit (0, 127, e.getIntAttribute ("rootNote", l.rootNote));
            l.keyTrack = e.getBoolAttribute ("keyTrack", l.keyTrack);
            l.sampleName = e.getStringAttribute ("sampleName").substring (0, 1024).toStdString();

            // Slice region (v2): the authoritative playable extents on MPC.
            l.sliceStart = juce::jmax (0, e.getIntAttribute ("sliceStart", l.sliceStart));

            const int sliceEnd = e.getIntAttribute ("sliceEnd", 0);
            l.sliceEnd = sliceEnd >= 0 ? sliceEnd : -1;

            l.offset = juce::jmax (0, e.getIntAttribute ("offset", l.offset));
            l.pitchRandom = juce::jlimit (0.0f, 1.0f, (float) e.getDoubleAttribute ("pitchRandom", l.pitchRandom));
            l.volumeRandom = juce::jlimit (0.0f, 1.0f, (float) e.getDoubleAttribute ("volumeRandom", l.volumeRandom));
            l.panRandom = juce::jlimit (0.0f, 1.0f, (float) e.getDoubleAttribute ("panRandom", l.panRandom));
            l.offsetRandom = juce::jlimit (0.0f, 1.0f, (float) e.getDoubleAttribute ("offsetRandom", l.offsetRandom));
        }
    }

    bool saveDrumKit (const DrumKitData& kit, const juce::File& file, juce::String& error)
    {
        error.clear();

        juce::XmlElement root ("ChordStudioKit");
        root.setAttribute ("version", 2);

        auto* program = root.createNewChildElement ("Program");
        program->setAttribute ("polyphony", kit.program.programPolyphony);

        auto* pads = program->createNewChildElement ("Pads");

        for (int i = 0; i < kDrumPadCount; ++i)
        {
            const auto& p = kit.program.pads[i];
            auto* pad = pads->createNewChildElement ("Pad");
            pad->setAttribute ("index", i);
            pad->setAttribute ("note", p.padNote);
            pad->setAttribute ("channel", p.outputChannel);
            pad->setAttribute ("volume", p.volume);
            pad->setAttribute ("pan", p.pan);
            pad->setAttribute ("pitch", p.pitch);
            pad->setAttribute ("mute", p.mute);
            pad->setAttribute ("solo", p.solo);
            pad->setAttribute ("mono", p.mono);
            pad->setAttribute ("glideMs", p.glideMs);
            pad->setAttribute ("polyphony", p.polyphony);
            pad->setAttribute ("muteGroup", p.muteGroup);
            pad->setAttribute ("trigger", p.triggerMode == DrumTriggerMode::Gate ? "gate" : "oneshot");
            pad->setAttribute ("send1", p.send1);
            pad->setAttribute ("send2", p.send2);
            pad->setAttribute ("active", p.layer.active);
            pad->setAttribute ("layerVolume", p.layer.volume);
            pad->setAttribute ("layerPan", p.layer.pan);
            pad->setAttribute ("tuneCoarse", p.layer.tuneCoarse);
            pad->setAttribute ("tuneFine", p.layer.tuneFine);
            pad->setAttribute ("velStart", p.layer.velStart);
            pad->setAttribute ("velEnd", p.layer.velEnd);
            pad->setAttribute ("direction", p.layer.direction);
            pad->setAttribute ("sampleStart", p.layer.sampleStart);
            pad->setAttribute ("sampleEnd", p.layer.sampleEnd);
            pad->setAttribute ("loopStart", p.layer.loopStart);
            pad->setAttribute ("loopEnd", p.layer.loopEnd);
            pad->setAttribute ("loop", p.layer.loop);
            pad->setAttribute ("loopMode", p.layer.loopMode);
            pad->setAttribute ("loopCrossfade", p.layer.loopCrossfadeSamples);
            pad->setAttribute ("attackMs", p.layer.attackMs);
            pad->setAttribute ("releaseMs", p.layer.releaseMs);
            pad->setAttribute ("rootNote", p.layer.rootNote);
            pad->setAttribute ("keyTrack", p.layer.keyTrack);
            pad->setAttribute ("sampleName", juce::String (p.layer.sampleName));
            pad->setAttribute ("layerPitchRandom", p.layer.pitchRandom);
            pad->setAttribute ("layerVolumeRandom", p.layer.volumeRandom);
            pad->setAttribute ("layerPanRandom", p.layer.panRandom);
            pad->setAttribute ("layerOffsetRandom", p.layer.offsetRandom);
            // v2 sound design: per-pad filter + amp envelope + routing. MPC's
            // FilterType round-trips raw; the ChordStudio filter shape is
            // namespaced by name so it never collides with the MPC index.
            pad->setAttribute ("filterType", p.filterType);
            pad->setAttribute ("filterCutoff", p.filterCutoff01);
            pad->setAttribute ("filterResonance", p.filterResonance01);
            pad->setAttribute ("filterEnvAmount", p.filterEnvAmount);
            pad->setAttribute ("csFilterShape", p.csFilterShape);
            pad->setAttribute ("ampAttackMs", p.ampEnv.attackMs);
            pad->setAttribute ("ampDecayMs", p.ampEnv.decayMs);
            pad->setAttribute ("ampSustain", p.ampEnv.sustain);
            pad->setAttribute ("ampReleaseMs", p.ampEnv.releaseMs);
            pad->setAttribute ("ampHoldMs", p.ampEnv.holdMs);
            pad->setAttribute ("audioRoute", p.audioRoute);
            // Full filter block (MPC FilterType raw + our shape + envelopes).
            pad->setAttribute ("filterKeytrack", p.filterKeytrack);
            pad->setAttribute ("afterTouchToFilter", p.afterTouchToFilter);
            pad->setAttribute ("velocityToFilter", p.velocityToFilter);
            pad->setAttribute ("velocityToFilterEnvelope", p.velocityToFilterEnvelope);
            pad->setAttribute ("velocityToFilterAttack", p.velocityToFilterAttack);
            pad->setAttribute ("velocityToStart", p.velocityToStart);
            pad->setAttribute ("filterEnvAttackMs", p.filterEnv.attackMs);
            pad->setAttribute ("filterEnvDecayMs", p.filterEnv.decayMs);
            pad->setAttribute ("filterEnvSustain", p.filterEnv.sustain);
            pad->setAttribute ("filterEnvReleaseMs", p.filterEnv.releaseMs);
            pad->setAttribute ("filterEnvHoldMs", p.filterEnv.holdMs);
            // Velocity / randomization (rendered or passthrough).
            pad->setAttribute ("velocitySensitivity", p.velocitySensitivity);
            pad->setAttribute ("velocityToPitch", p.velocityToPitch);
            pad->setAttribute ("velocityToVolumeAttack", p.velocityToVolumeAttack);
            pad->setAttribute ("velocityToPan", p.velocityToPan);
            pad->setAttribute ("randomizationScale", p.randomizationScale);
            pad->setAttribute ("attackRandom", p.attackRandom);
            pad->setAttribute ("decayRandom", p.decayRandom);
            pad->setAttribute ("cutoffRandom", p.cutoffRandom);
            pad->setAttribute ("resonanceRandom", p.resonanceRandom);
            // Pitch envelope (passthrough).
            pad->setAttribute ("pitchEnvAttackMs", p.pitchEnv.attackMs);
            pad->setAttribute ("pitchEnvDecayMs", p.pitchEnv.decayMs);
            pad->setAttribute ("pitchEnvSustain", p.pitchEnv.sustain);
            pad->setAttribute ("pitchEnvReleaseMs", p.pitchEnv.releaseMs);
            pad->setAttribute ("pitchEnvHoldMs", p.pitchEnv.holdMs);
            pad->setAttribute ("pitchEnvAmount", p.pitchEnvAmount);
            // Multi-target mute/simult groups.
            pad->setAttribute ("muteTarget0", p.muteTargets[0]);
            pad->setAttribute ("muteTarget1", p.muteTargets[1]);
            pad->setAttribute ("muteTarget2", p.muteTargets[2]);
            pad->setAttribute ("muteTarget3", p.muteTargets[3]);
            pad->setAttribute ("simultTarget0", p.simultTargets[0]);
            pad->setAttribute ("simultTarget1", p.simultTargets[1]);
            pad->setAttribute ("simultTarget2", p.simultTargets[2]);
            pad->setAttribute ("simultTarget3", p.simultTargets[3]);
            // Warp + key range (passthrough).
            pad->setAttribute ("warpTempo", p.warpTempo);
            pad->setAttribute ("bpmLock", p.bpmLock);
            pad->setAttribute ("warpEnable", p.warpEnable);
            pad->setAttribute ("stretchPct", p.stretchPct);
            pad->setAttribute ("lowNote", p.lowNote);
            pad->setAttribute ("highNote", p.highNote);
            // LFO (passthrough).
            pad->setAttribute ("lfoType", p.lfoType);
            pad->setAttribute ("lfoRate", p.lfoRate);
            pad->setAttribute ("lfoSync", p.lfoSync);
            pad->setAttribute ("lfoReset", p.lfoReset);
            pad->setAttribute ("lfoPitch", p.lfoPitch);
            pad->setAttribute ("lfoCutoff", p.lfoCutoff);
            pad->setAttribute ("lfoVolume", p.lfoVolume);
            pad->setAttribute ("lfoPan", p.lfoPan);
            // Primary-layer slice region (the authoritative playable extents).
            pad->setAttribute ("sliceStart", p.layer.sliceStart);
            pad->setAttribute ("sliceEnd", p.layer.sliceEnd);
            pad->setAttribute ("offset", p.layer.offset);
            {
                // Sanitized on the way out too: a caller that hands us an
                // absolute/UNC/".." path must not have it serialized at all.
                const auto primaryPath = juce::String (kit.samplePaths[(size_t) i][0]);
                pad->setAttribute ("samplePath",
                                   isSafeRelativePath (primaryPath) ? primaryPath : juce::String());
            }

            if (! kit.sampleData[(size_t) i].empty())
                pad->setAttribute ("sampleData", juce::String (kit.sampleData[(size_t) i]));

            // Layers 2..4 (velocity layers) as child elements, each with its
            // own sample reference (previously the alt layers' audio was
            // dropped on save, so a reloaded kit lost every alt sample).
            for (int ln = 2; ln <= kDrumLayerCount; ++ln)
            {
                auto* la = pad->createNewChildElement ("Layer");
                la->setAttribute ("index", ln);
                setLayerAttrs (*la, p.altLayers[(size_t) (ln - 2)]);

                const auto altPath = juce::String (kit.samplePaths[(size_t) i][(size_t) (ln - 1)]);
                la->setAttribute ("samplePath",
                                  isSafeRelativePath (altPath) ? altPath : juce::String());
            }
        }

        auto* channels = program->createNewChildElement ("Channels");

        for (int i = 0; i < kDrumChannelCount; ++i)
        {
            const auto& c = kit.program.channels[i];
            auto* channel = channels->createNewChildElement ("Channel");
            channel->setAttribute ("index", i);
            channel->setAttribute ("volume", c.volume);
            channel->setAttribute ("pan", c.pan);
            channel->setAttribute ("mute", c.mute);
            channel->setAttribute ("solo", c.solo);

            if (c.outputSubmix >= 0)
                channel->setAttribute ("outputSubmix", c.outputSubmix);
        }

        auto* patterns = root.createNewChildElement ("Patterns");
        patterns->setAttribute ("current", kit.patternIndex);
        patterns->setAttribute ("recordQuantize", kit.recordQuantize);

        for (int p = 0; p < kDrumPatternCount; ++p)
        {
            auto* pe = patterns->createNewChildElement ("Pattern");
            pe->setAttribute ("index", p);
            pe->setAttribute ("length", kit.patterns[(size_t) p].length());
            pe->setAttribute ("swing", kit.patterns[(size_t) p].swing());
            // MPC Time Correct grid and swing grid; absent in v2 files (1/16, 1/16).
            pe->setAttribute ("stepsPerBeat", kit.patterns[(size_t) p].stepsPerBeat());
            pe->setAttribute ("swingDivision", kit.patterns[(size_t) p].swingDivision());
            // Time signature numerator; absent in older files (4 = 4/4).
            pe->setAttribute ("beatsPerBar", kit.patterns[(size_t) p].beatsPerBar());

            for (int pad = 0; pad < kDrumPadCount; ++pad)
            {
                const auto row = velocityRow (kit.patterns[(size_t) p], pad);

                if (row.containsAnyOf ("123456789"))
                {
                    pe->setAttribute ("pad" + juce::String (pad), row);
                    pe->setAttribute ("vel" + juce::String (pad), exactVelocityRow (kit.patterns[(size_t) p], pad));
                }

                if (kit.patterns[(size_t) p].rowMute (pad))
                    pe->setAttribute ("rowMute" + juce::String (pad), 1);

                if (kit.patterns[(size_t) p].rowLength (pad) > 0)
                    pe->setAttribute ("rowLen" + juce::String (pad), kit.patterns[(size_t) p].rowLength (pad));

                // Shift Timing: comma-separated ticks per step, only when any
                // step of the row is nudged.
                juce::StringArray nudges;
                bool anyNudge = false;

                for (int step = 0; step < kit.patterns[(size_t) p].length(); ++step)
                {
                    const int n = kit.patterns[(size_t) p].stepNudge (pad, step);
                    anyNudge = anyNudge || n != 0;
                    nudges.add (juce::String (n));
                }

                if (anyNudge)
                    pe->setAttribute ("nudge" + juce::String (pad), nudges.joinIntoString (","));

                // 16 Levels locks and gate lengths, only for steps that have
                // them: "step:tune:cutoff%:layer:attack%:decay%" and
                // "step:ticks", ';'-separated.
                const auto& pat = kit.patterns[(size_t) p];
                juce::StringArray locks, gates;

                for (int step = 0; step < pat.length(); ++step)
                {
                    if (! pat.stepOn (pad, step))
                        continue;

                    const auto m = pat.stepMods (pad, step);

                    if (! m.isNeutral())
                        locks.add (juce::String (step) + ":" + juce::String ((int) std::lround (m.tuneSemis))
                                   + ":" + juce::String ((int) std::lround (m.cutoffOffset * 100.0f))
                                   + ":" + juce::String (m.forcedLayer)
                                   + ":" + juce::String ((int) std::lround (m.attackScale * 100.0f))
                                   + ":" + juce::String ((int) std::lround (m.decayScale * 100.0f)));

                    if (pat.stepLength (pad, step) != pat.stepTicks())
                        gates.add (juce::String (step) + ":" + juce::String (pat.stepLength (pad, step)));
                }

                if (! locks.isEmpty())
                    pe->setAttribute ("locks" + juce::String (pad), locks.joinIntoString (";"));

                if (! gates.isEmpty())
                    pe->setAttribute ("gate" + juce::String (pad), gates.joinIntoString (";"));

                // Probability < 100 and ratchet > 1: "step:percent:ratchet".
                juce::StringArray chances;

                for (int step = 0; step < pat.length(); ++step)
                    if (pat.stepOn (pad, step)
                        && (pat.stepProbability (pad, step) < 100 || pat.stepRatchet (pad, step) > 1))
                        chances.add (juce::String (step) + ":" + juce::String (pat.stepProbability (pad, step))
                                     + ":" + juce::String (pat.stepRatchet (pad, step)));

                if (! chances.isEmpty())
                    pe->setAttribute ("chance" + juce::String (pad), chances.joinIntoString (";"));
            }
        }

        auto* chain = root.createNewChildElement ("Chain");
        chain->setAttribute ("mode", kit.chainMode);

        for (size_t i = 0; i < kit.chain.size(); ++i)
        {
            auto* step = chain->createNewChildElement ("Step");
            step->setAttribute ("pattern", kit.chain[i]);
            const int repeat = i < kit.chainRepeats.size() ? kit.chainRepeats[i] : 1;

            if (repeat > 1)
                step->setAttribute ("repeat", repeat);
        }

        if (! root.writeTo (file, juce::XmlElement::TextFormat {}))
        {
            error = "Could not write " + file.getFullPathName();
            return false;
        }

        return true;
    }

    bool loadDrumKit (const juce::File& file, DrumKitData& kit, juce::String& error)
    {
        error.clear();

        if (! file.existsAsFile())
        {
            error = "File not found: " + file.getFullPathName();
            return false;
        }

        // A kit file is untrusted input: refuse to parse unbounded files into
        // memory at all. 32MB is far beyond any legitimate kit (XML + base64).
        constexpr juce::int64 kMaxKitFileBytes = 32 * 1024 * 1024;

        if (file.getSize() > kMaxKitFileBytes)
        {
            error = "Kit file too large";
            return false;
        }

        const auto text = file.loadFileAsString();

        if (safe::xmlDepthExceeds (text, safe::kMaxXmlDepth))
        {
            error = "Not a ChordStudio kit file";
            return false;
        }

        auto doc = juce::XmlDocument::parse (text);

        if (doc == nullptr || ! doc->hasTagName ("ChordStudioKit"))
        {
            error = "Not a ChordStudio kit file";
            return false;
        }

        // Version 1 and 2 kits are both accepted. v2 adds the filter/amp/slice
        // attributes below; every new field defaults when absent, so an old kit
        // still loads. The version is informational only.
        (void) doc->getIntAttribute ("version", 1);

        // Reset field by field: `kit = DrumKitData {}` built a >1 MB
        // temporary on the (message-thread) stack.
        kit.program = makeDefaultDrumProgram();

        for (auto& pattern : kit.patterns)
        {
            pattern.clearAll();
            pattern.setStepsPerBeat (4);
            pattern.setSwingDivision (16);
            pattern.setSwing (0.0);
            pattern.setLength (kDrumStepsPerBar);
        }

        kit.patternIndex = 0;
        kit.chain.clear();
        kit.chainRepeats.clear();
        kit.chainMode = false;
        kit.recordQuantize = 1;

        for (auto& layers : kit.samplePaths)
            for (auto& path : layers)
                path.clear();

        for (auto& data : kit.sampleData)
            data.clear();

        if (auto* program = doc->getChildByName ("Program"))
        {
            kit.program.programPolyphony = juce::jlimit (0, kDrumMaxVoices,
                program->getIntAttribute ("polyphony", 0));

            if (auto* pads = program->getChildByName ("Pads"))
            {
                for (auto* pad : pads->getChildIterator())
                {
                    if (pad == nullptr || ! pad->hasTagName ("Pad"))
                        continue;

                    const int index = pad->getIntAttribute ("index", -1);

                    if (index < 0 || index >= kDrumPadCount)
                        continue;

                    auto& p = kit.program.pads[index];
                    // A kit file is untrusted input: clamp every numeric field
                    // the same way importXpm does, so a hand-edited file cannot
                    // push nonsense into voice allocation or the mixer.
                    p.padNote = juce::jlimit (0, 127, pad->getIntAttribute ("note", p.padNote));
                    p.outputChannel = juce::jlimit (0, kDrumChannelCount - 1,
                        pad->getIntAttribute ("channel", p.outputChannel));
                    p.volume = juce::jlimit (0.0f, 2.0f, (float) pad->getDoubleAttribute ("volume", p.volume));
                    p.pan = juce::jlimit (0.0f, 1.0f, (float) pad->getDoubleAttribute ("pan", p.pan));
                    p.pitch = juce::jlimit (-64, 64, pad->getIntAttribute ("pitch", p.pitch));
                    p.mute = pad->getBoolAttribute ("mute", p.mute);
                    p.solo = pad->getBoolAttribute ("solo", p.solo);
                    p.mono = pad->getBoolAttribute ("mono", p.mono);
                    p.glideMs = juce::jlimit (0.0, 5000.0, pad->getDoubleAttribute ("glideMs", p.glideMs));
                    p.polyphony = juce::jlimit (0, kDrumMaxPolyphony,
                        pad->getIntAttribute ("polyphony", p.polyphony));
                    p.muteGroup = juce::jlimit (0, kDrumMaxMuteGroup,
                        pad->getIntAttribute ("muteGroup", p.muteGroup));
                    p.triggerMode = pad->getStringAttribute ("trigger") == "gate"
                                        ? DrumTriggerMode::Gate : DrumTriggerMode::OneShot;
                    p.send1 = juce::jlimit (0.0f, 1.0f, (float) pad->getDoubleAttribute ("send1", p.send1));
                    p.send2 = juce::jlimit (0.0f, 1.0f, (float) pad->getDoubleAttribute ("send2", p.send2));
                    p.layer.active = pad->getBoolAttribute ("active", p.layer.active);
                    p.layer.volume = juce::jlimit (0.0f, 2.0f,
                        (float) pad->getDoubleAttribute ("layerVolume", p.layer.volume));
                    p.layer.pan = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("layerPan", p.layer.pan));
                    p.layer.tuneCoarse = juce::jlimit (-64, 64,
                        pad->getIntAttribute ("tuneCoarse", p.layer.tuneCoarse));
                    p.layer.tuneFine = juce::jlimit (-1.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("tuneFine", p.layer.tuneFine));
                    p.layer.velStart = juce::jlimit (0, 127,
                        pad->getIntAttribute ("velStart", p.layer.velStart));
                    p.layer.velEnd = juce::jlimit (p.layer.velStart, 127,
                        pad->getIntAttribute ("velEnd", p.layer.velEnd));
                    p.layer.direction = pad->getIntAttribute ("direction", p.layer.direction) == 1 ? 1 : 0;
                    p.layer.sampleStart = juce::jmax (0,
                        pad->getIntAttribute ("sampleStart", p.layer.sampleStart));

                    const int sampleEnd = pad->getIntAttribute ("sampleEnd", 0);
                    p.layer.sampleEnd = sampleEnd > 0 ? sampleEnd : -1;

                    p.layer.loopStart = juce::jmax (0,
                        pad->getIntAttribute ("loopStart", p.layer.loopStart));

                    const int loopEnd = pad->getIntAttribute ("loopEnd", 0);
                    p.layer.loopEnd = loopEnd > 0 ? loopEnd : -1;

                    p.layer.loop = pad->getBoolAttribute ("loop", p.layer.loop);
                    p.layer.loopMode = pad->getIntAttribute ("loopMode", p.layer.loopMode) == 1 ? 1 : 0;
                    p.layer.loopCrossfadeSamples = juce::jmax (0,
                        pad->getIntAttribute ("loopCrossfade", p.layer.loopCrossfadeSamples));
                    p.layer.attackMs = juce::jlimit (0.0, 2000.0,
                        pad->getDoubleAttribute ("attackMs", p.layer.attackMs));
                    p.layer.releaseMs = juce::jlimit (0.0, 5000.0,
                        pad->getDoubleAttribute ("releaseMs", p.layer.releaseMs));
                    p.layer.rootNote = juce::jlimit (0, 127,
                        pad->getIntAttribute ("rootNote", p.layer.rootNote));
                    p.layer.keyTrack = pad->getBoolAttribute ("keyTrack", p.layer.keyTrack);
                    p.layer.sampleName = pad->getStringAttribute ("sampleName")
                                             .substring (0, 1024).toStdString();
                    p.layer.pitchRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("layerPitchRandom", p.layer.pitchRandom));
                    p.layer.volumeRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("layerVolumeRandom", p.layer.volumeRandom));
                    p.layer.panRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("layerPanRandom", p.layer.panRandom));
                    p.layer.offsetRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("layerOffsetRandom", p.layer.offsetRandom));

                    // v2 sound-design fields. Missing attributes keep the
                    // defaults, so a v1 kit still loads unchanged.
                    p.filterType = juce::jlimit (0, 255,
                        pad->getIntAttribute ("filterType", p.filterType));
                    p.filterCutoff01 = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("filterCutoff", p.filterCutoff01));
                    p.filterResonance01 = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("filterResonance", p.filterResonance01));
                    p.filterEnvAmount = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("filterEnvAmount", p.filterEnvAmount));
                    p.csFilterShape = juce::jlimit (0, 5,
                        pad->getIntAttribute ("csFilterShape", p.csFilterShape));
                    p.ampEnv.attackMs = juce::jlimit (0.0, 20000.0,
                        pad->getDoubleAttribute ("ampAttackMs", p.ampEnv.attackMs));
                    p.ampEnv.decayMs = juce::jlimit (0.0, 20000.0,
                        pad->getDoubleAttribute ("ampDecayMs", p.ampEnv.decayMs));
                    p.ampEnv.sustain = juce::jlimit (0.0, 1.0,
                        pad->getDoubleAttribute ("ampSustain", p.ampEnv.sustain));
                    p.ampEnv.releaseMs = juce::jlimit (0.0, 20000.0,
                        pad->getDoubleAttribute ("ampReleaseMs", p.ampEnv.releaseMs));
                    p.audioRoute = juce::jlimit (0, 255,
                        pad->getIntAttribute ("audioRoute", p.audioRoute));

                    // Full filter block + envelopes + velocity/randomization +
                    // mute/simult + warp + LFO (v2). Missing attributes keep the
                    // defaults, so a v1 kit still loads unchanged.
                    p.ampEnv.holdMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("ampHoldMs", p.ampEnv.holdMs));
                    p.filterKeytrack = juce::jlimit (-1.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("filterKeytrack", p.filterKeytrack));
                    p.afterTouchToFilter = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("afterTouchToFilter", p.afterTouchToFilter));
                    p.velocityToFilter = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToFilter", p.velocityToFilter));
                    p.velocityToFilterEnvelope = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToFilterEnvelope", p.velocityToFilterEnvelope));
                    p.velocityToFilterAttack = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToFilterAttack", p.velocityToFilterAttack));
                    p.velocityToStart = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToStart", p.velocityToStart));
                    p.filterEnv.attackMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("filterEnvAttackMs", p.filterEnv.attackMs));
                    p.filterEnv.decayMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("filterEnvDecayMs", p.filterEnv.decayMs));
                    p.filterEnv.sustain = juce::jlimit (0.0, 1.0,
                        pad->getDoubleAttribute ("filterEnvSustain", p.filterEnv.sustain));
                    p.filterEnv.releaseMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("filterEnvReleaseMs", p.filterEnv.releaseMs));
                    p.filterEnv.holdMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("filterEnvHoldMs", p.filterEnv.holdMs));
                    p.velocitySensitivity = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocitySensitivity", p.velocitySensitivity));
                    p.velocityToPitch = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToPitch", p.velocityToPitch));
                    p.velocityToVolumeAttack = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToVolumeAttack", p.velocityToVolumeAttack));
                    p.velocityToPan = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("velocityToPan", p.velocityToPan));
                    p.randomizationScale = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("randomizationScale", p.randomizationScale));
                    p.attackRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("attackRandom", p.attackRandom));
                    p.decayRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("decayRandom", p.decayRandom));
                    p.cutoffRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("cutoffRandom", p.cutoffRandom));
                    p.resonanceRandom = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("resonanceRandom", p.resonanceRandom));
                    p.pitchEnv.attackMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("pitchEnvAttackMs", p.pitchEnv.attackMs));
                    p.pitchEnv.decayMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("pitchEnvDecayMs", p.pitchEnv.decayMs));
                    p.pitchEnv.sustain = juce::jlimit (0.0, 1.0,
                        pad->getDoubleAttribute ("pitchEnvSustain", p.pitchEnv.sustain));
                    p.pitchEnv.releaseMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("pitchEnvReleaseMs", p.pitchEnv.releaseMs));
                    p.pitchEnv.holdMs = juce::jlimit (0.0, 60000.0,
                        pad->getDoubleAttribute ("pitchEnvHoldMs", p.pitchEnv.holdMs));
                    p.pitchEnvAmount = juce::jlimit (0.0f, 1.0f,
                        (float) pad->getDoubleAttribute ("pitchEnvAmount", p.pitchEnvAmount));
                    p.muteTargets[0] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("muteTarget0", p.muteTargets[0]));
                    p.muteTargets[1] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("muteTarget1", p.muteTargets[1]));
                    p.muteTargets[2] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("muteTarget2", p.muteTargets[2]));
                    p.muteTargets[3] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("muteTarget3", p.muteTargets[3]));
                    p.simultTargets[0] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("simultTarget0", p.simultTargets[0]));
                    p.simultTargets[1] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("simultTarget1", p.simultTargets[1]));
                    p.simultTargets[2] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("simultTarget2", p.simultTargets[2]));
                    p.simultTargets[3] = juce::jlimit (0, kDrumPadCount,
                        pad->getIntAttribute ("simultTarget3", p.simultTargets[3]));
                    p.warpTempo = juce::jlimit (1.0, 400.0,
                        pad->getDoubleAttribute ("warpTempo", p.warpTempo));
                    p.bpmLock = pad->getBoolAttribute ("bpmLock", p.bpmLock);
                    p.warpEnable = pad->getBoolAttribute ("warpEnable", p.warpEnable);
                    p.stretchPct = juce::jlimit (1, 2000,
                        pad->getIntAttribute ("stretchPct", p.stretchPct));
                    p.lowNote = juce::jlimit (0, 127,
                        pad->getIntAttribute ("lowNote", p.lowNote));
                    p.highNote = juce::jlimit (0, 127,
                        pad->getIntAttribute ("highNote", p.highNote));
                    p.lfoType = juce::jlimit (0, 4,
                        pad->getIntAttribute ("lfoType", p.lfoType));
                    p.lfoRate = juce::jlimit (0.0, 1000.0,
                        pad->getDoubleAttribute ("lfoRate", p.lfoRate));
                    p.lfoSync = juce::jlimit (0, 16,
                        pad->getIntAttribute ("lfoSync", p.lfoSync));
                    p.lfoReset = pad->getBoolAttribute ("lfoReset", p.lfoReset);
                    p.lfoPitch = juce::jlimit (-100.0, 100.0,
                        pad->getDoubleAttribute ("lfoPitch", p.lfoPitch));
                    p.lfoCutoff = juce::jlimit (-100.0, 100.0,
                        pad->getDoubleAttribute ("lfoCutoff", p.lfoCutoff));
                    p.lfoVolume = juce::jlimit (-100.0, 100.0,
                        pad->getDoubleAttribute ("lfoVolume", p.lfoVolume));
                    p.lfoPan = juce::jlimit (-100.0, 100.0,
                        pad->getDoubleAttribute ("lfoPan", p.lfoPan));

                    // Primary-layer slice region.
                    p.layer.sliceStart = juce::jmax (0,
                        pad->getIntAttribute ("sliceStart", p.layer.sliceStart));

                    const int sliceEnd = pad->getIntAttribute ("sliceEnd", 0);
                    p.layer.sliceEnd = sliceEnd >= 0 ? sliceEnd : -1;

                    p.layer.offset = juce::jmax (0,
                        pad->getIntAttribute ("offset", p.layer.offset));

                    // Layers 2..4 (velocity layers), each with its own sample
                    // reference.
                    for (auto* la : pad->getChildIterator())
                    {
                        if (la == nullptr || ! la->hasTagName ("Layer"))
                            continue;

                        const int ln = la->getIntAttribute ("index", 0);

                        if (ln < 2 || ln > kDrumLayerCount)
                            continue;

                        getLayerAttrs (*la, p.altLayers[(size_t) (ln - 2)]);

                        const auto altPath = la->getStringAttribute ("samplePath").substring (0, 4096);
                        kit.samplePaths[(size_t) index][(size_t) (ln - 1)] =
                            isSafeRelativePath (altPath) ? altPath.toStdString() : std::string();
                    }

                    auto samplePath = pad->getStringAttribute ("samplePath").substring (0, 4096);

                    if (! isSafeRelativePath (samplePath))
                        samplePath.clear();

                    kit.samplePaths[(size_t) index][0] = samplePath.toStdString();
                    // Cap embedded audio: 64 pads of unbounded base64 is an
                    // OOM vector. 16MB per pad is beyond any real one-shot.
                    kit.sampleData[(size_t) index] = pad->getStringAttribute ("sampleData")
                                                         .substring (0, 16 * 1024 * 1024).toStdString();
                }
            }

            if (auto* channels = program->getChildByName ("Channels"))
            {
                for (auto* channel : channels->getChildIterator())
                {
                    if (channel == nullptr || ! channel->hasTagName ("Channel"))
                        continue;

                    const int index = channel->getIntAttribute ("index", -1);

                    if (index < 0 || index >= kDrumChannelCount)
                        continue;

                    auto& c = kit.program.channels[index];
                    c.volume = juce::jlimit (0.0f, 2.0f,
                        (float) channel->getDoubleAttribute ("volume", c.volume));
                    c.pan = juce::jlimit (0.0f, 1.0f,
                        (float) channel->getDoubleAttribute ("pan", c.pan));
                    c.mute = channel->getBoolAttribute ("mute", c.mute);
                    c.solo = channel->getBoolAttribute ("solo", c.solo);
                    // Untrusted input: anything but -1..7 (this must match
                    // AudioEngine::kNumSubmixes) becomes the drum bus. The
                    // render falls back the same way, so a hostile kit can
                    // neither drop a channel nor route it somewhere odd.
                    const int route = channel->getIntAttribute ("outputSubmix", -1);
                    c.outputSubmix = (route >= 0 && route < 8) ? route : -1;
                }
            }
        }

        if (auto* patterns = doc->getChildByName ("Patterns"))
        {
            kit.patternIndex = juce::jlimit (0, kDrumPatternCount - 1,
                                             patterns->getIntAttribute ("current", 0));
            kit.recordQuantize = juce::jlimit (0, 4, patterns->getIntAttribute ("recordQuantize", 1));

            for (auto* pe : patterns->getChildIterator())
            {
                if (pe == nullptr || ! pe->hasTagName ("Pattern"))
                    continue;

                const int index = pe->getIntAttribute ("index", -1);

                if (index < 0 || index >= kDrumPatternCount)
                    continue;

                auto& pattern = kit.patterns[(size_t) index];
                pattern.setStepsPerBeat (pe->getIntAttribute ("stepsPerBeat", 4));
                pattern.setSwingDivision (pe->getIntAttribute ("swingDivision", 16));
                pattern.setBeatsPerBar (pe->getIntAttribute ("beatsPerBar", 4));
                pattern.setLength (juce::jlimit (1, kDrumMaxSteps,
                    pe->getIntAttribute ("length", kDrumStepsPerBar)));
                pattern.setSwing (juce::jlimit (0.0, 1.0,
                    pe->getDoubleAttribute ("swing", 0.0)));

                for (int pad = 0; pad < kDrumPadCount; ++pad)
                {
                    pattern.setRowMute (pad, pe->getBoolAttribute ("rowMute" + juce::String (pad), false));
                    pattern.setRowLength (pad, pe->getIntAttribute ("rowLen" + juce::String (pad), 0));
                    const auto exact = pe->getStringAttribute ("vel" + juce::String (pad));
                    const auto row = pe->getStringAttribute ("pad" + juce::String (pad));

                    if (exact.isNotEmpty())
                        readExactVelocityRow (pattern, pad, exact);
                    else if (row.isNotEmpty())
                        readVelocityRow (pattern, pad, row.substring (0, 2 * kDrumMaxSteps));

                    const auto nudgeRow = pe->getStringAttribute ("nudge" + juce::String (pad));

                    if (nudgeRow.isNotEmpty())
                    {
                        juce::StringArray values;
                        values.addTokens (nudgeRow.substring (0, 8 * kDrumMaxSteps), ",", {});

                        for (int step = 0; step < values.size() && step < pattern.length(); ++step)
                            pattern.setStepNudge (pad, step, values[step].getIntValue());
                    }

                    // Bounded like the other rows: at most one entry per step.
                    juce::StringArray lockEntries;
                    lockEntries.addTokens (pe->getStringAttribute ("locks" + juce::String (pad))
                                               .substring (0, 40 * kDrumMaxSteps), ";", {});

                    for (int i = 0; i < lockEntries.size() && i < kDrumMaxSteps; ++i)
                    {
                        juce::StringArray f;
                        f.addTokens (lockEntries[i], ":", {});

                        if (f.size() < 6)
                            continue;

                        StepMods m;
                        m.tuneSemis = (float) juce::jlimit (-24, 24, f[1].getIntValue());
                        m.cutoffOffset = (float) juce::jlimit (-100, 100, f[2].getIntValue()) / 100.0f;
                        m.forcedLayer = juce::jlimit (-1, kDrumLayerCount - 1, f[3].getIntValue());
                        m.attackScale = (float) juce::jlimit (5, 800, f[4].getIntValue()) / 100.0f;
                        m.decayScale = (float) juce::jlimit (5, 800, f[5].getIntValue()) / 100.0f;
                        pattern.setStepMods (pad, f[0].getIntValue(), m);
                    }

                    juce::StringArray gateEntries;
                    gateEntries.addTokens (pe->getStringAttribute ("gate" + juce::String (pad))
                                               .substring (0, 16 * kDrumMaxSteps), ";", {});

                    for (int i = 0; i < gateEntries.size() && i < kDrumMaxSteps; ++i)
                    {
                        juce::StringArray f;
                        f.addTokens (gateEntries[i], ":", {});

                        if (f.size() >= 2)
                            pattern.setStepLength (pad, f[0].getIntValue(), f[1].getIntValue());
                    }

                    juce::StringArray chanceEntries;
                    chanceEntries.addTokens (pe->getStringAttribute ("chance" + juce::String (pad))
                                                 .substring (0, 16 * kDrumMaxSteps), ";", {});

                    for (int i = 0; i < chanceEntries.size() && i < kDrumMaxSteps; ++i)
                    {
                        juce::StringArray f;
                        f.addTokens (chanceEntries[i], ":", {});

                        if (f.size() >= 3)
                        {
                            pattern.setStepProbability (pad, f[0].getIntValue(), f[1].getIntValue());
                            pattern.setStepRatchet (pad, f[0].getIntValue(), f[2].getIntValue());
                        }
                    }
                }
            }
        }

        if (auto* chain = doc->getChildByName ("Chain"))
        {
            kit.chainMode = chain->getBoolAttribute ("mode", false);

            // Cap the chain: a file with millions of <Step> elements is an
            // OOM vector, and no arrangement needs more than this.
            constexpr int kMaxChainSteps = 1024;
            kit.chain.reserve (juce::jmin (chain->getNumChildElements(), kMaxChainSteps));

            for (auto* step : chain->getChildIterator())
            {
                if ((int) kit.chain.size() >= kMaxChainSteps)
                    break;

                if (step != nullptr && step->hasTagName ("Step"))
                {
                    kit.chain.push_back (juce::jlimit (0, kDrumPatternCount - 1,
                                                       step->getIntAttribute ("pattern", 0)));
                    kit.chainRepeats.push_back (juce::jlimit (1, 64,
                                                              step->getIntAttribute ("repeat", 1)));
                }
            }
        }

        return true;
    }
}
