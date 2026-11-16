// HardwareInputController: MPD226 control surface and MIDI map, extracted
// from MainComponent. Behaviour is unchanged; the generator access goes
// through the controller pointers and the UI/audio effects go through
// Callbacks.
#include "app/HardwareInputController.h"
#include "app/CompositionController.h"
#include "app/ProgressionLibraryController.h"
#include "app/DrumMachineController.h"

#include "chords/Scale.h"
#include "midi/MidiMapData.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    // 0 = soft (eases reaching high velocities), 1 = linear, 2 = hard.
    // Pure, so the MIDI thread's drum fast path can use it.
    float applyVelocityCurveFor (float velocity, int curve)
    {
        velocity = juce::jlimit (0.0f, 1.0f, velocity);

        switch (curve)
        {
            case 0:  return std::sqrt (velocity);
            case 2:  return velocity * velocity;
            default: return velocity;
        }
    }
}

HardwareInputController::HardwareInputController (juce::Component* ownerComponent,
                                                  cs::AudioEngine* engineToUse,
                                                  CompositionController* compositionToUse,
                                                  ProgressionLibraryController* progressionToUse,
                                                  DrumMachineController* drumsToUse,
                                                  Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      composition (compositionToUse),
      progression (progressionToUse),
      drums (drumsToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);
    jassert (composition != nullptr);
    jassert (progression != nullptr);
    jassert (drums != nullptr);

    mapper.load();

    mapper.onPad = [this] (int idx, float velocity)
    {
        auto ownerCopy = owner;

        // Drum mode, MIDI thread: sound the pad now, from this thread, and
        // only do the bookkeeping (selection, recording, LEDs, UI) on the
        // message thread. Routing the hit itself through callAsync made
        // finger-drumming latency depend on how busy the UI was.
        if (drumFastPath.load() && juce::isPositiveAndBelow (idx, cs::kHardwarePadCount))
        {
            const float vel = fullLevelOn.load() ? 1.0f
                                                 : applyVelocityCurveFor (velocity, velocityCurveAtomic.load());
            // Stamped here, on the MIDI thread: live recording places the hit
            // by this time, not by when the message thread gets to it.
            const double hitMs = juce::Time::getMillisecondCounterHiRes();
            const int pad = idx + padOffset.load();
            engine->drums().triggerPadFromMidi (pad, vel);

            if (noteRepeatOn.load())
                engine->drums().holdRepeatPad (pad, vel);

            juce::MessageManager::callAsync ([this, ownerCopy, pad, vel, hitMs]
            {
                if (ownerCopy.getComponent() != nullptr)
                    afterFastPadHit (pad, vel, hitMs);
            });

            return;
        }

        juce::MessageManager::callAsync ([this, ownerCopy, idx, velocity]
        {
            if (ownerCopy.getComponent() != nullptr)
                handlePad (idx, velocity);
        });
    };
    mapper.onPadRelease = [this] (int idx)
    {
        auto ownerCopy = owner;

        if (drumFastPath.load() && juce::isPositiveAndBelow (idx, cs::kHardwarePadCount))
        {
            const int pad = idx + padOffset.load();
            engine->drums().releaseRepeatPad (pad);
            engine->drums().releasePadFromMidi (pad);

            juce::MessageManager::callAsync ([this, ownerCopy, pad]
            {
                if (ownerCopy.getComponent() != nullptr)
                    padHeld[(size_t) pad] = false;
            });

            return;
        }

        juce::MessageManager::callAsync ([this, ownerCopy, idx]
        {
            if (ownerCopy.getComponent() != nullptr)
                handlePadRelease (idx);
        });
    };
    mapper.onFunction = [this] (int idx)
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([this, ownerCopy, idx]
        {
            if (ownerCopy.getComponent() != nullptr)
                handleFunction (idx);
        });
    };
    mapper.onFader = [this] (int idx, float v)
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([this, ownerCopy, idx, v]
        {
            if (ownerCopy.getComponent() != nullptr)
                applyTrackFader (idx, v);
        });
    };
    mapper.onKnob = [this] (int idx, float v)
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([this, ownerCopy, idx, v]
        {
            if (ownerCopy.getComponent() != nullptr)
                applyKnob (idx, v);
        });
    };
    mapper.onSwitch = [this] (int idx)
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([this, ownerCopy, idx]
        {
            if (ownerCopy.getComponent() != nullptr)
                handleSwitch (idx);
        });
    };
    mapper.onTransport = [this] (int idx)
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([this, ownerCopy, idx]
        {
            if (ownerCopy.getComponent() != nullptr)
                handleTransport (idx);
        });
    };

    refreshFastPath();
}

void HardwareInputController::refreshFastPath()
{
    velocityCurveAtomic = mapper.map().velocityCurve;
    drumFastPath = padModeIndex == 1 && ! eraseModeOn && ! sixteenLevelOn
                   && ! progression->isPadPerformEnabled();
}

void HardwareInputController::afterFastPadHit (int pad, float velocity, double hitTimeMs)
{
    padHeld[(size_t) pad] = true;
    currentDrumPad = pad;
    lastPadVelocity[(size_t) pad] = velocity;
    engine->drums().recordHit (pad, velocity, hitTimeMs);

    if (feedback.isEnabled())
    {
        const int note = mapper.map().padNotes[pad % cs::MidiMapData::kPadCount];

        if (note >= 0)
            feedback.flash (note, 100, 140);
    }

    callbacks.emitEvent ("drumPadHit", pad % 16);
}

bool HardwareInputController::processMidi (const juce::MidiMessage& message)
{
    const bool mapped = mapper.process (message);
    recordMidi (message, mapped);
    return mapped;
}

void HardwareInputController::selectTrack (int index)
{
    currentTrack = juce::jlimit (0, cs::AudioEngine::kNumTracks - 1, index);
    engine->liveTargetTrack = currentTrack;
}


void HardwareInputController::handlePad (int index, float velocity)
{
    velocity = applyVelocityCurveFor (velocity, mapper.map().velocityCurve);

    // Light the pad that was hit (when LED feedback is on).
    if (feedback.isEnabled() && juce::isPositiveAndBelow (index, cs::MidiMapData::kPadCount))
    {
        const int note = mapper.map().padNotes[index];

        if (note >= 0)
            feedback.flash (note, 100, 140);
    }
    if (progression->isPadPerformEnabled())
    {
        const int duration = (int) (60000.0 / juce::jmax (40.0, composition->settings().tempo));
        const auto& pps = progression->padPerformSettings();
        const float padVelocity = juce::jlimit (1, 127, pps.velocity) / 127.0f;

        if (pps.type == cs::PadPerformType::Progressions)
        {
            const auto& progList = progression->progressionList();

            if (! progList.empty())
            {
                const auto& prog = progList[(size_t) juce::jlimit (0, (int) progList.size() - 1,
                                                                   progression->currentProgressionIndex())];

                if (! prog.chords.empty())
                {
                    const auto& chord = prog.chords[(size_t) (index % (int) prog.chords.size())];
                    const int bass = chord.notes.empty() ? 36 : juce::jmax (0, chord.notes.front() - 12);

                    engine->playChordOnTrack (currentTrack, chord.notes, bass, padVelocity, duration);

                    callbacks.emitEvent ("padHit", index % 16);

                    return;
                }
            }
        }
        else if (pps.type != cs::PadPerformType::Custom)
        {
            // Chromatic / Notes / Chords / Chromatic Chords: the pure builder
            // resolves the pad's notes from the scale and the optional overrides.
            const cs::PadPerformContext context { composition->settings().keyPc,
                                                  composition->settings().scale };
            const auto notes = cs::padPerformNotes (pps, context, index, 64);

            if (! notes.empty())
            {
                engine->playChordOnTrack (currentTrack, notes, notes.front() - 12, padVelocity, duration);

                callbacks.emitEvent ("padHit", index % 16);

                return;
            }
        }
    }

    if (padModeIndex == 1)
    {
        const int pad = juce::jlimit (0, cs::kHardwarePadCount - 1, index) + padOffset.load();

        if (eraseModeOn)
        {
            if (engine->drums().isSequencerPlaying())
            {
                // MPC: hold Erase + a pad while playing to remove its hits as
                // the playhead passes them (it used to wipe the whole row).
                engine->drums().markUndoPoint();
                padHeld[(size_t) pad] = true;
                eraseLastStep[(size_t) pad] = -1;
                transportTick();
                return;
            }

            engine->drums().clearPadSteps (pad);
            callbacks.notify (true, "Erased steps for pad " + juce::String (pad + 1));
            drums->push();
            return;
        }

        if (sixteenLevelOn)
        {
            // MPC 16 Levels: the 16 pads of the bank play the selected pad at
            // 16 steps of one parameter.
            const int slot = juce::jlimit (0, 15, index % 16);
            float vel = fullLevelOn.load() ? 1.0f : juce::jlimit (0.0f, 1.0f, velocity);
            const auto mods = cs::DrumEngine::sixteenLevelsMods (
                (cs::DrumEngine::SixteenLevels) juce::jlimit (1, 6, sixteenLevelsModeIndex), slot, vel);
            engine->drums().triggerPadWithLive (currentDrumPad, vel, mods);
        }
        else
        {
            padHeld[(size_t) pad] = true;
            currentDrumPad = pad;
            const float vel = fullLevelOn.load() ? 1.0f : juce::jlimit (0.0f, 1.0f, velocity);
            lastPadVelocity[(size_t) pad] = vel;
            engine->drums().triggerPadLive (pad, vel);

            if (noteRepeatOn.load())
                engine->drums().holdRepeatPad (pad, vel);
        }

        callbacks.emitEvent ("drumPadHit", index % 16);

        return;
    }

    const auto& chords = composition->composition().flat;

    if (chords.empty())
        return;

    callbacks.playPad (index);

    callbacks.emitEvent ("padHit", index % 16);
}

void HardwareInputController::handlePadRelease (int index)
{
    if (padModeIndex == 1 && juce::isPositiveAndBelow (index, cs::kHardwarePadCount))
    {
        const int pad = index + padOffset.load();
        padHeld[(size_t) pad] = false;
        engine->drums().releaseRepeatPad (pad);
        engine->drums().releasePadLive (pad);
    }
}

void HardwareInputController::transportTick()
{
    if (! eraseModeOn || padModeIndex != 1 || ! engine->drums().isSequencerPlaying())
        return;

    const int length = juce::jmax (1, engine->drums().patternLength());
    const int now = juce::jlimit (0, length - 1, engine->drums().currentStep());

    for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
    {
        if (! padHeld[(size_t) pad])
            continue;

        int& last = eraseLastStep[(size_t) pad];

        // Every step the playhead crossed since the last tick (30 Hz can skip
        // several at fast tempos / fine grids), wrapping at the pattern end.
        if (last < 0)
            engine->drums().eraseStep (pad, now);
        else
            for (int s = (last + 1) % length, guard = 0; guard < length; s = (s + 1) % length, ++guard)
            {
                engine->drums().eraseStep (pad, s);

                if (s == now)
                    break;
            }

        last = now;
    }
}

void HardwareInputController::handleFunction (int index)
{
    static const char* names[] = { "Note Repeat", "Full Level", "16 Levels",
                                   "Pad Mute", "Erase", "Pad mode" };

    juce::String stateText = "toggled";

    switch (index)
    {
        case 0:
            noteRepeatOn = ! noteRepeatOn.load();

            // Repeats run on the drum engine's audio clock; turning repeat off
            // stops any pad still held.
            if (! noteRepeatOn.load())
                engine->drums().releaseAllRepeatPads();

            stateText = noteRepeatOn.load() ? "on" : "off";
            break;

        case 1:
            fullLevelOn = ! fullLevelOn.load();
            stateText = fullLevelOn.load() ? "on" : "off";
            break;

        case 2:
            sixteenLevelOn = ! sixteenLevelOn;
            stateText = sixteenLevelOn ? "on" : "off";
            break;

        case 3:
        {
            auto program = engine->drums().programCopy();
            program.pads[juce::jlimit (0, cs::kHardwarePadCount - 1, currentDrumPad)].mute
                = ! program.pads[juce::jlimit (0, cs::kHardwarePadCount - 1, currentDrumPad)].mute;
            engine->drums().setProgram (program);
            drums->push();
            stateText = "toggled";
            break;
        }

        case 4:
            eraseModeOn = ! eraseModeOn;
            stateText = eraseModeOn ? "on (hold a pad while playing to erase its hits as they pass; stopped: clears the row)" : "off";
            break;

        case 5:
            padModeIndex = padModeIndex == 0 ? 1 : 0;
            stateText = padModeIndex == 1 ? "drums" : "chords";
            break;

        default:
            return;
    }

    refreshFastPath();
    callbacks.notify (true, juce::String (names[index]) + ": " + stateText);
    callbacks.pushState();
}

void HardwareInputController::setPadMode (int mode)
{
    padModeIndex = juce::jlimit (0, 1, mode);
    refreshFastPath();
    callbacks.pushState();
}

int HardwareInputController::noteRepeatStepsPerBeat (int divisionIndex)
{
    // Index order kept from the old table (1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T)
    // so saved UI state still means the same rate; 1/32T is new.
    static const int kStepsPerBeat[] = { 1, 2, 4, 8, 3, 6, 12 };
    return kStepsPerBeat[juce::jlimit (0, 6, divisionIndex)];
}

void HardwareInputController::setNoteRepeatDivision (int division)
{
    noteRepeatDivisionIndex = juce::jlimit (0, 6, division);
    engine->drums().setNoteRepeatRate (noteRepeatStepsPerBeat (noteRepeatDivisionIndex));
    callbacks.pushState();
}

void HardwareInputController::setSixteenLevelsMode (int mode)
{
    sixteenLevelsModeIndex = juce::jlimit (1, 6, mode);
    callbacks.pushState();
}

void HardwareInputController::applyTrackFader (int faderIndex, float value)
{
    const int track = juce::jlimit (0, cs::AudioEngine::kNumTracks - 1, faderBank * 4 + faderIndex);
    engine->tracks[(size_t) track].gain = juce::jlimit (0.0f, 1.5f, value * 1.5f);
    callbacks.pushTracks();
}

void HardwareInputController::applyKnob (int knobIndex, float value)
{
    value = juce::jlimit (0.0f, 1.0f, value);

    if (knobBankIndex == 1)
    {
        // Groove bank.
        switch (knobIndex)
        {
            case 0: composition->groove().density = value; break;
            case 1: composition->groove().sustain = value; break;
            case 2: composition->groove().strum = value; break;
            case 3: composition->groove().swing = value * 0.5f; break;   // manual swing
            default: break;
        }

        callbacks.markControlDirty();
        return;
    }

    if (knobBankIndex == 2)
    {
        // Voicing-mix bank: each knob is a voicing style weight.
        static const char* kVoiceIds[] = { "close", "drop2", "drop3", "rootless" };

        if (juce::isPositiveAndBelow (knobIndex, 4))
        {
            auto& blend = composition->settings().voicingBlend;
            const std::string id = kVoiceIds[knobIndex];

            blend.erase (std::remove_if (blend.begin(), blend.end(),
                                         [&id] (const auto& p) { return p.first == id; }),
                         blend.end());

            if (value > 0.001f)
                blend.emplace_back (id, (double) value);
        }

        callbacks.markControlDirty();
        return;
    }

    switch (knobIndex)
    {
        case 0: composition->settings().complexity = 1 + (int) std::round (value * 2.0f); break;
        case 1: composition->settings().tempo = 50.0 + std::round (value * 130.0f); break;
        case 2: composition->settings().sections = (int) std::round (value * 12.0f); break;
        case 3: composition->settings().barsPerSection = (int) std::round (value * 4.0f) * 4; break;
        default: break;
    }

    composition->settings().complexity = juce::jlimit (1, 3, composition->settings().complexity);
    composition->settings().tempo = juce::jlimit (30.0, 300.0, composition->settings().tempo);
    composition->settings().sections = juce::jlimit (0, 12, composition->settings().sections);
    composition->settings().barsPerSection = juce::jlimit (0, 16, composition->settings().barsPerSection);

    callbacks.markControlDirty();
}

void HardwareInputController::setKnobBank (int bank)
{
    knobBankIndex = ((bank % 3) + 3) % 3;

    static const char* names[] = { "Transport (complexity / tempo / sections / bars)",
                                   "Groove (density / sustain / strum / swing)",
                                   "Voicing mix (close / drop2 / drop3 / rootless)" };

    callbacks.notify (true, "Knob bank " + juce::String (knobBankIndex + 1) + " - " + names[knobBankIndex]);
    callbacks.pushState();
}

void HardwareInputController::handleSwitch (int index)
{
    switch (index)
    {
        case 0: composition->regenerate(); break;
        case 1:
            faderBank = faderBank == 0 ? 1 : 0;
            callbacks.notify (true, "Fader bank " + juce::String (faderBank + 1)
                                        + " (tracks " + juce::String (faderBank * 4 + 1)
                                        + "-" + juce::String (faderBank * 4 + 4) + ")");
            break;
        case 2: setKnobBank (knobBankIndex + 1); break;
        case 3: engine->panic(); break;
        default: break;
    }
}

void HardwareInputController::handleTransport (int index)
{
    switch (index)
    {
        case 0: composition->regenerate(); break;
        case 1: engine->panic(); break;
        case 2: callbacks.exportMidi(); break;
        default: break;
    }
}

juce::var HardwareInputController::buildMidiMap() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("channel", mapper.map().channelFilter);
    o->setProperty ("velocityCurve", mapper.map().velocityCurve);
    o->setProperty ("learning", mapper.isLearning());
    o->setProperty ("devices", buildMidiDevices());
    o->setProperty ("monitor", buildMidiMonitor());
    o->setProperty ("ledFeedback", feedback.isEnabled());
    o->setProperty ("output", feedback.outputIdentifier());

    {
        juce::Array<juce::var> outs;

        for (const auto& d : cs::MidiFeedback::outputs())
        {
            auto* e = new juce::DynamicObject();
            e->setProperty ("name", d.name);
            e->setProperty ("identifier", d.identifier);
            outs.add (juce::var (e));
        }

        o->setProperty ("outputs", outs);
    }

    auto toArray = [] (const int* values, int count)
    {
        juce::Array<juce::var> arr;

        for (int i = 0; i < count; ++i)
            arr.add (values[i]);

        return arr;
    };

    o->setProperty ("pads", toArray (mapper.map().padNotes, cs::MidiMapData::kPadCount));
    o->setProperty ("faders", toArray (mapper.map().faderCc, cs::MidiMapData::kFaderCount));
    o->setProperty ("knobs", toArray (mapper.map().knobCc, cs::MidiMapData::kKnobCount));
    o->setProperty ("switches", toArray (mapper.map().switchCc, cs::MidiMapData::kSwitchCount));
    o->setProperty ("transport", toArray (mapper.map().transportCc, cs::MidiMapData::kTransportCount));
    o->setProperty ("functions", toArray (mapper.map().functionCc, cs::MidiMapData::kFunctionCount));
    o->setProperty ("functionNotes", toArray (mapper.map().functionNotes, cs::MidiMapData::kFunctionCount));

    return juce::var (o);
}

void HardwareInputController::applyMidiMapPatch (const juce::var& patch)
{
    if (! patch.isObject())
        return;

    auto* obj = patch.getDynamicObject();

    if (obj == nullptr)
        return;

    mapper.edit ([&] (cs::MidiMapData& m)
    {
        if (obj->hasProperty ("channel"))
            m.channelFilter = (int) obj->getProperty ("channel");

        if (obj->hasProperty ("velocityCurve"))
            m.velocityCurve = (int) obj->getProperty ("velocityCurve");

        auto readArray = [obj] (const juce::Identifier& key, int* out, int count)
        {
            if (! obj->hasProperty (key))
                return;

            if (auto* a = obj->getProperty (key).getArray())
                for (int i = 0; i < juce::jmin (count, a->size()); ++i)
                    out[i] = (int) (*a)[i];
        };

        readArray ("pads", m.padNotes, cs::MidiMapData::kPadCount);
        readArray ("faders", m.faderCc, cs::MidiMapData::kFaderCount);
        readArray ("knobs", m.knobCc, cs::MidiMapData::kKnobCount);
        readArray ("switches", m.switchCc, cs::MidiMapData::kSwitchCount);
        readArray ("transport", m.transportCc, cs::MidiMapData::kTransportCount);
        readArray ("functions", m.functionCc, cs::MidiMapData::kFunctionCount);
        readArray ("functionNotes", m.functionNotes, cs::MidiMapData::kFunctionCount);

        m.sanitize();
    });

    mapper.save();
    refreshFastPath();
    pushMidiMap();
}

void HardwareInputController::pushMidiMap()
{
    callbacks.emitEvent ("midiMapChanged", buildMidiMap());
}

void HardwareInputController::notePadTriggered (int pad, float velocity)
{
    if (juce::isPositiveAndBelow (pad, cs::kHardwarePadCount))
    {
        currentDrumPad = pad;
        lastPadVelocity[(size_t) pad] = juce::jlimit (0.0f, 1.0f, velocity);
    }
}

juce::String HardwareInputController::midiMessageText (const juce::MidiMessage& message)
{
    const int ch = message.getChannel();

    if (message.isNoteOn())
        return "Note On  " + juce::MidiMessage::getMidiNoteName (message.getNoteNumber(), true, true, 3)
                   + "  vel " + juce::String (message.getVelocity()) + "  ch" + juce::String (ch);

    if (message.isNoteOff())
        return "Note Off " + juce::MidiMessage::getMidiNoteName (message.getNoteNumber(), true, true, 3)
                   + "  ch" + juce::String (ch);

    if (message.isController())
        return "CC " + juce::String (message.getControllerNumber())
                   + " = " + juce::String (message.getControllerValue()) + "  ch" + juce::String (ch);

    if (message.isChannelPressure())
        return "Pressure " + juce::String (message.getChannelPressureValue()) + "  ch" + juce::String (ch);

    if (message.isAftertouch())
        return "Aftertouch " + juce::MidiMessage::getMidiNoteName (message.getNoteNumber(), true, true, 3)
                   + " = " + juce::String (message.getAfterTouchValue()) + "  ch" + juce::String (ch);

    if (message.isPitchWheel())
        return "Pitch " + juce::String (message.getPitchWheelValue()) + "  ch" + juce::String (ch);

    if (message.isProgramChange())
        return "Program " + juce::String (message.getProgramChangeNumber()) + "  ch" + juce::String (ch);

    return "MIDI  ch" + juce::String (ch);
}

void HardwareInputController::recordMidi (const juce::MidiMessage& message, bool mapped)
{
    // No allocation and no formatting on the MIDI thread: MidiMessage is a
    // fixed-size byte array and the ring never reallocates. `device` and `text`
    // are built in buildMidiMonitor() on the message thread instead.
    const juce::SpinLock::ScopedLockType sl (monitorLock);
    monitor[(size_t) monitorWrite] = { message,
                                       juce::Time::getMillisecondCounterHiRes(),
                                       mapped };
    monitorWrite = (monitorWrite + 1) % kMonitorCapacity;
}

juce::var HardwareInputController::buildMidiDevices() const
{
    juce::Array<juce::var> arr;

    for (const auto& d : juce::MidiInput::getAvailableDevices())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", d.name);
        o->setProperty ("identifier", d.identifier);
        o->setProperty ("enabled", engine->deviceManager.isMidiInputDeviceEnabled (d.identifier));
        arr.add (juce::var (o));
    }

    return juce::var (arr);
}

juce::var HardwareInputController::buildMidiMonitor() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("lastDevice", engine->getLastMidiInputName());
    o->setProperty ("count", (juce::int64) engine->midiActivityCount());

    juce::Array<juce::var> recent;

    {
        const juce::SpinLock::ScopedLockType sl (monitorLock);

        // Newest first, capped for the UI. The device name and the readable text
        // are formatted here, on the message thread, because recordMidi() stores
        // only the raw message (see the header for why).
        const auto device = engine->getLastMidiInputName();

        for (int i = 0; i < kMonitorCapacity && recent.size() < 16; ++i)
        {
            const int index = (monitorWrite - 1 - i + kMonitorCapacity * 2) % kMonitorCapacity;
            const auto& entry = monitor[(size_t) index];

            auto* e = new juce::DynamicObject();
            e->setProperty ("t", entry.timeStamp);
            e->setProperty ("device", device);
            e->setProperty ("text", midiMessageText (entry.message));
            e->setProperty ("mapped", entry.mapped);
            recent.add (juce::var (e));
        }
    }

    o->setProperty ("recent", recent);
    return juce::var (o);
}

void HardwareInputController::setInputEnabled (const juce::String& identifier, bool enabled)
{
    engine->deviceManager.setMidiInputDeviceEnabled (identifier, enabled);
    pushMidiMap();
}

void HardwareInputController::setLedFeedback (bool enabled)
{
    feedback.setEnabled (enabled);
    pushMidiMap();
}

void HardwareInputController::setMidiOutput (const juce::String& identifier)
{
    feedback.setOutput (identifier);
    pushMidiMap();
}

void HardwareInputController::resetMidiMap (const juce::String& preset)
{
    mapper.edit ([&preset] (cs::MidiMapData& m)
    {
        if (preset == "clear")
            m.clearBindings();
        else
            m.resetToDefaults();

        m.sanitize();
    });
    mapper.save();
    refreshFastPath();
    pushMidiMap();
}

void HardwareInputController::beginLearn (const juce::String& what)
{
    mapper.startLearn (what);
}

void HardwareInputController::cancelLearn()
{
    mapper.cancelLearn();
}
