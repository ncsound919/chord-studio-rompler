// DrumMachineController: drum program, step sequencer and kit file
// interchange, extracted from MainComponent. Behaviour is unchanged; the
// engine/library reach-ins and the notify/push callbacks replace the former
// direct member access, and async dialog completions are guarded on owner
// liveness.
#include "app/DrumMachineController.h"
#include "app/MainComponentInternal.h"

#include "audio/SampleEdit.h"
#include "audio/SampleChopper.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "util/SafePath.h"

#include <cmath>
#include <map>
#include <vector>

using namespace csapp;

DrumMachineController::DrumMachineController (juce::Component* ownerComponent,
                                              cs::AudioEngine* engineToUse,
                                              cs::SampleLibrary* libraryToUse,
                                              Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      library (libraryToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);
    jassert (library != nullptr);
    recordingsFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                           .getChildFile ("ChordStudio").getChildFile ("Recordings");
    ioPool = std::make_unique<juce::ThreadPool> (1);
}

DrumMachineController::~DrumMachineController()
{
    // Join the sampling pool before any member a running job touches is
    // destroyed. removeAllJobs(true) waits for the in-flight write/decode.
    if (ioPool != nullptr)
        ioPool->removeAllJobs (true, 10000);
}

juce::var DrumMachineController::state() const
{
    const auto program = engine->drums().programCopy();

    auto* o = new juce::DynamicObject();
    o->setProperty ("padCount", cs::kDrumPadCount);
    o->setProperty ("channelCount", cs::kDrumChannelCount);

    int assigned = 0;
    juce::Array<juce::var> pads;

    for (int i = 0; i < cs::kDrumPadCount; ++i)
    {
        const auto& p = program.pads[i];

        // A pad can be served by an alt velocity layer alone; count any layer
        // that is active or named, not just the primary.
        bool padAssigned = p.layer.active || ! p.layer.sampleName.empty();

        for (const auto& alt : p.altLayers)
            padAssigned = padAssigned || alt.active || ! alt.sampleName.empty();

        if (padAssigned)
            ++assigned;

        auto* po = new juce::DynamicObject();
        po->setProperty ("index", i);
        po->setProperty ("note", p.padNote);
        po->setProperty ("sample", juce::String (p.layer.sampleName));
        po->setProperty ("active", p.layer.active);
        po->setProperty ("hasSample", engine->drums().sampleFor (i) != nullptr);
        po->setProperty ("sampleLength",
                         engine->drums().sampleFor (i) != nullptr
                             ? engine->drums().sampleFor (i)->numSamples() : 0);
        // The file's own rate: sampleLength counts file-rate frames, so the UI
        // needs this (not the device rate) for durations and time-based chops.
        po->setProperty ("sampleRate",
                         engine->drums().sampleFor (i) != nullptr
                             ? engine->drums().sampleFor (i)->sampleRate : 0.0);
        po->setProperty ("channel", p.outputChannel);
        po->setProperty ("muteGroup", p.muteGroup);
        po->setProperty ("triggerMode",
                         p.triggerMode == cs::DrumTriggerMode::Gate ? "gate" : "oneshot");
        po->setProperty ("volume", (double) p.volume);
        po->setProperty ("pan", (double) p.pan);
        po->setProperty ("pitch", p.pitch);
        po->setProperty ("mute", p.mute);
        po->setProperty ("solo", p.solo);
        po->setProperty ("mono", p.mono);
        po->setProperty ("polyphony", p.polyphony);
        po->setProperty ("layerVolume", (double) p.layer.volume);
        po->setProperty ("layerPan", (double) p.layer.pan);
        po->setProperty ("tuneCoarse", p.layer.tuneCoarse);
        po->setProperty ("tuneFine", (double) p.layer.tuneFine);
        po->setProperty ("reverse", p.layer.direction != 0);
        po->setProperty ("velStart", p.layer.velStart);
        po->setProperty ("velEnd", p.layer.velEnd);

        // Per-pad sound design + routing.
        po->setProperty ("filterType", p.filterType);
        po->setProperty ("filterCutoff", (double) p.filterCutoff01);
        po->setProperty ("filterResonance", (double) p.filterResonance01);
        po->setProperty ("filterEnvAmount", (double) p.filterEnvAmount);
        po->setProperty ("csFilterShape", p.csFilterShape);
        po->setProperty ("ampAttackMs", p.ampEnv.attackMs);
        po->setProperty ("ampDecayMs", p.ampEnv.decayMs);
        po->setProperty ("ampSustain", p.ampEnv.sustain);
        po->setProperty ("ampReleaseMs", p.ampEnv.releaseMs);
        po->setProperty ("audioRoute", p.audioRoute);

        // MPC Program Edit parameters the engine renders.
        po->setProperty ("glideMs", p.glideMs);
        po->setProperty ("send1", (double) p.send1);
        po->setProperty ("send2", (double) p.send2);
        po->setProperty ("pitchEnvAmount", (double) p.pitchEnvAmount);
        po->setProperty ("pitchAttackMs", p.pitchEnv.attackMs);
        po->setProperty ("pitchDecayMs", p.pitchEnv.decayMs);
        po->setProperty ("pitchSustain", p.pitchEnv.sustain);
        po->setProperty ("pitchReleaseMs", p.pitchEnv.releaseMs);
        po->setProperty ("velocitySensitivity", (double) p.velocitySensitivity);
        po->setProperty ("velocityToPitch", (double) p.velocityToPitch);
        po->setProperty ("velocityToFilter", (double) p.velocityToFilter);
        po->setProperty ("velocityToFilterEnvelope", (double) p.velocityToFilterEnvelope);
        po->setProperty ("velocityToVolumeAttack", (double) p.velocityToVolumeAttack);
        po->setProperty ("velocityToPan", (double) p.velocityToPan);
        po->setProperty ("velocityToStart", (double) p.velocityToStart);
        po->setProperty ("filterKeytrack", (double) p.filterKeytrack);
        po->setProperty ("randomizationScale", (double) p.randomizationScale);
        po->setProperty ("attackRandom", (double) p.attackRandom);
        po->setProperty ("decayRandom", (double) p.decayRandom);
        po->setProperty ("cutoffRandom", (double) p.cutoffRandom);
        po->setProperty ("resonanceRandom", (double) p.resonanceRandom);
        po->setProperty ("lfoType", p.lfoType);
        po->setProperty ("lfoRate", p.lfoRate);
        po->setProperty ("lfoSync", p.lfoSync);
        po->setProperty ("lfoReset", p.lfoReset);
        po->setProperty ("lfoPitch", p.lfoPitch);
        po->setProperty ("lfoCutoff", p.lfoCutoff);
        po->setProperty ("lfoVolume", p.lfoVolume);
        po->setProperty ("lfoPan", p.lfoPan);
        {
            juce::Array<juce::var> simult, mute;

            for (int t : p.simultTargets) simult.add (t);
            for (int t : p.muteTargets) mute.add (t);

            po->setProperty ("simultTargets", simult);
            po->setProperty ("muteTargets", mute);
        }

        // All four velocity layers are published so they can be edited and so
        // the UI knows which have audio: the flat fields above describe layer 1
        // only and predate the layer support.
        juce::Array<juce::var> layers;

        for (int li = 0; li < cs::kDrumLayerCount; ++li)
        {
            const auto& l = li == 0 ? p.layer : p.altLayers[(size_t) (li - 1)];
            const auto sample = engine->drums().sampleFor (i, li);

            auto* lo = new juce::DynamicObject();
            lo->setProperty ("index", li);
            lo->setProperty ("active", l.active);
            lo->setProperty ("sample", juce::String (l.sampleName));
            lo->setProperty ("hasSample", sample != nullptr);
            lo->setProperty ("sampleLength", sample != nullptr ? sample->numSamples() : 0);
            lo->setProperty ("sampleRate", sample != nullptr ? sample->sampleRate : 0.0);
            lo->setProperty ("volume", (double) l.volume);
            lo->setProperty ("pan", (double) l.pan);
            lo->setProperty ("tuneCoarse", l.tuneCoarse);
            lo->setProperty ("tuneFine", (double) l.tuneFine);
            lo->setProperty ("reverse", l.direction != 0);
            lo->setProperty ("velStart", l.velStart);
            lo->setProperty ("velEnd", l.velEnd);
            lo->setProperty ("sliceStart", l.sliceStart);
            lo->setProperty ("sliceEnd", l.sliceEnd);
            lo->setProperty ("sampleStart", l.sampleStart);
            lo->setProperty ("sampleEnd", l.sampleEnd);
            lo->setProperty ("loop", l.loop);
            lo->setProperty ("loopMode", l.loopMode);
            lo->setProperty ("loopStart", l.loopStart);
            lo->setProperty ("loopEnd", l.loopEnd);
            lo->setProperty ("loopCrossfade", l.loopCrossfadeSamples);
            lo->setProperty ("offset", l.offset);
            lo->setProperty ("keyTrack", l.keyTrack);
            lo->setProperty ("rootNote", l.rootNote);
            lo->setProperty ("pitchRandom", (double) l.pitchRandom);
            lo->setProperty ("volumeRandom", (double) l.volumeRandom);
            lo->setProperty ("panRandom", (double) l.panRandom);
            lo->setProperty ("offsetRandom", (double) l.offsetRandom);
            layers.add (juce::var (lo));
        }

        po->setProperty ("layers", layers);
        pads.add (juce::var (po));
    }

    o->setProperty ("assignedPads", assigned);
    o->setProperty ("pads", pads);

    juce::Array<juce::var> channels;

    for (int i = 0; i < cs::kDrumChannelCount; ++i)
    {
        const auto& c = program.channels[i];

        auto* co = new juce::DynamicObject();
        co->setProperty ("index", i);
        co->setProperty ("volume", (double) c.volume);
        co->setProperty ("pan", (double) c.pan);
        co->setProperty ("mute", c.mute);
        co->setProperty ("solo", c.solo);
        channels.add (juce::var (co));
    }

    o->setProperty ("channels", channels);

    const int length = engine->drums().patternLength();
    juce::Array<juce::var> pattern;

    for (int padIndex = 0; padIndex < cs::kDrumPadCount; ++padIndex)
    {
        juce::Array<juce::var> row;

        for (int s = 0; s < length; ++s)
            row.add ((double) engine->drums().stepVelocity (padIndex, s));

        pattern.add (juce::var (row));
    }

    // Shift Timing: only nudged steps, as [pad, step, ticks].
    juce::Array<juce::var> nudges;

    for (int padIndex = 0; padIndex < cs::kDrumPadCount; ++padIndex)
        for (int s = 0; s < length; ++s)
            if (const int ticks = engine->drums().stepNudge (padIndex, s); ticks != 0)
                nudges.add (juce::Array<juce::var> { padIndex, s, ticks });

    // Gate lengths that differ from one step, as [pad, step, ticks].
    juce::Array<juce::var> gateLengths;

    for (int padIndex = 0; padIndex < cs::kDrumPadCount; ++padIndex)
        for (int s = 0; s < length; ++s)
            if (engine->drums().stepOn (padIndex, s) && ! engine->drums().stepLengthIsDefault (padIndex, s))
                gateLengths.add (juce::Array<juce::var> { padIndex, s, engine->drums().stepLength (padIndex, s) });

    // Probability below 100% and ratchets above 1, as [pad, step, value].
    juce::Array<juce::var> stepChances, stepRatchets;

    for (int padIndex = 0; padIndex < cs::kDrumPadCount; ++padIndex)
        for (int s = 0; s < length; ++s)
            if (engine->drums().stepOn (padIndex, s))
            {
                if (const int p = engine->drums().stepProbability (padIndex, s); p < 100)
                    stepChances.add (juce::Array<juce::var> { padIndex, s, p });

                if (const int r = engine->drums().stepRatchet (padIndex, s); r > 1)
                    stepRatchets.add (juce::Array<juce::var> { padIndex, s, r });
            }

    o->setProperty ("pattern", pattern);
    o->setProperty ("patternStepChances", stepChances);
    o->setProperty ("patternStepRatchets", stepRatchets);
    o->setProperty ("patternNudges", nudges);
    o->setProperty ("patternGateLengths", gateLengths);

    // Muted rows (pads): the row keeps its steps but the sequencer skips it.
    juce::Array<juce::var> rowMutes;

    for (int padIndex = 0; padIndex < cs::kDrumPadCount; ++padIndex)
        if (engine->drums().rowMute (padIndex))
            rowMutes.add (padIndex);

    o->setProperty ("rowMutes", rowMutes);
    o->setProperty ("patternLength", length);
    o->setProperty ("patternSwing", engine->drums().patternSwing());
    o->setProperty ("patternStepsPerBeat", engine->drums().patternStepsPerBeat());
    o->setProperty ("patternSwingDivision", engine->drums().patternSwingDivision());
    o->setProperty ("patternBeatsPerBar", engine->drums().patternBeatsPerBar());
    o->setProperty ("ppq", cs::kDrumPpq);
    o->setProperty ("playing", engine->drums().isSequencerPlaying());
    o->setProperty ("recording", engine->drums().isSequencerRecording());
    o->setProperty ("step", engine->drums().currentStep());
    o->setProperty ("patternIndex", engine->drums().currentPatternIndex());
    o->setProperty ("patternCount", cs::kDrumPatternCount);
    o->setProperty ("playingPattern", engine->drums().playingPatternIndex());
    o->setProperty ("chainMode", engine->drums().chainMode());
    o->setProperty ("recordQuantize", engine->drums().recordQuantize());
    o->setProperty ("canUndo", engine->drums().canUndo());

    juce::Array<juce::var> chainArray;

    for (int chainPattern : engine->drums().chain())
        chainArray.add (chainPattern);

    o->setProperty ("chain", chainArray);

    juce::Array<juce::var> chainRepeatArray;

    for (int repeats : engine->drums().chainRepeatsCopy())
        chainRepeatArray.add (repeats);

    o->setProperty ("chainRepeats", chainRepeatArray);

    return juce::var (o);
}

void DrumMachineController::push()
{
    callbacks.emitDrums (state());
}

void DrumMachineController::importProgram()
{
    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Import MPC drum program", start, "*.xpm");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              cs::DrumProgramSettings program;
                              juce::String error;

                              try
                              {
                                  if (! cs::importXpm (file, program, error))
                                  {
                                      callbacks.notify (false, "Import failed: " + error);
                                      return;
                                  }
                              }
                              catch (const std::exception& e)
                              {
                                  callbacks.notify (false, "Import failed: " + juce::String (e.what()));
                                  return;
                              }
                              catch (...)
                              {
                                  callbacks.notify (false, "Import failed");
                                  return;
                              }

                              engine->drums().setProgram (program);
                              callbacks.notify (true, "Imported drum program: " + file.getFileName());
                              callbacks.pushState();
                          });
}

void DrumMachineController::exportProgram()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                     .getChildFile ("ChordStudio Kit.xpm");
    chooser = std::make_unique<juce::FileChooser> ("Export MPC drum program", start, "*.xpm");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("xpm"))
                                  file = file.withFileExtension ("xpm");

                              juce::String error;

                              if (! cs::exportXpm (engine->drums().programCopy(), file,
                                                   file.getFileNameWithoutExtension(), error))
                              {
                                  callbacks.notify (false, "Export failed: " + error);
                                  return;
                              }

                              callbacks.notify (true, "Exported drum program: " + file.getFileName());
                          });
}

void DrumMachineController::triggerPad (int pad, float velocity)
{
    if (juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        callbacks.onPadTriggered (pad, juce::jlimit (0.0f, 1.0f, velocity));

    engine->drums().triggerPad (pad, juce::jlimit (0.0f, 1.0f, velocity));
}

void DrumMachineController::triggerPadLive (int pad, float velocity)
{
    if (juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        callbacks.onPadTriggered (pad, juce::jlimit (0.0f, 1.0f, velocity));

    engine->drums().triggerPadLive (pad, juce::jlimit (0.0f, 1.0f, velocity));
}

void DrumMachineController::releasePad (int pad)
{
    engine->drums().releasePad (pad);
}

void DrumMachineController::releasePadLive (int pad)
{
    engine->drums().releasePadLive (pad);
}

void DrumMachineController::holdRepeat (int pad, float velocity, int stepsPerBeat)
{
    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return;

    if (stepsPerBeat > 0)
        engine->drums().setNoteRepeatRate (stepsPerBeat);

    engine->drums().holdRepeatPad (pad, juce::jlimit (0.0f, 1.0f, velocity));
}

void DrumMachineController::releaseRepeat (int pad)
{
    engine->drums().releaseRepeatPad (pad);
}

void DrumMachineController::setStepLength (int pad, int step, int ticks)
{
    engine->drums().setStepLength (pad, step, ticks);
    push();
}

void DrumMachineController::setStepProbability (int pad, int step, int percent)
{
    engine->drums().setStepProbability (pad, step, percent);
    push();
}

void DrumMachineController::setStepRatchet (int pad, int step, int count)
{
    engine->drums().setStepRatchet (pad, step, count);
    push();
}

void DrumMachineController::loadSampleIntoPad (int pad, int layer)
{
    const int li = juce::jlimit (0, cs::kDrumLayerCount - 1, layer);
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Load a one-shot for pad " + juce::String (pad + 1)
                                                       + " layer " + juce::String (li + 1),
                                                   start, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner, pad, li] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              juce::String error;

                              // A new sample plays whole: the previous slice,
                              // loop points and offset belonged to other audio.
                              engine->drums().beginUndoGroup();
                              const bool ok = engine->drums().loadSample (pad, li, file, error);
                              if (ok) engine->drums().resetLayerRegion (pad, li);
                              engine->drums().endUndoGroup();

                              if (! ok)
                              {
                                  callbacks.notify (false, "Sample load failed: " + error);
                                  return;
                              }

                              callbacks.notify (true, "Pad " + juce::String (pad + 1)
                                                          + " layer " + juce::String (li + 1)
                                                          + ": " + file.getFileName()
                                                          + truncationNote (pad, li));
                              push();
                              callbacks.pushState();
                          });
}

void DrumMachineController::uploadSample (int pad, const juce::String& name,
                                          const juce::String& base64, int layer)
{
    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return;

    // Bound the payload before decoding. convertFromBase64 grows a
    // MemoryOutputStream to hold the whole thing on the message thread, so an
    // unbounded string here is an unbounded allocation from the WebView. This
    // mirrors MAX_SAMPLE_UPLOAD_BYTES in webui/src/lib/drums.ts (base64 expands
    // by 4/3, so allow a little headroom over the file-size limit).
    static constexpr auto maxEncodedBytes = (int) (64 * 1024 * 1024);

    if (base64.length() > maxEncodedBytes)
    {
        callbacks.notify (false, "\"" + name + "\" is too large to load (limit "
                                      + juce::String (maxEncodedBytes / (1024 * 1024))
                                      + " MB)");
        return;
    }

    const int li = juce::jlimit (0, cs::kDrumLayerCount - 1, layer);
    juce::MemoryOutputStream decoded;

    if (! juce::Base64::convertFromBase64 (decoded, base64))
    {
        callbacks.notify (false, "Dropped file could not be decoded");
        return;
    }

    juce::String error;
    const auto sampleName = name.isNotEmpty() ? name
                                              : juce::String ("Pad ") + juce::String (pad + 1);

    engine->drums().beginUndoGroup();
    const bool ok = engine->drums().loadSampleFromMemory (pad, li, decoded.getData(), decoded.getDataSize(),
                                                          sampleName, error);
    if (ok) engine->drums().resetLayerRegion (pad, li);
    engine->drums().endUndoGroup();

    if (! ok)
    {
        callbacks.notify (false, "Sample load failed: " + error);
        return;
    }

    callbacks.notify (true, "Pad " + juce::String (pad + 1) + " layer " + juce::String (li + 1)
                                + ": " + sampleName + truncationNote (pad, li));
    push();
    callbacks.pushState();
}

juce::String DrumMachineController::truncationNote (int pad, int layer) const
{
    const auto sample = engine->drums().sampleFor (pad, layer);
    return sample != nullptr && sample->truncated
               ? juce::String (" (file is longer than the 10-minute sample limit: only the start was loaded)")
               : juce::String();
}

void DrumMachineController::setPad (int pad, const juce::var& patch)
{
    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return;

    auto* o = patch.getDynamicObject();

    if (o == nullptr)
        return;

    auto program = engine->drums().programCopy();
    auto& p = program.pads[pad];

    auto number = [o] (const char* key, double fallback)
    {
        return o->hasProperty (key) ? (double) o->getProperty (key) : fallback;
    };

    auto boolean = [o] (const char* key, bool fallback)
    {
        return o->hasProperty (key) ? (bool) o->getProperty (key) : fallback;
    };

    p.volume = juce::jlimit (0.0f, 2.0f, (float) number ("volume", p.volume));
    p.pan = juce::jlimit (0.0f, 1.0f, (float) number ("pan", p.pan));
    p.pitch = juce::jlimit (-24, 24, (int) number ("pitch", p.pitch));
    p.mute = boolean ("mute", p.mute);
    p.solo = boolean ("solo", p.solo);
    p.mono = boolean ("mono", p.mono);
    p.polyphony = juce::jlimit (0, 16, (int) number ("polyphony", p.polyphony));
    p.muteGroup = juce::jlimit (0, 16, (int) number ("muteGroup", p.muteGroup));
    p.outputChannel = juce::jlimit (0, cs::kDrumChannelCount - 1,
                                    (int) number (o->hasProperty ("outputChannel") ? "outputChannel"
                                                                                 : "channel",
                                                  p.outputChannel));
    p.padNote = juce::jlimit (0, 127,
                              (int) number (o->hasProperty ("padNote") ? "padNote" : "note",
                                            p.padNote));

    // Per-pad sound design + routing.
    p.filterType = juce::jlimit (0, 255, (int) number ("filterType", p.filterType));
    p.filterCutoff01 = juce::jlimit (0.0f, 1.0f, (float) number ("filterCutoff", p.filterCutoff01));
    p.filterResonance01 = juce::jlimit (0.0f, 1.0f,
                                        (float) number ("filterResonance", p.filterResonance01));
    p.filterEnvAmount = juce::jlimit (0.0f, 1.0f,
                                      (float) number ("filterEnvAmount", p.filterEnvAmount));
    p.csFilterShape = juce::jlimit (0, 5, (int) number ("csFilterShape", p.csFilterShape));
    p.ampEnv.attackMs = juce::jlimit (0.0, 20000.0, number ("ampAttackMs", p.ampEnv.attackMs));
    p.ampEnv.decayMs = juce::jlimit (0.0, 20000.0, number ("ampDecayMs", p.ampEnv.decayMs));
    p.ampEnv.sustain = juce::jlimit (0.0, 1.0, number ("ampSustain", p.ampEnv.sustain));
    p.ampEnv.releaseMs = juce::jlimit (0.0, 20000.0, number ("ampReleaseMs", p.ampEnv.releaseMs));
    p.audioRoute = juce::jlimit (0, 255, (int) number ("audioRoute", p.audioRoute));

    // MPC Program Edit parameters.
    const auto unit = [&number] (const char* key, float value)
    {
        return juce::jlimit (0.0f, 1.0f, (float) number (key, value));
    };

    p.glideMs = juce::jlimit (0.0, 5000.0, number ("glideMs", p.glideMs));
    p.send1 = unit ("send1", p.send1);
    p.send2 = unit ("send2", p.send2);
    p.pitchEnvAmount = unit ("pitchEnvAmount", p.pitchEnvAmount);
    p.pitchEnv.attackMs = juce::jlimit (0.0, 20000.0, number ("pitchAttackMs", p.pitchEnv.attackMs));
    p.pitchEnv.decayMs = juce::jlimit (0.0, 20000.0, number ("pitchDecayMs", p.pitchEnv.decayMs));
    p.pitchEnv.sustain = juce::jlimit (0.0, 1.0, number ("pitchSustain", p.pitchEnv.sustain));
    p.pitchEnv.releaseMs = juce::jlimit (0.0, 20000.0, number ("pitchReleaseMs", p.pitchEnv.releaseMs));
    p.velocitySensitivity = unit ("velocitySensitivity", p.velocitySensitivity);
    p.velocityToPitch = unit ("velocityToPitch", p.velocityToPitch);
    p.velocityToFilter = unit ("velocityToFilter", p.velocityToFilter);
    p.velocityToFilterEnvelope = unit ("velocityToFilterEnvelope", p.velocityToFilterEnvelope);
    p.velocityToVolumeAttack = unit ("velocityToVolumeAttack", p.velocityToVolumeAttack);
    p.velocityToPan = unit ("velocityToPan", p.velocityToPan);
    p.velocityToStart = unit ("velocityToStart", p.velocityToStart);
    p.filterKeytrack = juce::jlimit (-1.0f, 1.0f, (float) number ("filterKeytrack", p.filterKeytrack));
    p.randomizationScale = unit ("randomizationScale", p.randomizationScale);
    p.attackRandom = unit ("attackRandom", p.attackRandom);
    p.decayRandom = unit ("decayRandom", p.decayRandom);
    p.cutoffRandom = unit ("cutoffRandom", p.cutoffRandom);
    p.resonanceRandom = unit ("resonanceRandom", p.resonanceRandom);
    p.lfoType = juce::jlimit (0, 4, (int) number ("lfoType", p.lfoType));
    p.lfoRate = juce::jlimit (0.01, 50.0, number ("lfoRate", p.lfoRate));
    p.lfoSync = juce::jlimit (0, 16, (int) number ("lfoSync", p.lfoSync));
    p.lfoReset = boolean ("lfoReset", p.lfoReset);
    p.lfoPitch = juce::jlimit (-100.0, 100.0, number ("lfoPitch", p.lfoPitch));
    p.lfoCutoff = juce::jlimit (-100.0, 100.0, number ("lfoCutoff", p.lfoCutoff));
    p.lfoVolume = juce::jlimit (-100.0, 100.0, number ("lfoVolume", p.lfoVolume));
    p.lfoPan = juce::jlimit (-100.0, 100.0, number ("lfoPan", p.lfoPan));

    const auto readTargets = [o, pad] (const char* key, std::array<int, 4>& targets)
    {
        if (auto* a = o->getProperty (key).getArray())
            for (int i = 0; i < 4; ++i)
            {
                const int t = i < a->size() ? juce::jlimit (0, cs::kDrumPadCount, (int) (*a)[i]) : 0;
                targets[(size_t) i] = t == pad + 1 ? 0 : t;   // a pad never targets itself
            }
    };

    readTargets ("simultTargets", p.simultTargets);
    readTargets ("muteTargets", p.muteTargets);

    if (o->hasProperty ("triggerMode"))
        p.triggerMode = o->getProperty ("triggerMode").toString().equalsIgnoreCase ("gate")
                            ? cs::DrumTriggerMode::Gate
                            : cs::DrumTriggerMode::OneShot;

    // A patch may target any of the four velocity layers; absent `layer`, it
    // addresses the primary (the pre-layer UI's behaviour).
    const int layerIndex = juce::jlimit (0, cs::kDrumLayerCount - 1, (int) number ("layer", 0));
    auto& l = layerIndex == 0 ? p.layer : p.altLayers[(size_t) (layerIndex - 1)];

    l.volume = juce::jlimit (0.0f, 2.0f, (float) number ("layerVolume", l.volume));
    l.pan = juce::jlimit (0.0f, 1.0f, (float) number ("layerPan", l.pan));
    l.tuneCoarse = juce::jlimit (-24, 24, (int) number ("tuneCoarse", l.tuneCoarse));
    l.tuneFine = juce::jlimit (-100.0f, 100.0f, (float) number ("tuneFine", l.tuneFine));
    l.direction = boolean ("reverse", l.direction != 0) ? 1 : 0;
    l.velStart = juce::jlimit (0, 127, (int) number ("velStart", l.velStart));
    l.velEnd = juce::jlimit (l.velStart, 127, (int) number ("velEnd", l.velEnd));

    // Playable region. The sampler plays sampleStart/sampleEnd; the slice
    // fields are MPC bookkeeping. "sliceStart"/"sliceEnd" used to be stored
    // without reaching playback, so they now set the region too.
    if (o->hasProperty ("sampleStart") || o->hasProperty ("sliceStart"))
    {
        const int start = juce::jmax (0, (int) number ("sampleStart", number ("sliceStart", l.sampleStart)));
        l.sampleStart = start;
        l.sliceStart = start;
    }

    if (o->hasProperty ("sampleEnd") || o->hasProperty ("sliceEnd"))
    {
        const int end = (int) number ("sampleEnd", number ("sliceEnd", l.sampleEnd));
        l.sampleEnd = end > l.sampleStart ? end : -1;
        l.sliceEnd = l.sampleEnd;
    }

    // Loop (previously reachable only through .xpm/.csk import).
    l.loop = boolean ("loop", l.loop);
    l.loopMode = juce::jlimit (0, 1, (int) number ("loopMode", l.loopMode));
    l.loopStart = juce::jmax (0, (int) number ("loopStart", l.loopStart));

    if (o->hasProperty ("loopEnd"))
    {
        const int loopEnd = (int) number ("loopEnd", l.loopEnd);
        l.loopEnd = loopEnd > l.loopStart ? loopEnd : -1;
    }

    l.loopCrossfadeSamples = juce::jmax (0, (int) number ("loopCrossfade", l.loopCrossfadeSamples));

    l.offset = juce::jmax (0, (int) number ("offset", l.offset));
    l.keyTrack = boolean ("keyTrack", l.keyTrack);
    l.rootNote = juce::jlimit (0, 127, (int) number ("rootNote", l.rootNote));
    l.pitchRandom = juce::jlimit (0.0f, 1.0f, (float) number ("pitchRandom", l.pitchRandom));
    l.volumeRandom = juce::jlimit (0.0f, 1.0f, (float) number ("volumeRandom", l.volumeRandom));
    l.panRandom = juce::jlimit (0.0f, 1.0f, (float) number ("panRandom", l.panRandom));
    l.offsetRandom = juce::jlimit (0.0f, 1.0f, (float) number ("offsetRandom", l.offsetRandom));

    if (o->hasProperty ("active"))
        l.active = boolean ("active", l.active);

    if (o->hasProperty ("sampleName"))
        l.sampleName = o->getProperty ("sampleName").toString().toStdString();

    engine->drums().setProgram (program);
    push();
}

void DrumMachineController::setChannel (int channel, const juce::var& patch)
{
    if (! juce::isPositiveAndBelow (channel, cs::kDrumChannelCount))
        return;

    auto* o = patch.getDynamicObject();

    if (o == nullptr)
        return;

    auto program = engine->drums().programCopy();
    auto& c = program.channels[channel];

    if (o->hasProperty ("volume")) c.volume = juce::jlimit (0.0f, 2.0f, (float) (double) o->getProperty ("volume"));
    if (o->hasProperty ("pan"))    c.pan = juce::jlimit (0.0f, 1.0f, (float) (double) o->getProperty ("pan"));
    if (o->hasProperty ("mute"))   c.mute = (bool) o->getProperty ("mute");
    if (o->hasProperty ("solo"))   c.solo = (bool) o->getProperty ("solo");

    engine->drums().setProgram (program);
    push();
}

void DrumMachineController::clearPad (int pad)
{
    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return;

    // Clear every velocity layer, not just the primary: leaving alt samples
    // behind meant a cleared pad could still speak at low velocity. One undo
    // group so a single Undo restores the whole pad, not just one layer.
    engine->drums().beginUndoGroup();

    for (int li = 0; li < cs::kDrumLayerCount; ++li)
        engine->drums().setSample (pad, li, nullptr);

    auto program = engine->drums().programCopy();
    program.pads[pad].layer = cs::DrumLayer {};

    for (auto& alt : program.pads[pad].altLayers)
        alt = cs::DrumLayer {};

    engine->drums().setProgram (program);
    engine->drums().endUndoGroup();

    callbacks.notify (true, "Cleared pad " + juce::String (pad + 1));
    push();
    callbacks.pushState();
}

juce::var DrumMachineController::peaks (int pad, int buckets, int layer) const
{
    juce::Array<juce::var> arr;
    const int li = juce::jlimit (0, cs::kDrumLayerCount - 1, layer);

    for (float peak : engine->drums().samplePeaks (pad, li, juce::jlimit (8, 512, buckets)))
        arr.add (peak);

    return juce::var (arr);
}

void DrumMachineController::play()
{
    engine->drums().setSequencerTempo (callbacks.tempo());
    engine->drums().setSequencerPlaying (true);
    push();
}

void DrumMachineController::stop()
{
    engine->drums().setSequencerPlaying (false);
    engine->drums().setSequencerRecording (false);
    engine->drums().allNotesOff();
    push();
}

void DrumMachineController::record (bool recording)
{
    if (recording)
    {
        engine->drums().setSequencerTempo (callbacks.tempo());
        engine->drums().setSequencerPlaying (true);
    }

    engine->drums().setSequencerRecording (recording);
    callbacks.notify (true, recording ? "Drum recording armed" : "Drum recording off");
    push();
}

void DrumMachineController::toggleStep (int pad, int step)
{
    engine->drums().toggleStep (pad, step);
    push();
}

void DrumMachineController::clearPattern()
{
    engine->drums().clearPattern();
    push();
}

void DrumMachineController::resetKit()
{
    auto& drums = engine->drums();
    drums.beginUndoGroup();

    // The factory program, then every pattern emptied, so a v1 load does not
    // leave the previously open project's steps and samples in place.
    drums.setProgram (cs::makeDefaultDrumProgram());

    std::array<cs::StepSequencer, cs::kDrumPatternCount> blank;

    for (auto& pattern : blank)
        pattern.clearAll();

    drums.setPatternSet (blank);
    drums.setChain ({});
    drums.setChainMode (false);
    drums.endUndoGroup();
    push();
}

void DrumMachineController::setPatternGrid (int stepsPerBeat)
{
    engine->drums().setPatternStepsPerBeat (stepsPerBeat);
    push();
}

void DrumMachineController::setSwingDivision (int division)
{
    engine->drums().setPatternSwingDivision (division);
    push();
}

void DrumMachineController::setBeatsPerBar (int beats)
{
    engine->drums().setPatternBeatsPerBar (beats);
    push();
}

void DrumMachineController::setRowMute (int pad, bool muted)
{
    engine->drums().setRowMute (pad, muted);
    push();
}

void DrumMachineController::setStepNudge (int pad, int step, int ticks)
{
    engine->drums().setStepNudge (pad, step, ticks);
    push();
}

void DrumMachineController::setSwing (double amount)
{
    engine->drums().setPatternSwing (amount);
    push();
}

void DrumMachineController::setPatternLength (int steps)
{
    engine->drums().setPatternLength (steps);
    push();
}

void DrumMachineController::setStep (int pad, int step, bool on, float velocity)
{
    engine->drums().setStep (pad, step, on, velocity);
    push();
}

void DrumMachineController::selectPattern (int index)
{
    engine->drums().selectPattern (index);
    push();
}

void DrumMachineController::setChain (const juce::var& patternIndices)
{
    std::vector<int> chain;

    if (const auto* array = patternIndices.getArray())
        for (const auto& value : *array)
            chain.push_back ((int) value);

    engine->drums().setChain (chain);
    push();
}

void DrumMachineController::setChainMode (bool enabled)
{
    engine->drums().setChainMode (enabled);
    push();
}

void DrumMachineController::setChainRepeats (const juce::var& repeats)
{
    std::vector<int> values;

    if (const auto* array = repeats.getArray())
        for (const auto& value : *array)
            values.push_back ((int) value);

    engine->drums().setChainRepeats (values);
    push();
}

void DrumMachineController::setQuantize (int steps)
{
    engine->drums().setRecordQuantize (steps);
    push();
}

void DrumMachineController::editSample (int pad, const juce::var& options)
{
    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return;

    const auto* optionsObject = options.getDynamicObject();
    const int layer = optionsObject != nullptr && optionsObject->hasProperty ("layer")
                          ? juce::jlimit (0, cs::kDrumLayerCount - 1, (int) optionsObject->getProperty ("layer"))
                          : 0;
    auto source = engine->drums().sampleFor (pad, layer);

    if (source == nullptr)
    {
        callbacks.notify (false, "No sample on pad " + juce::String (pad + 1)
                                      + " layer " + juce::String (layer + 1));
        return;
    }

    cs::SampleEditOptions ops;

    if (auto* o = optionsObject)
    {
        auto number = [o] (const char* key, double fallback)
        {
            return o->hasProperty (key) ? (double) o->getProperty (key) : fallback;
        };

        auto boolean = [o] (const char* key, bool fallback)
        {
            return o->hasProperty (key) ? (bool) o->getProperty (key) : fallback;
        };

        ops.startSample = (int) number ("startSample", -1);
        ops.endSample = (int) number ("endSample", -1);
        ops.normalize = boolean ("normalize", false);
        ops.reverse = boolean ("reverse", false);
        ops.fadeInMs = number ("fadeInMs", 0.0);
        ops.fadeOutMs = number ("fadeOutMs", 0.0);
        ops.gainDb = number ("gainDb", 0.0);
        ops.removeDc = boolean ("removeDc", false);
        ops.stretchRatio = number ("stretchRatio", 1.0);
    }

    auto edited = cs::applySampleEdit (*source, ops);

    if (edited == nullptr)
    {
        callbacks.notify (false, "Sample edit failed");
        return;
    }

    // Keep the pad's region, loop points and offset on the same audio after a
    // trim/stretch/reverse, and drop the stale file path: the edited audio is
    // not that file any more (a kit save writes it out as a new WAV).
    const int total = source->numSamples();
    const int trimStart = ops.startSample < 0 ? 0 : juce::jlimit (0, total - 1, ops.startSample);
    const int trimEnd = ops.endSample < 0 ? total : juce::jlimit (trimStart + 1, total, ops.endSample);
    const double stretch = std::abs (juce::jlimit (0.25, 4.0, ops.stretchRatio) - 1.0) > 1.0e-3
                               ? (double) edited->numSamples() / (double) juce::jmax (1, trimEnd - trimStart)
                               : 1.0;

    engine->drums().beginUndoGroup();
    engine->drums().setSample (pad, layer, edited);
    engine->drums().remapLayerRegion (pad, layer, trimStart, trimEnd, stretch, ops.reverse,
                                      edited->numSamples());
    {
        auto program = engine->drums().programCopy();
        auto& p = program.pads[pad];
        auto& l = layer == 0 ? p.layer : p.altLayers[(size_t) (layer - 1)];
        l.samplePath.clear();
        engine->drums().setProgram (program);
    }
    engine->drums().endUndoGroup();
    callbacks.notify (true, "Edited pad " + juce::String (pad + 1) + " layer "
                                + juce::String (layer + 1) + " sample");
    push();
    callbacks.pushState();
}

cs::ChopOptions DrumMachineController::chopOptionsFrom (const juce::var& v)
{
    cs::ChopOptions options;

    if (auto* o = v.getDynamicObject())
    {
        const auto mode = o->getProperty ("mode").toString();
        options.mode = mode == "regions" ? cs::ChopMode::Regions
                       : mode == "bpm"   ? cs::ChopMode::Bpm
                       : mode == "manual" ? cs::ChopMode::Manual
                                          : cs::ChopMode::Threshold;

        if (o->hasProperty ("threshold"))
            options.threshold01 = juce::jlimit (0.01f, 1.0f, (float) (double) o->getProperty ("threshold"));
        if (o->hasProperty ("minLength"))
            options.minSliceSamples = juce::jlimit (0, 1 << 22, (int) o->getProperty ("minLength"));
        if (o->hasProperty ("regions"))
            options.regions = juce::jlimit (1, 128, (int) o->getProperty ("regions"));
        if (o->hasProperty ("bpm"))
            options.bpm = juce::jlimit (20.0, 400.0, (double) o->getProperty ("bpm"));
        if (o->hasProperty ("sliceBeats"))
            options.sliceBeats = juce::jlimit (1.0 / 32.0, 64.0, (double) o->getProperty ("sliceBeats"));
        if (o->hasProperty ("snapToZero"))
            options.snapToZero = (bool) o->getProperty ("snapToZero");

        if (auto* markers = o->getProperty ("markers").getArray())
            for (int i = 0; i < juce::jmin (128, markers->size()); ++i)
                options.markers.push_back ((int) (*markers)[i]);
    }

    return options;
}

juce::var DrumMachineController::chopDrumSample (int pad, float threshold01, int minGapSamples)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("mode", "threshold");
    o->setProperty ("threshold", (double) threshold01);
    o->setProperty ("minLength", minGapSamples);
    return chopDrumSampleWith (pad, juce::var (o));
}

juce::var DrumMachineController::chopDrumSampleWith (int pad, const juce::var& optionsVar)
{
    juce::Array<juce::var> out;

    if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
        return juce::var (out);

    auto sample = engine->drums().sampleFor (pad, 0);

    if (sample == nullptr)
        return juce::var (out);

    const auto slices = cs::chopSample (*sample, chopOptionsFrom (optionsVar));

    for (const auto& slice : slices)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("start", slice.start);
        o->setProperty ("end", slice.end);
        out.add (juce::var (o));
    }

    return juce::var (out);
}

void DrumMachineController::assignDrumSlices (int sourcePad, int firstPad,
                                              float threshold01, int minGapSamples)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("mode", "threshold");
    o->setProperty ("threshold", (double) threshold01);
    o->setProperty ("minLength", minGapSamples);
    assignDrumSlicesWith (sourcePad, firstPad, juce::var (o));
}

void DrumMachineController::assignDrumSlicesWith (int sourcePad, int firstPad, const juce::var& optionsVar)
{
    if (! juce::isPositiveAndBelow (sourcePad, cs::kDrumPadCount))
        return;

    auto sample = engine->drums().sampleFor (sourcePad, 0);

    if (sample == nullptr)
    {
        callbacks.notify (false, "No sample on pad " + juce::String (sourcePad + 1));
        return;
    }

    const auto slices = cs::chopSample (*sample, chopOptionsFrom (optionsVar));

    if (slices.empty())
    {
        callbacks.notify (false, "No slices found with those chop settings");
        return;
    }

    if (! cs::assignSlicesToPads (slices, firstPad, cs::kDrumPadCount))
    {
        callbacks.notify (false, "Not enough pads for " + juce::String ((int) slices.size())
                                     + " slices");
        return;
    }

    auto program = engine->drums().programCopy();

    engine->drums().beginUndoGroup();

    for (size_t i = 0; i < slices.size(); ++i)
    {
        const int target = firstPad + (int) i;
        auto& pad = program.pads[target];
        const auto& slice = slices[i];

        // Each target pad plays one slice of the shared source sample, the way
        // MPC's "convert slices to a new program" keeps the chops non-destructive.
        pad.layer.active = true;
        pad.layer.sampleName = sample->name.toStdString();
        pad.layer.samplePath = sample->sourcePath.toStdString();
        pad.layer.sampleStart = slice.start;
        pad.layer.sampleEnd = slice.end;
        pad.layer.sliceStart = slice.start;
        pad.layer.sliceEnd = slice.end;
        pad.layer.sliceIndex = (int) (i + 1);

        engine->drums().setSample (target, 0, sample);
    }

    engine->drums().setProgram (program);
    engine->drums().endUndoGroup();

    callbacks.notify (true, "Assigned " + juce::String ((int) slices.size())
                                + " slices to pads starting at " + juce::String (firstPad + 1));
    push();
    callbacks.pushState();
}

void DrumMachineController::transportTick()
{
    if (engine->drums().isSequencerPlaying())
        callbacks.emitDrumStep (engine->drums().currentStep());

    // Note-repeat hits played while recording are queued by the audio
    // thread; write them into the pattern here.
    engine->drums().commitRecordedRepeats();

    // Live-recorded hits change the pattern without a bridge call; refresh
    // the step grid (at most 30x/s) instead of waiting for the next edit.
    if (engine->drums().takeRecordedChange())
        push();

    inputTick();
}

// ---------------------------------------------------------------- sampler input

namespace
{
    const char* inputStateName (cs::InputSampler::State s)
    {
        switch (s)
        {
            case cs::InputSampler::State::Armed:     return "armed";
            case cs::InputSampler::State::Recording: return "recording";
            case cs::InputSampler::State::Idle:      break;
        }

        return "idle";
    }
}

juce::var DrumMachineController::inputState() const
{
    const auto& in = engine->inputSampler();
    const auto names = engine->inputSourceNames();
    const int src = in.getSource();
    // UI index: input pairs first, "Resample" last.
    const int uiSource = src == cs::InputSampler::kResample ? names.size() - 1
                                                            : juce::jlimit (0, names.size() - 1, src);

    auto* o = new juce::DynamicObject();
    o->setProperty ("enabled", engine->audioInputEnabled());
    o->setProperty ("state", inputStateName (in.state()));
    juce::Array<juce::var> sources;

    for (const auto& n : names)
        sources.add (n);

    o->setProperty ("sources", sources);
    o->setProperty ("source", uiSource);
    o->setProperty ("thresholdDb", in.getThresholdDb());
    o->setProperty ("monitor", in.getMonitor());
    o->setProperty ("pad", inputPad);
    o->setProperty ("layer", inputLayer);
    o->setProperty ("seconds", in.sampleRate() > 0 ? in.recordedSamples() / in.sampleRate() : 0.0);
    o->setProperty ("maxSeconds", in.sampleRate() > 0 ? in.capacitySamples() / in.sampleRate() : 0.0);
    return juce::var (o);
}

juce::var DrumMachineController::setInputEnabled (bool enabled)
{
    juce::String error;

    if (! engine->setAudioInputEnabled (enabled, error))
        callbacks.notify (false, "Audio input: " + error);

    // A source index past the (possibly shorter) list falls back to the first.
    auto& in = engine->inputSampler();

    if (! enabled && in.getSource() != cs::InputSampler::kResample)
        in.setSource (cs::InputSampler::kResample);
    else if (enabled && in.getSource() == cs::InputSampler::kResample)
        in.setSource (0);

    return inputState();
}

juce::var DrumMachineController::armInput (int pad, int layer, bool armed)
{
    if (armed)
    {
        if (! juce::isPositiveAndBelow (pad, cs::kDrumPadCount))
            return inputState();

        inputPad = pad;
        inputLayer = juce::jlimit (0, cs::kDrumLayerCount - 1, layer);
    }

    if (! engine->inputSampler().arm (armed))
    {
        const auto& in = engine->inputSampler();
        callbacks.notify (false, in.hasTake() ? "The sampler is still saving the last take"
                                              : "The audio input is not ready (enable it first)");
    }

    return inputState();
}

juce::var DrumMachineController::stopInput()
{
    engine->inputSampler().stop();
    return inputState();
}

juce::var DrumMachineController::setInputOptions (const juce::var& options)
{
    auto& in = engine->inputSampler();

    if (auto* o = options.getDynamicObject())
    {
        if (o->hasProperty ("source"))
        {
            const int count = engine->inputSourceNames().size();
            const int ui = juce::jlimit (0, count - 1, (int) o->getProperty ("source"));
            in.setSource (ui == count - 1 ? cs::InputSampler::kResample : ui);
        }

        if (o->hasProperty ("thresholdDb"))
            in.setThresholdDb ((float) (double) o->getProperty ("thresholdDb"));

        if (o->hasProperty ("monitor"))
            in.setMonitor ((bool) o->getProperty ("monitor"));
    }

    return inputState();
}

void DrumMachineController::inputTick()
{
    const bool finished = finishTake();
    const int st = (int) engine->inputSampler().state();
    const bool changed = st != lastInputState;
    lastInputState = st;

    if (! callbacks.emitInput || ! (inputMetering || changed || finished))
        return;

    auto s = inputState();
    const auto peaks = engine->inputSampler().readPeaks();

    if (auto* o = s.getDynamicObject())
        o->setProperty ("levels", juce::Array<juce::var> { peaks.first, peaks.second });

    callbacks.emitInput (s);
}

bool DrumMachineController::finishTake()
{
    auto& in = engine->inputSampler();

    if (! in.hasTake())
        return false;

    // One take at a time; a second ready take waits for the pool to drain.
    if (takeFinalizing.load())
        return false;

    const double rate = in.takeSampleRate();
    juce::AudioBuffer<float> take;

    // The handoff is a fast copy on the message thread; everything after it
    // (WAV write + decode, tens of MB for a long take) runs off-thread.
    if (! in.takeRecording (take))
        return false;

    if (take.getNumSamples() == 0)
    {
        callbacks.notify (false, "Nothing was recorded");
        return true;
    }

    if (! recordingsFolder.createDirectory())
    {
        callbacks.notify (false, "Could not create " + recordingsFolder.getFullPathName());
        return true;
    }

    const int pad = inputPad;
    const int layer = inputLayer;
    const auto padName = juce::String::charToString ((juce::juce_wchar) ('A' + pad / 16))
                         + juce::String (pad % 16 + 1).paddedLeft ('0', 2);
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    const auto file = recordingsFolder.getNonexistentChildFile ("Rec " + padName + " " + stamp, ".wav", false);
    const int numSamples = take.getNumSamples();

    takeFinalizing.store (true);

    ioPool->addJob ([this, take = std::move (take), rate, pad, layer, padName, file, numSamples]() mutable
    {
        bool wrote = false;
        juce::String error;

        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            std::unique_ptr<juce::AudioFormatWriter> writer;

            // A resampled mix can exceed 0 dBFS; integer PCM would clip it.
            const bool needsFloat = take.getMagnitude (0, take.getNumSamples()) > 1.0f;

            if (stream != nullptr)
                writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                          .withSampleRate (rate)
                                                          .withNumChannels (2)
                                                          .withBitsPerSample (needsFloat ? 32 : 24)
                                                          .withSampleFormat (needsFloat
                                                              ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                              : juce::AudioFormatWriterOptions::SampleFormat::integral));

            wrote = writer != nullptr && writer->writeFromAudioSampleBuffer (take, 0, take.getNumSamples());
        }

        cs::SamplePtr decoded;

        if (wrote)
            decoded = engine->drums().decodeSampleFile (file, error);

        juce::MessageManager::callAsync (
            [this, guard = owner, wrote, decoded = std::move (decoded), file, pad, layer, padName, error,
             numSamples, rate]() mutable
            {
                if (guard.getComponent() == nullptr)
                    return;

                takeFinalizing.store (false);

                if (decoded == nullptr)
                {
                    callbacks.notify (false, wrote ? ("Recorded, but loading it failed: " + error)
                                                   : ("Could not write " + file.getFullPathName()));
                    return;
                }

                engine->drums().beginUndoGroup();
                engine->drums().setLoadedSample (pad, layer, std::move (decoded), file, {});
                engine->drums().resetLayerRegion (pad, layer);
                engine->drums().endUndoGroup();

                callbacks.notify (true, "Recorded " + juce::String (numSamples / rate, 1) + " s into "
                                            + padName + " layer " + juce::String (layer + 1));
                push();
                callbacks.pushState();
            });
    });

    return true;
}

void DrumMachineController::exportMidi()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                     .getChildFile ("ChordStudio Drums.mid");

    chooser = std::make_unique<juce::FileChooser> ("Export drum pattern MIDI", start, "*.mid");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("mid"))
                                  file = file.withFileExtension ("mid");

                              const int length = engine->drums().patternLength();
                              const double tempo = juce::jlimit (30.0, 300.0, callbacks.tempo());
                              const auto program = engine->drums().programCopy();

                              juce::MidiFile midi;
                              midi.setTicksPerQuarterNote (cs::kDrumPpq);
                              juce::MidiMessageSequence sequence;
                              sequence.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / tempo)), 0.0);
                              const auto& grid = engine->drums().patternSet()[(size_t) engine->drums().currentPatternIndex()];

                              for (int step = 0; step < length; ++step)
                              {

                                  for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
                                  {
                                      const float velocity = engine->drums().stepVelocity (pad, step);

                                      if (velocity <= 0.0f || grid.rowMute (pad))
                                          continue;

                                      const int note = juce::jlimit (0, 127, program.pads[pad].padNote);
                                      const int v = juce::jlimit (1, 127,
                                                                  (int) std::lround (velocity * 127.0f));
                                      // Grid, swing and Shift Timing exactly as the
                                      // sequencer plays them (960 PPQ, like MPC).
                                      // Ratchets export as their repeated hits; probability is
                                      // not representable in a MIDI file, so every chance-based
                                      // step is written as if it fired.
                                      const int ratchet = grid.stepRatchet (pad, step);
                                      const double sub = (double) grid.stepTicks() / (double) ratchet;
                                      const double gate = ratchet > 1 ? std::min ((double) grid.stepLength (pad, step), sub) * 0.5
                                                                      : (double) grid.stepLength (pad, step) * 0.5;

                                      for (int k = 0; k < ratchet; ++k)
                                      {
                                          const double ticks = grid.eventTick (pad, step) + (double) k * sub;

                                          if (ticks >= (double) grid.lengthTicks())
                                              break;

                                          sequence.addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) v), ticks);
                                          sequence.addEvent (juce::MidiMessage::noteOff (10, note), ticks + gate);
                                      }
                                  }
                              }

                              sequence.updateMatchedPairs();
                              midi.addTrack (sequence);

                              juce::FileOutputStream midiOut (file);
                              const bool ok = midiOut.openedOk() && midi.writeTo (midiOut);
                              callbacks.notify (ok, ok ? "Drum MIDI exported: " + file.getFileName()
                                                       : juce::String ("Drum MIDI export failed."));
                          });
}

void DrumMachineController::undoEdit()
{
    if (engine->drums().undo())
    {
        callbacks.notify (true, "Undid drum edit");
        push();
        callbacks.pushState();
    }
}

void DrumMachineController::resolveKitSamples()
{
    const auto program = engine->drums().programCopy();
    int loaded = 0;

    for (int i = 0; i < cs::kDrumPadCount; ++i)
    {
        for (int li = 0; li < cs::kDrumLayerCount; ++li)
        {
            if (engine->drums().sampleFor (i, li) != nullptr)
                continue;

            const auto& layer = li == 0 ? program.pads[i].layer
                                        : program.pads[i].altLayers[(size_t) (li - 1)];
            const auto name = juce::String (layer.sampleName);

            // Resolve by name against the user's registered sample folders
            // only. Following an .xpm's own SampleFile path directly would let
            // a shared program name any file on the machine (and any UNC
            // share) and have it loaded.
            const auto file = name.isNotEmpty() ? library->resolveByName (name) : juce::File();

            if (file == juce::File())
                continue;

            juce::String error;

            if (engine->drums().loadSample (i, li, file, error))
                ++loaded;
        }
    }

    callbacks.notify (loaded > 0, loaded > 0 ? "Resolved " + juce::String (loaded) + " sample(s)"
                                             : juce::String ("No samples resolved from the library"));
    push();
}

void DrumMachineController::saveKitFile()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                     .getChildFile ("ChordStudio Kit.csk");

    chooser = std::make_unique<juce::FileChooser> ("Save drum kit", start, "*.csk");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("csk"))
                                  file = file.withFileExtension ("csk");

                              juce::String error;

                              if (! saveKitTo (file, error))
                              {
                                  callbacks.notify (false, "Kit save failed: " + error);
                                  return;
                              }

                              callbacks.notify (true, "Kit saved: " + file.getFileName());
                          });
}

bool DrumMachineController::saveKitTo (const juce::File& file, juce::String& error)
{
    auto kitStorage = std::make_unique<cs::DrumKitData>();   // >1 MB: never on the stack
    auto& kit = *kitStorage;
    kit.program = engine->drums().programCopy();
    kit.patterns = engine->drums().patternSet();
    kit.patternIndex = engine->drums().currentPatternIndex();
    kit.chain = engine->drums().chain();
    kit.chainRepeats = engine->drums().chainRepeatsCopy();
    kit.chainMode = engine->drums().chainMode();
    kit.recordQuantize = engine->drums().recordQuantize();

    const auto kitDataDir = file.getParentDirectory()
                                .getChildFile (file.getFileNameWithoutExtension() + "_[KitData]");

    // Pads that share one decoded sample (chopped slices of a break) share one
    // file: writing a full copy per pad multiplied disk use and, after reload,
    // RAM by the number of slices.
    std::map<const cs::Sample*, std::string> savedThisPass;

    for (int i = 0; i < cs::kDrumPadCount; ++i)
    {
        const auto& padSettings = kit.program.pads[i];

        for (int li = 0; li < cs::kDrumLayerCount; ++li)
        {
            const auto& layer = li == 0
                                    ? padSettings.layer
                                    : padSettings.altLayers[(size_t) (li - 1)];
            auto& stored = kit.samplePaths[(size_t) i][(size_t) li];
            stored.clear();

            auto sample = engine->drums().sampleFor (i, li);

            if (sample == nullptr)
                continue;

            if (const auto shared = savedThisPass.find (sample.get()); shared != savedThisPass.end())
            {
                stored = shared->second;
                continue;
            }

            const auto kitDir = file.getParentDirectory();

            // Only a sample whose *actual* origin
            // (Sample::sourcePath, set when it was
            // decoded) is already inside this kit
            // folder may be referenced by a relative
            // path. Everything else — a memory drop,
            // a library file, or an .xpm SampleFile
            // that is relative to wherever the .xpm
            // lived — is copied into
            // <name>_[KitData]/ so the saved kit is
            // self-contained and re-loadable.
            const juce::File origin (sample->sourcePath);

            if (origin.existsAsFile() && origin.isAChildOf (kitDir))
            {
                stored = origin.getRelativePathFrom (kitDir).toStdString();
                savedThisPass[sample.get()] = stored;
                continue;
            }

            kitDataDir.createDirectory();

            const auto base = juce::String (layer.sampleName).isNotEmpty()
                                  ? juce::String (layer.sampleName)
                                  : juce::String ("pad") + juce::String (i + 1);
            const auto layerSuffix = li == 0 ? juce::String()
                                             : "_L" + juce::String (li + 1);
            const auto name = juce::String (i + 1).paddedLeft ('0', 2) + layerSuffix + "_"
                              + juce::File::createLegalFileName (base) + ".wav";
            auto wavFile = kitDataDir.getChildFile (name);

            // Never overwrite a WAV that another loaded sample still reads as
            // its source (an edited pad named like the slice file its
            // siblings share would otherwise change their audio on reload).
            // A sample already written by an earlier save keeps its file.
            {
                juce::File previous;

                for (const auto& [path, record] : writtenKitSamples)
                {
                    const juce::File f (path);

                    if (record.sample.lock() == sample && f.existsAsFile() && f.getSize() == record.bytes
                        && f.isAChildOf (kitDataDir))
                    {
                        previous = f;
                        break;
                    }
                }

                if (previous != juce::File())
                {
                    wavFile = previous;
                }
                else if (wavFile.existsAsFile())
                {
                    bool inUse = false;

                    for (int p = 0; p < cs::kDrumPadCount && ! inUse; ++p)
                        for (int q = 0; q < cs::kDrumLayerCount && ! inUse; ++q)
                            if (auto other = engine->drums().sampleFor (p, q);
                                other != nullptr && other != sample
                                && juce::File (other->sourcePath) == wavFile)
                                inUse = true;

                    if (inUse)
                        wavFile = wavFile.getNonexistentSibling (false);
                }
            }

            const auto key = wavFile.getFullPathName();
            const auto cached = writtenKitSamples.find (key);

            if (cached != writtenKitSamples.end() && cached->second.sample.lock() == sample
                && wavFile.existsAsFile() && wavFile.getSize() == cached->second.bytes)
            {
                stored = wavFile.getRelativePathFrom (kitDir).toStdString();
                savedThisPass[sample.get()] = stored;
                continue;
            }

            if (writeSampleToWav (*sample, wavFile))
            {
                stored = wavFile.getRelativePathFrom (kitDir).toStdString();
                writtenKitSamples[key] = { sample, wavFile.getSize() };
                savedThisPass[sample.get()] = stored;
            }
            else
            {
                // Saving the kit now would record a path to a truncated or missing
                // WAV and the kit would reload with silent pads. Fail loudly.
                error = "Could not write sample \"" + name + "\" to " + wavFile.getFullPathName();
                return false;
            }
        }
    }

    return cs::saveDrumKit (kit, file, error);
}

void DrumMachineController::loadKitFile()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Load drum kit", start, "*.csk");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              juce::String error;
                              int loaded = 0;

                              if (! loadKitFrom (file, error, loaded))
                              {
                                  callbacks.notify (false, "Kit load failed: " + error);
                                  return;
                              }

                              callbacks.notify (true, "Kit loaded: " + file.getFileName()
                                                          + " (" + juce::String (loaded) + " samples)");
                              push();
                              callbacks.pushState();
                          });
}

bool DrumMachineController::loadKitFrom (const juce::File& file, juce::String& error, int& loaded)
{
    auto kitStorage = std::make_unique<cs::DrumKitData>();   // >1 MB: never on the stack
    auto& kit = *kitStorage;

    try
    {
        if (! cs::loadDrumKit (file, kit, error))
            return false;
    }
    catch (const std::exception& e)
    {
        error = juce::String (e.what());
        return false;
    }
    catch (...)
    {
        error = "unreadable kit";
        return false;
    }

    engine->drums().beginUndoGroup();
    engine->drums().setProgram (kit.program);
    engine->drums().setPatternSet (kit.patterns);
    engine->drums().selectPattern (kit.patternIndex);
    engine->drums().setChain (kit.chain);
    engine->drums().setChainRepeats (kit.chainRepeats);
    engine->drums().setChainMode (kit.chainMode);
    engine->drums().setRecordQuantize (kit.recordQuantize);

    loaded = 0;

    const auto kitDir = file.getParentDirectory();
    // One decode per file: slices saved as a shared WAV come back shared.
    std::map<juce::String, cs::SamplePtr> decodedThisLoad;

    for (int i = 0; i < cs::kDrumPadCount; ++i)
    {
        const auto& padSettings = kit.program.pads[i];

        for (int li = 0; li < cs::kDrumLayerCount; ++li)
        {
            juce::String e;
            const auto storedPath = juce::String (kit.samplePaths[(size_t) i][(size_t) li]).trim();
            bool handled = false;

            // Never follow a stored path outside the
            // kit folder: resolve it, then require
            // containment, so a hostile kit cannot
            // read an arbitrary local file or probe a
            // UNC share. DrumKitFile already drops
            // absolute/UNC/".." entries; this is the
            // belt-and-braces re-check at the point
            // of use.
            if (storedPath.isNotEmpty())
            {
                auto pathFile = kitDir.getChildFile (storedPath);

                if (cs::isContainedPath (kitDir, pathFile) && pathFile.existsAsFile())
                {
                    const auto& saved = li == 0 ? padSettings.layer : padSettings.altLayers[(size_t) (li - 1)];

                    const auto key = pathFile.getFullPathName();

                    if (const auto hit = decodedThisLoad.find (key); hit != decodedThisLoad.end())
                    {
                        engine->drums().setLoadedSample (i, li, hit->second, pathFile,
                                                         juce::String (saved.sampleName));
                        ++loaded;
                    }
                    else if (engine->drums().loadSample (i, li, pathFile, e, juce::String (saved.sampleName)))
                    {
                        decodedThisLoad[key] = engine->drums().sampleFor (i, li);
                        ++loaded;
                    }

                    handled = true;
                }
            }

            if (handled)
                continue;

            // Embedded audio exists for the primary
            // layer only.
            if (li == 0 && ! kit.sampleData[(size_t) i].empty())
            {
                juce::MemoryOutputStream decoded;

                if (juce::Base64::convertFromBase64 (decoded, juce::String (kit.sampleData[(size_t) i])))
                    if (engine->drums().loadSampleFromMemory (
                            i, 0, decoded.getData(), decoded.getDataSize(),
                            juce::String (padSettings.layer.sampleName), e))
                        ++loaded;

                continue;
            }

            const auto& layer = li == 0 ? padSettings.layer
                                        : padSettings.altLayers[(size_t) (li - 1)];
            const auto name = juce::String (layer.sampleName);

            if (name.isNotEmpty())
            {
                const auto resolved = library->resolveByName (name);

                if (resolved != juce::File() && engine->drums().loadSample (i, li, resolved, e))
                    ++loaded;
            }
        }
    }

    engine->drums().endUndoGroup();
    return true;
}

void DrumMachineController::importMidi()
{
    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Import drum MIDI / .sxq", start, "*.mid;*.sxq");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              juce::FileInputStream input (file);

                              if (! input.openedOk())
                              {
                                  callbacks.notify (false, "Cannot open " + file.getFileName());
                                  return;
                              }

                              juce::MidiFile midi;

                              if (! midi.readFrom (input))
                              {
                                  callbacks.notify (false, "Not a valid MIDI file");
                                  return;
                              }

                              // A negative time format is SMPTE (frames per
                              // second), not ticks per quarter note. Forcing it
                              // through jmax(1, ...) turned every timestamp into
                              // nonsense; convert to seconds and place steps
                              // against the project tempo instead.
                              const int timeFormat = (int) midi.getTimeFormat();
                              const bool smpte = timeFormat < 0;

                              if (smpte)
                                  midi.convertTimestampTicksToSeconds();

                              const double stepsPerBeat = (double) cs::kDrumStepsPerBar / 4.0;
                              const double ticksPerStep = smpte
                                                              ? 0.0
                                                              : (double) juce::jmax (1, timeFormat) / stepsPerBeat;
                              const double secondsPerStep =
                                  60.0 / juce::jmax (20.0, callbacks.tempo()) / stepsPerBeat;

                              const auto program = engine->drums().programCopy();

                              auto patternStorage = std::make_unique<cs::StepSequencer>();
                              auto& pattern = *patternStorage;
                              // Open the full grid before writing: a fresh
                              // pattern is 16 steps and setStep ignores
                              // anything past its length, so every hit after
                              // bar 1 used to be dropped (and still counted
                              // as imported). Trimmed to whole bars below.
                              pattern.setLength (cs::kDrumMaxSteps);
                              int maxStep = 0;
                              int mapped = 0;
                              int skipped = 0;

                              for (int t = 0; t < midi.getNumTracks(); ++t)
                              {
                                  const auto* track = midi.getTrack (t);

                                  for (int i = 0; i < track->getNumEvents(); ++i)
                                  {
                                      const auto& message = track->getEventPointer (i)->message;

                                      if (! message.isNoteOn())
                                          continue;

                                      const int note = message.getNoteNumber();
                                      int pad = -1;

                                      for (int p = 0; p < cs::kDrumPadCount; ++p)
                                          if (program.pads[p].padNote == note)
                                      {
                                          pad = p;
                                          break;
                                      }

                                      if (pad < 0)
                                          continue;

                                      const double timestamp = message.getTimeStamp();
                                      const double exactStep = smpte ? timestamp / secondsPerStep
                                                                     : timestamp / ticksPerStep;
                                      const int step = (int) std::lround (exactStep);

                                      if (step < 0 || step >= cs::kDrumMaxSteps)
                                      {
                                          ++skipped;
                                          continue;
                                      }

                                      pattern.setStep (pad, step, true, (float) message.getFloatVelocity());
                                      // Off-grid timing (swing, triplets,
                                      // feel) survives as the step's nudge
                                      // instead of being rounded away.
                                      pattern.setStepNudge (pad, step, (int) std::lround (
                                          (exactStep - (double) step) * (double) pattern.stepTicks()));
                                      maxStep = juce::jmax (maxStep, step);
                                      ++mapped;
                                  }
                              }

                              if (mapped == 0)
                              {
                                  callbacks.notify (false, skipped > 0
                                                     ? "No notes landed in range (" + juce::String (skipped)
                                                           + " fell past " + juce::String (cs::kDrumMaxSteps)
                                                           + " steps)"
                                                     : juce::String ("No playable notes found (pads map by note number)"));
                                  return;
                              }

                              pattern.setLength (juce::jlimit (cs::kDrumStepsPerBar, cs::kDrumMaxSteps,
                                                               ((maxStep / cs::kDrumStepsPerBar) + 1) * cs::kDrumStepsPerBar));

                              engine->drums().setPattern (engine->drums().currentPatternIndex(), pattern);
                              // Say so rather than silently importing a truncated
                              // pattern: the grid holds four bars of 16ths.
                              callbacks.notify (true, "Imported " + juce::String (mapped) + " hits from "
                                                         + file.getFileName()
                                                         + (skipped > 0 ? " (" + juce::String (skipped)
                                                                              + " past the "
                                                                              + juce::String (cs::kDrumMaxSteps / cs::kDrumStepsPerBar)
                                                                              + "-bar grid skipped)"
                                                                        : juce::String()));
                              push();
                              callbacks.pushState();
                          });
}
