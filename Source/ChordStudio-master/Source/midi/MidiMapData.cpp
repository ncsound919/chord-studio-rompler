#include "MidiMapData.h"

#include <cstdlib>
#include <sstream>
#include <string>

namespace cs
{
    MidiMapData::MidiMapData()
    {
        resetToDefaults();
    }

    void MidiMapData::resetToDefaults()
    {
        channelFilter = 0;
        velocityCurve = 1;

        for (int i = 0; i < kPadCount; ++i)
            padNotes[i] = 36 + i;

        for (int i = 0; i < kFaderCount; ++i)
            faderCc[i] = i < 4 ? 20 + i : 28 + (i - 4);

        knobCc[0] = 3;
        knobCc[1] = 9;
        knobCc[2] = 14;
        knobCc[3] = 15;

        switchCc[0] = 36;
        switchCc[1] = 37;
        switchCc[2] = 38;
        switchCc[3] = 39;

        transportCc[0] = 118;   // play
        transportCc[1] = 117;   // stop
        transportCc[2] = 119;   // record

        for (int i = 0; i < kFunctionCount; ++i)
        {
            functionCc[i] = 0;
            functionNotes[i] = -1;
        }

        // Defaults taken from MPC 2.10's own control map (.mcn):
        //   Half Level -> CC 59 (MPC's full/half velocity toggle)
        // Note Repeat / 16 Levels / Pad Mute are hardware-internal on MPC
        // devices, so they stay unassigned here and are learned from the MPD226.
        //
        // Erase was previously defaulted to CC 21, which is fader 2 in this
        // unit's own layout. process() matches faders before functions, so that
        // binding could never fire -- it only made fader 2 ambiguous. It is left
        // unassigned and learned like the other performance buttons.
        functionCc[1] = 59;
    }

    void MidiMapData::clearBindings()
    {
        channelFilter = 0;
        velocityCurve = 1;

        for (auto& n : padNotes)      n = -1;
        for (auto& n : functionNotes) n = -1;
        for (auto& c : faderCc)       c = 0;
        for (auto& c : knobCc)        c = 0;
        for (auto& c : switchCc)      c = 0;
        for (auto& c : transportCc)   c = 0;
        for (auto& c : functionCc)    c = 0;
    }

    namespace
    {
        constexpr int kMaxChannel = 16;

        // -1 means "unassigned" for notes; any other out-of-range value would
        // never match a real message anyway, so it is normalised to that.
        int sanitizeNote (int note)
        {
            return note >= 0 && note <= 127 ? note : -1;
        }

        // 0 means "unassigned" for CCs (see functionIndexForCc, which rejects
        // CC 0 outright rather than letting it match every empty slot).
        int sanitizeCc (int cc)
        {
            return cc >= 0 && cc <= 127 ? cc : 0;
        }
    }

    void MidiMapData::sanitize()
    {
        channelFilter = channelFilter >= 0 && channelFilter <= kMaxChannel ? channelFilter : 0;
        velocityCurve = velocityCurve >= 0 && velocityCurve <= 2 ? velocityCurve : 1;

        for (auto& n : padNotes)      n = sanitizeNote (n);
        for (auto& n : functionNotes) n = sanitizeNote (n);
        for (auto& c : faderCc)       c = sanitizeCc (c);
        for (auto& c : knobCc)        c = sanitizeCc (c);
        for (auto& c : switchCc)      c = sanitizeCc (c);
        for (auto& c : transportCc)   c = sanitizeCc (c);
        for (auto& c : functionCc)    c = sanitizeCc (c);
    }

    int MidiMapData::clearNoteBinding (int note, const std::string& exceptKind, int exceptIndex)
    {
        if (note < 0)
            return 0;

        int cleared = 0;

        for (int i = 0; i < kPadCount; ++i)
            if (padNotes[i] == note && ! (exceptKind == "pad" && exceptIndex == i))
            {
                padNotes[i] = -1;
                ++cleared;
            }

        for (int i = 0; i < kFunctionCount; ++i)
            if (functionNotes[i] == note && ! (exceptKind == "function" && exceptIndex == i))
            {
                functionNotes[i] = -1;
                ++cleared;
            }

        return cleared;
    }

    int MidiMapData::clearCcBinding (int cc, const std::string& exceptKind, int exceptIndex)
    {
        if (cc <= 0)
            return 0;

        int cleared = 0;

        const auto clearIn = [&] (int* values, int count, const char* kind)
        {
            for (int i = 0; i < count; ++i)
                if (values[i] == cc && ! (exceptKind == kind && exceptIndex == i))
                {
                    values[i] = 0;
                    ++cleared;
                }
        };

        clearIn (faderCc, kFaderCount, "fader");
        clearIn (knobCc, kKnobCount, "knob");
        clearIn (switchCc, kSwitchCount, "switch");
        clearIn (transportCc, kTransportCount, "transport");
        clearIn (functionCc, kFunctionCount, "function");
        return cleared;
    }

    std::string MidiMapData::noteBindingName (int note) const
    {
        if (note < 0)
            return {};

        for (int i = 0; i < kPadCount; ++i)
            if (padNotes[i] == note)
                return "pad" + std::to_string (i);

        for (int i = 0; i < kFunctionCount; ++i)
            if (functionNotes[i] == note)
                return "function" + std::to_string (i);

        return {};
    }

    std::string MidiMapData::ccBindingName (int cc) const
    {
        if (cc <= 0)
            return {};

        // Same order process() resolves in, so this names the control that
        // would actually respond.
        for (int i = 0; i < kFaderCount; ++i)
            if (faderCc[i] == cc) return "fader" + std::to_string (i);

        for (int i = 0; i < kKnobCount; ++i)
            if (knobCc[i] == cc) return "knob" + std::to_string (i);

        for (int i = 0; i < kSwitchCount; ++i)
            if (switchCc[i] == cc) return "switch" + std::to_string (i);

        for (int i = 0; i < kTransportCount; ++i)
            if (transportCc[i] == cc) return "transport" + std::to_string (i);

        for (int i = 0; i < kFunctionCount; ++i)
            if (functionCc[i] == cc) return "function" + std::to_string (i);

        return {};
    }

    bool MidiMapData::channelMatches (int channel) const
    {
        return channelFilter == 0 || channel == channelFilter;
    }

    int MidiMapData::padIndexForNote (int note, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kPadCount; ++i)
            if (padNotes[i] == note)
                return i;

        return -1;
    }

    int MidiMapData::faderIndexForCc (int cc, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kFaderCount; ++i)
            if (faderCc[i] == cc)
                return i;

        return -1;
    }

    int MidiMapData::knobIndexForCc (int cc, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kKnobCount; ++i)
            if (knobCc[i] == cc)
                return i;

        return -1;
    }

    int MidiMapData::switchIndexForCc (int cc, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kSwitchCount; ++i)
            if (switchCc[i] == cc)
                return i;

        return -1;
    }

    int MidiMapData::transportIndexForCc (int cc, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kTransportCount; ++i)
            if (transportCc[i] == cc)
                return i;

        return -1;
    }

    int MidiMapData::functionIndexForCc (int cc, int channel) const
    {
        if (! channelMatches (channel) || cc == 0)
            return -1;

        for (int i = 0; i < kFunctionCount; ++i)
            if (functionCc[i] == cc)
                return i;

        return -1;
    }

    int MidiMapData::functionIndexForNote (int note, int channel) const
    {
        if (! channelMatches (channel))
            return -1;

        for (int i = 0; i < kFunctionCount; ++i)
            if (functionNotes[i] == note)
                return i;

        return -1;
    }

    namespace
    {
        void appendCsv (std::ostringstream& out, const char* key, const int* values, int count)
        {
            out << key << '=';

            for (int i = 0; i < count; ++i)
                out << (i == 0 ? "" : ",") << values[i];

            out << '\n';
        }

        void parseCsv (const std::string& value, int* out, int count)
        {
            std::stringstream ss (value);
            std::string token;
            int i = 0;

            while (i < count && std::getline (ss, token, ','))
                out[i++] = std::atoi (token.c_str());
        }
    }

    std::string MidiMapData::toText() const
    {
        std::ostringstream out;
        out << "version=1\n";
        out << "channel=" << channelFilter << '\n';
        out << "velocity=" << velocityCurve << '\n';
        appendCsv (out, "pad", padNotes, kPadCount);
        appendCsv (out, "fader", faderCc, kFaderCount);
        appendCsv (out, "knob", knobCc, kKnobCount);
        appendCsv (out, "switch", switchCc, kSwitchCount);
        appendCsv (out, "transport", transportCc, kTransportCount);
        appendCsv (out, "function", functionCc, kFunctionCount);
        appendCsv (out, "functionnote", functionNotes, kFunctionCount);
        return out.str();
    }

    bool MidiMapData::fromText (const std::string& text)
    {
        std::stringstream ss (text);
        std::string line;

        while (std::getline (ss, line))
        {
            if (line.empty() || line[0] == '#')
                continue;

            const auto eq = line.find ('=');

            if (eq == std::string::npos)
                continue;

            const std::string key = line.substr (0, eq);
            const std::string value = line.substr (eq + 1);

            if (key == "channel")         channelFilter = std::atoi (value.c_str());
            else if (key == "velocity")   velocityCurve = std::atoi (value.c_str());
            else if (key == "pad")        parseCsv (value, padNotes, kPadCount);
            else if (key == "fader")      parseCsv (value, faderCc, kFaderCount);
            else if (key == "knob")       parseCsv (value, knobCc, kKnobCount);
            else if (key == "switch")     parseCsv (value, switchCc, kSwitchCount);
            else if (key == "transport")  parseCsv (value, transportCc, kTransportCount);
            else if (key == "function")   parseCsv (value, functionCc, kFunctionCount);
            else if (key == "functionnote") parseCsv (value, functionNotes, kFunctionCount);
        }

        sanitize();
        return true;
    }
}
