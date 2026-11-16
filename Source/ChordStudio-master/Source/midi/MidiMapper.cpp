#include "MidiMapper.h"

namespace cs
{
    juce::File MidiMapper::file() const
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("ChordStudio")
                   .getChildFile ("midi-map.txt");
    }

    void MidiMapper::load()
    {
        const auto f = file();

        if (f.existsAsFile())
        {
            const auto text = f.loadFileAsString().toStdString();
            edit ([&text] (MidiMapData& d) { d.fromText (text); });
        }
    }

    void MidiMapper::save()
    {
        const auto f = file();
        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::String (data.toText()));
    }

    void MidiMapper::startLearn (const juce::String& target)
    {
        learnTarget = target;
        captured.store (false);
        learning.store (target.isNotEmpty());
    }

    void MidiMapper::cancelLearn()
    {
        learning.store (false);
        captured.store (false);
        learnTarget.clear();
    }

    juce::String MidiMapper::takeLearned()
    {
        if (! captured.load())
            return {};

        // The MIDI thread only ever parked a message here; every mutation of the
        // map, and the file write, happen on this thread.
        const auto message = capturedMessage;
        const auto target = learnTarget;
        captured.store (false);
        learning.store (false);
        learnTarget.clear();

        bool applied = false;
        edit ([&] (MidiMapData& d) { applied = applyLearn (d, target, message); });

        if (! applied)
            return {};

        save();
        return target;
    }

    bool MidiMapper::applyLearn (MidiMapData& data, const juce::String& target, const juce::MidiMessage& message)
    {
        const auto kindString = target.retainCharacters ("abcdefghijklmnopqrstuvwxyz");
        const std::string kind = kindString.toStdString();
        const int index = target.retainCharacters ("0123456789").getIntValue();

        if (message.isNoteOn())
        {
            const int note = message.getNoteNumber();

            if (kind == "pad" && juce::isPositiveAndBelow (index, MidiMapData::kPadCount))
            {
                // Reassigning a note that another control already owns replaces
                // that binding. Leaving both in place made whichever resolved
                // first silently win, with no way to see why.
                data.clearNoteBinding (note, kind, index);
                data.padNotes[index] = note;
                return true;
            }

            if (kind == "function" && juce::isPositiveAndBelow (index, MidiMapData::kFunctionCount))
            {
                data.clearNoteBinding (note, kind, index);
                data.functionNotes[index] = note;
                return true;
            }

            return false;
        }

        if (message.isController())
        {
            const int num = message.getControllerNumber();

            if (kind == "channel")
            {
                data.channelFilter = message.getChannel();
                return true;
            }

            if (num <= 0)
                return false;   // CC 0 is how this map spells "unassigned"

            struct Target { const char* kind; int* values; int count; };

            const Target targets[] = {
                { "fader",     data.faderCc,     MidiMapData::kFaderCount },
                { "knob",      data.knobCc,      MidiMapData::kKnobCount },
                { "switch",    data.switchCc,    MidiMapData::kSwitchCount },
                { "transport", data.transportCc, MidiMapData::kTransportCount },
                { "function",  data.functionCc,  MidiMapData::kFunctionCount },
            };

            for (const auto& t : targets)
                if (kind == t.kind && juce::isPositiveAndBelow (index, t.count))
                {
                    data.clearCcBinding (num, kind, index);
                    t.values[index] = num;
                    return true;
                }
        }

        return false;
    }

    bool MidiMapper::process (const juce::MidiMessage& message)
    {
        const int channel = message.getChannel();

        // MIDI thread: look up in a private copy taken under the lock.
        MidiMapData snapshot;
        {
            const juce::SpinLock::ScopedLockType sl (dataLock);
            snapshot = this->data;
        }

        // MIDI thread: capture and get out. Applying the binding and saving the
        // file both happen in takeLearned(), on the message thread.
        if (learning.load() && (message.isNoteOn() || message.isController()))
        {
            if (! captured.load())
            {
                capturedMessage = message;
                captured.store (true);
            }

            return true;
        }

        if (message.isNoteOn())
        {
            const int idx = snapshot.padIndexForNote (message.getNoteNumber(), channel);

            if (idx >= 0)
            {
                if (onPad)
                    onPad (idx, (float) message.getFloatVelocity());

                return true;
            }

            if (const int fn = snapshot.functionIndexForNote (message.getNoteNumber(), channel); fn >= 0)
            {
                if (onFunction)
                    onFunction (fn);

                return true;
            }

            return false;
        }

        if (message.isNoteOff())
        {
            const int idx = snapshot.padIndexForNote (message.getNoteNumber(), channel);

            if (idx >= 0)
            {
                if (onPadRelease)
                    onPadRelease (idx);

                return true;
            }

            return false;
        }

        if (message.isController())
        {
            const int num = message.getControllerNumber();
            const float value = (float) message.getControllerValue() / 127.0f;
            const bool pressed = message.getControllerValue() >= 64;

            if (const int i = snapshot.faderIndexForCc (num, channel); i >= 0)
            {
                if (onFader)
                    onFader (i, value);

                return true;
            }

            if (const int i = snapshot.knobIndexForCc (num, channel); i >= 0)
            {
                if (onKnob)
                    onKnob (i, value);

                return true;
            }

            if (const int i = snapshot.switchIndexForCc (num, channel); i >= 0)
            {
                if (pressed && onSwitch)
                    onSwitch (i);

                return true;
            }

            if (const int i = snapshot.transportIndexForCc (num, channel); i >= 0)
            {
                if (pressed && onTransport)
                    onTransport (i);

                return true;
            }

            if (const int i = snapshot.functionIndexForCc (num, channel); i >= 0)
            {
                if (pressed && onFunction)
                    onFunction (i);

                return true;
            }
        }

        return false;
    }
}
