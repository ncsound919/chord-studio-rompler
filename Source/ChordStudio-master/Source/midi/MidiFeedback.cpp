#include "MidiFeedback.h"

namespace cs
{
    MidiFeedback::MidiFeedback()
    {
        offTimer.owner = this;
    }

    juce::Array<juce::MidiDeviceInfo> MidiFeedback::outputs()
    {
        return juce::MidiOutput::getAvailableDevices();
    }

    void MidiFeedback::setEnabled (bool shouldEnable)
    {
        enabled = shouldEnable;

        if (! enabled)
            allOff();
    }

    void MidiFeedback::setOutput (const juce::String& identifier)
    {
        allOff();
        out.reset();
        currentIdentifier.clear();

        if (identifier.isNotEmpty())
            if (auto device = juce::MidiOutput::openDevice (identifier))
            {
                out = std::move (device);
                currentIdentifier = identifier;
            }
    }

    void MidiFeedback::send (bool on, int note, int velocity)
    {
        if (out == nullptr || note < 0 || note > 127)
            return;

        const auto message = on
                                 ? juce::MidiMessage::noteOn (channel, note, (juce::uint8) juce::jlimit (1, 127, velocity))
                                 : juce::MidiMessage::noteOff (channel, note);

        out->sendMessageNow (message);
    }

    void MidiFeedback::flash (int note, int onVelocity, int offMs)
    {
        if (! enabled || out == nullptr || note < 0 || note > 127)
            return;

        send (true, note, onVelocity);
        pending.emplace_back (note, (juce::uint32) (juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmax (10, offMs)));

        if (! offTimer.isTimerRunning())
            offTimer.startTimer (30);
    }

    void MidiFeedback::allOff()
    {
        if (out != nullptr)
            for (const auto& p : pending)
                send (false, p.first, 0);

        pending.clear();
        offTimer.stopTimer();
    }

    void MidiFeedback::tickOffs()
    {
        const auto now = (juce::uint32) juce::Time::getMillisecondCounter();

        for (auto it = pending.begin(); it != pending.end();)
        {
            if (it->second <= now)
            {
                send (false, it->first, 0);
                it = pending.erase (it);
            }
            else
            {
                ++it;
            }
        }

        if (pending.empty())
            offTimer.stopTimer();
    }
}
