#include "PadPerformIo.h"

#include "chords/Scale.h"
#include "util/SafeParse.h"

namespace cs
{
    namespace
    {
        constexpr juce::int64 kMaxSettingsBytes = 1024 * 1024;

        juce::String noteNameForPc (int pc)
        {
            static const char* names[12] = { "C", "C#", "D", "D#", "E", "F",
                                             "F#", "G", "G#", "A", "A#", "B" };
            return (pc >= 0 && pc < 12) ? juce::String (names[pc]) : juce::String();
        }

        juce::String textOf (const juce::XmlElement& parent, const juce::String& tag,
                             const juce::String& fallback)
        {
            if (auto* e = parent.getChildByName (tag))
            {
                const auto text = e->getAllSubText().trim();
                return text.isEmpty() ? fallback : text;
            }

            return fallback;
        }

        int intOf (const juce::XmlElement& parent, const juce::String& tag, int fallback)
        {
            if (auto* e = parent.getChildByName (tag))
            {
                const auto text = e->getAllSubText().trim();
                return text.isEmpty() ? fallback : text.getIntValue();
            }

            return fallback;
        }

        bool boolOf (const juce::XmlElement& parent, const juce::String& tag, bool fallback)
        {
            if (auto* e = parent.getChildByName (tag))
            {
                const auto text = e->getAllSubText().trim();
                if (text == "1" || text.equalsIgnoreCase ("true"))  return true;
                if (text == "0" || text.equalsIgnoreCase ("false")) return false;
            }

            return fallback;
        }
    }

    bool savePadPerformSettings (const PadPerformSettings& settings,
                                 const juce::File& file,
                                 juce::String& error)
    {
        error.clear();

        juce::XmlElement root ("PadPerformSettings");
        root.setAttribute ("version", 1);

        const auto add = [&root] (const char* tag, const juce::String& value)
        {
            root.createNewChildElement (tag)->addTextElement (value);
        };

        add ("PadPerform.Type", padPerformTypeName (settings.type));
        add ("PadPerform.ScaleType", juce::String (settings.scaleId));
        add ("PadPerform.BaseNote", noteNameForPc (settings.baseNotePc));
        add ("PadPerform.StartOctave", juce::String (settings.startOctave));
        add ("PadPerform.ScaleBasedChord", juce::String (settings.scaleBasedChord));
        add ("PadPerform.ChromaticChord", padChordQualityName (settings.chromaticChord));
        add ("PadPerform.ConstrainToScale", settings.constrainToScale ? "1" : "0");
        add ("PadPerform.BankBehaviour", juce::String (settings.bankBehaviour));
        add ("PadPerform.Velocity", juce::String (settings.velocity));
        add ("PadPerform.ProgressionName", juce::String (settings.progressionName));

        file.getParentDirectory().createDirectory();

        if (! root.writeTo (file))
        {
            error = "Could not write " + file.getFullPathName();
            return false;
        }

        return true;
    }

    bool loadPadPerformSettings (const juce::File& file,
                                 PadPerformSettings& out,
                                 juce::String& error)
    {
        error.clear();

        if (! file.existsAsFile())
        {
            error = "Pad Perform settings file not found";
            return false;
        }

        if (file.getSize() > kMaxSettingsBytes)
        {
            error = "Pad Perform settings file too large";
            return false;
        }

        const auto text = file.loadFileAsString();

        if (safe::xmlDepthExceeds (text, safe::kMaxXmlDepth))
        {
            error = "Not a valid Pad Perform settings file";
            return false;
        }

        auto xml = juce::XmlDocument::parse (text);

        if (xml == nullptr)
        {
            error = "Not a valid Pad Perform settings file";
            return false;
        }

        if (! xml->hasTagName ("PadPerformSettings"))
        {
            error = "Not a Pad Perform settings file";
            return false;
        }

        PadPerformSettings s; // start from defaults, overlay what is present
        s.type = padPerformTypeFromName (
            textOf (*xml, "PadPerform.Type", padPerformTypeName (s.type)).toStdString(), s.type);
        s.scaleId = textOf (*xml, "PadPerform.ScaleType", {}).toStdString();

        const auto baseNote = textOf (*xml, "PadPerform.BaseNote", {});
        s.baseNotePc = baseNote.isEmpty() ? -1
                                          : noteNameToPitchClass (baseNote.toStdString());

        s.startOctave = juce::jlimit (-2, 2, intOf (*xml, "PadPerform.StartOctave", s.startOctave));
        s.scaleBasedChord = juce::jlimit (0, 2, intOf (*xml, "PadPerform.ScaleBasedChord", s.scaleBasedChord));
        s.chromaticChord = padChordQualityFromName (
            textOf (*xml, "PadPerform.ChromaticChord", padChordQualityName (s.chromaticChord)).toStdString(),
            s.chromaticChord);
        s.constrainToScale = boolOf (*xml, "PadPerform.ConstrainToScale", s.constrainToScale);
        s.bankBehaviour = juce::jlimit (0, 1, intOf (*xml, "PadPerform.BankBehaviour", s.bankBehaviour));
        s.velocity = juce::jlimit (1, 127, intOf (*xml, "PadPerform.Velocity", s.velocity));
        s.progressionName = textOf (*xml, "PadPerform.ProgressionName", {}).toStdString();

        out = s;
        return true;
    }
}
