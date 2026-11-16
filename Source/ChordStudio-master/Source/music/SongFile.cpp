#include "SongFile.h"
#include "chords/SongForm.h"

namespace cs
{
    namespace
    {
        constexpr int kMaxSections = 64;
        constexpr int kMaxChordsPerSection = 512;
        constexpr int kMaxVoicingNotes = 12;

        juce::String weightsToString (const std::vector<std::pair<std::string, double>>& weights)
        {
            juce::StringArray parts;

            for (const auto& w : weights)
                parts.add (juce::String (w.first) + ":" + juce::String (w.second, 6));

            return parts.joinIntoString (";");
        }

        std::vector<std::pair<std::string, double>> weightsFromString (const juce::String& text)
        {
            std::vector<std::pair<std::string, double>> out;
            juce::StringArray parts;
            parts.addTokens (text.substring (0, 4096), ";", {});

            for (const auto& part : parts)
            {
                const auto id = part.upToFirstOccurrenceOf (":", false, false).trim();
                const auto w = part.fromFirstOccurrenceOf (":", false, false).getDoubleValue();

                if (id.isNotEmpty() && w >= 0.0 && w <= 1000.0 && out.size() < 32)
                    out.emplace_back (id.toStdString(), w);
            }

            return out;
        }

        juce::String listToString (const std::vector<std::string>& items)
        {
            juce::StringArray parts;

            for (const auto& i : items)
                parts.add (juce::String (i));

            return parts.joinIntoString ("|");
        }

        std::vector<std::string> listFromString (const juce::String& text)
        {
            std::vector<std::string> out;
            juce::StringArray parts;
            parts.addTokens (text.substring (0, 4096), "|", {});

            for (const auto& p : parts)
                if (p.isNotEmpty() && out.size() < 64)
                    out.push_back (p.toStdString());

            return out;
        }

        juce::String notesToString (const std::vector<int>& notes)
        {
            juce::StringArray parts;

            for (int n : notes)
                parts.add (juce::String (n));

            return parts.joinIntoString (" ");
        }

        std::vector<int> notesFromString (const juce::String& text)
        {
            std::vector<int> out;
            juce::StringArray parts;
            parts.addTokens (text.substring (0, 256), " ", {});

            for (const auto& p : parts)
                if (p.isNotEmpty() && (int) out.size() < kMaxVoicingNotes)
                    out.push_back (juce::jlimit (0, 127, p.getIntValue()));

            std::sort (out.begin(), out.end());
            return out;
        }

        SectionRole roleFromName (const juce::String& name)
        {
            for (int r = 0; r <= (int) SectionRole::Interlude; ++r)
                if (name == roleName ((SectionRole) r))
                    return (SectionRole) r;

            return SectionRole::Verse;
        }
    }

    std::unique_ptr<juce::XmlElement> songToXml (const SongState& song)
    {
        auto xml = std::make_unique<juce::XmlElement> ("song");
        xml->setAttribute ("version", 1);

        const auto& s = song.settings;
        auto* settings = xml->createNewChildElement ("settings");
        settings->setAttribute ("keyPc", s.keyPc);
        settings->setAttribute ("scale", juce::String (s.scale));
        settings->setAttribute ("styleId", juce::String (s.styleId));
        settings->setAttribute ("writerId", juce::String (s.writerId));
        settings->setAttribute ("styleBlend", weightsToString (s.styleBlend));
        settings->setAttribute ("writerBlend", weightsToString (s.writerBlend));
        settings->setAttribute ("voicingBlend", weightsToString (s.voicingBlend));
        settings->setAttribute ("archetypeId", juce::String (s.archetypeId));
        settings->setAttribute ("keysPersonaId", juce::String (s.keysPersonaId));
        settings->setAttribute ("bassPersonaId", juce::String (s.bassPersonaId));
        settings->setAttribute ("guitarPersonaId", juce::String (s.guitarPersonaId));
        settings->setAttribute ("exclude", listToString (s.excludePatterns));
        settings->setAttribute ("complexity", s.complexity);
        settings->setAttribute ("reharm", s.reharmStrategy);
        settings->setAttribute ("sections", s.sections);
        settings->setAttribute ("barsPerSection", s.barsPerSection);
        settings->setAttribute ("tempo", s.tempo);
        settings->setAttribute ("seed", (int) s.seed);

        {
            juce::StringArray parts;

            for (const auto& r : s.reharmByRole)
                parts.add (juce::String (r.first) + ":" + juce::String (r.second));

            settings->setAttribute ("reharmByRole", parts.joinIntoString (";"));
        }

        auto* sections = xml->createNewChildElement ("sections");

        for (const auto& section : song.composition.sections)
        {
            auto* sx = sections->createNewChildElement ("section");
            const auto& d = section.def;
            sx->setAttribute ("id", juce::String (d.id));
            sx->setAttribute ("name", juce::String (d.name));
            sx->setAttribute ("styleId", juce::String (d.styleId));
            sx->setAttribute ("role", juce::String (roleName (d.role)));
            sx->setAttribute ("lengthBars", d.lengthBars);
            sx->setAttribute ("beatsPerBar", d.beatsPerBar);
            sx->setAttribute ("chordsPerBar", d.chordsPerBar);
            sx->setAttribute ("complexity", d.complexity);
            sx->setAttribute ("keyShift", d.keyShift);

            for (const auto& c : section.chords)
            {
                auto* cx = sx->createNewChildElement ("chord");
                cx->setAttribute ("bar", c.bar);
                cx->setAttribute ("beat", c.beat);
                cx->setAttribute ("roman", juce::String (c.roman));
                cx->setAttribute ("root", c.chord.rootPc);
                cx->setAttribute ("spec", juce::String (c.chord.spec));
                cx->setAttribute ("slash", c.chord.slashBassPc);
                cx->setAttribute ("voicing", notesToString (c.voicing.notes));
                cx->setAttribute ("voicingStyle", juce::String (voicingStyleId (c.voicing.style)));
                cx->setAttribute ("bass", c.bass.midi);
                cx->setAttribute ("pickup", c.bass.pickup);
                cx->setAttribute ("pickupRole", (int) c.bass.pickupRole);
            }
        }

        auto* arrangement = xml->createNewChildElement ("arrangement");

        for (int r = 0; r < kRoleCount; ++r)
        {
            const auto& role = song.arrangement.roles[r];
            auto* rx = arrangement->createNewChildElement ("role");
            rx->setAttribute ("index", r);
            rx->setAttribute ("enabled", role.enabled);
            rx->setAttribute ("gain", (double) role.gain);
            rx->setAttribute ("pan", (double) role.pan);
            rx->setAttribute ("octave", role.octave);
            rx->setAttribute ("mode", role.mode);
            rx->setAttribute ("rate", role.rate);
            rx->setAttribute ("strumMs", (double) role.strumMs);
            rx->setAttribute ("gatePct", (double) role.gatePct);
        }

        auto* groove = xml->createNewChildElement ("groove");
        groove->setAttribute ("density", (double) song.groove.density);
        groove->setAttribute ("sustain", (double) song.groove.sustain);
        groove->setAttribute ("strum", (double) song.groove.strum);
        groove->setAttribute ("swing", (double) song.groove.swing);
        groove->setAttribute ("humanize", (double) song.groove.humanize);

        return xml;
    }

    bool songFromXml (const juce::XmlElement& xml, SongState& out, juce::String& error)
    {
        if (! xml.hasTagName ("song"))
        {
            error = "Not a song element";
            return false;
        }

        if (xml.getIntAttribute ("version", 1) > 1)
        {
            error = "Song was saved by a newer version";
            return false;
        }

        SongState song;
        auto& s = song.settings;

        if (const auto* settings = xml.getChildByName ("settings"))
        {
            const auto str = [settings] (const char* key, const std::string& fallback)
            {
                return settings->hasAttribute (key) ? settings->getStringAttribute (key).substring (0, 256).toStdString()
                                                    : fallback;
            };

            s.keyPc = juce::jlimit (0, 11, settings->getIntAttribute ("keyPc", s.keyPc));
            s.scale = str ("scale", s.scale);
            s.styleId = str ("styleId", s.styleId);
            s.writerId = str ("writerId", s.writerId);
            s.styleBlend = weightsFromString (settings->getStringAttribute ("styleBlend"));
            s.writerBlend = weightsFromString (settings->getStringAttribute ("writerBlend"));
            s.voicingBlend = weightsFromString (settings->getStringAttribute ("voicingBlend"));
            s.archetypeId = str ("archetypeId", s.archetypeId);
            s.keysPersonaId = str ("keysPersonaId", s.keysPersonaId);
            s.bassPersonaId = str ("bassPersonaId", s.bassPersonaId);
            s.guitarPersonaId = str ("guitarPersonaId", s.guitarPersonaId);
            s.excludePatterns = listFromString (settings->getStringAttribute ("exclude"));
            s.complexity = juce::jlimit (1, 3, settings->getIntAttribute ("complexity", s.complexity));
            s.reharmStrategy = juce::jlimit (0, 11, settings->getIntAttribute ("reharm", s.reharmStrategy));
            s.sections = juce::jlimit (0, 12, settings->getIntAttribute ("sections", s.sections));
            s.barsPerSection = juce::jlimit (0, 64, settings->getIntAttribute ("barsPerSection", s.barsPerSection));
            s.tempo = juce::jlimit (30.0, 300.0, settings->getDoubleAttribute ("tempo", s.tempo));
            s.seed = (unsigned int) juce::jmax (0, settings->getIntAttribute ("seed", 0));

            juce::StringArray parts;
            parts.addTokens (settings->getStringAttribute ("reharmByRole").substring (0, 1024), ";", {});

            for (const auto& p : parts)
            {
                const auto role = p.upToFirstOccurrenceOf (":", false, false).trim();

                if (role.isNotEmpty() && s.reharmByRole.size() < 16)
                    s.reharmByRole.emplace_back (role.toStdString(),
                                                 juce::jlimit (0, 11, p.fromFirstOccurrenceOf (":", false, false).getIntValue()));
            }
        }

        if (const auto* sections = xml.getChildByName ("sections"))
        {
            for (const auto* sx : sections->getChildWithTagNameIterator ("section"))
            {
                if ((int) song.composition.sections.size() >= kMaxSections)
                    break;

                GeneratedSection section;
                auto& d = section.def;
                d.id = sx->getStringAttribute ("id").substring (0, 64).toStdString();
                d.name = sx->getStringAttribute ("name").substring (0, 64).toStdString();
                d.styleId = sx->getStringAttribute ("styleId").substring (0, 64).toStdString();
                d.role = roleFromName (sx->getStringAttribute ("role"));
                d.lengthBars = juce::jlimit (1, 256, sx->getIntAttribute ("lengthBars", d.lengthBars));
                d.beatsPerBar = juce::jlimit (1, 16, sx->getIntAttribute ("beatsPerBar", d.beatsPerBar));
                d.chordsPerBar = juce::jlimit (0.0625, 8.0, sx->getDoubleAttribute ("chordsPerBar", d.chordsPerBar));
                d.complexity = juce::jlimit (1, 3, sx->getIntAttribute ("complexity", d.complexity));
                d.keyShift = juce::jlimit (-11, 11, sx->getIntAttribute ("keyShift", d.keyShift));

                for (const auto* cx : sx->getChildWithTagNameIterator ("chord"))
                {
                    if ((int) section.chords.size() >= kMaxChordsPerSection)
                        break;

                    GeneratedChord c;
                    c.bar = juce::jlimit (1, d.lengthBars, cx->getIntAttribute ("bar", 1));
                    c.beat = juce::jlimit (1, d.beatsPerBar, cx->getIntAttribute ("beat", 1));
                    c.roman = cx->getStringAttribute ("roman").substring (0, 32).toStdString();
                    c.chord.rootPc = juce::jlimit (0, 11, cx->getIntAttribute ("root", 0));
                    c.chord.spec = cx->getStringAttribute ("spec").substring (0, 32).toStdString();

                    const int slash = cx->getIntAttribute ("slash", -1);
                    c.chord.slashBassPc = slash >= 0 && slash < 12 ? slash : -1;

                    std::vector<int> probe;

                    if (! chordQualityIntervals (c.chord.spec, probe))
                        c.chord.spec = "";   // unknown quality: fall back to the triad, visibly in the symbol

                    c.voicing.notes = notesFromString (cx->getStringAttribute ("voicing"));
                    c.voicing.rootPc = c.chord.rootPc;
                    voicingStyleFromId (cx->getStringAttribute ("voicingStyle").toStdString(), c.voicing.style);
                    c.voicing.bassNote = c.voicing.notes.empty() ? 60 : c.voicing.notes.front();
                    c.bass.midi = juce::jlimit (0, 127, cx->getIntAttribute ("bass", 36));

                    const int pickup = cx->getIntAttribute ("pickup", -1);
                    c.bass.pickup = pickup >= 0 && pickup < 128 ? pickup : -1;
                    c.bass.pickupRole = (BassNote::Role) juce::jlimit (0, 3, cx->getIntAttribute ("pickupRole", 3));

                    if (c.voicing.notes.empty())
                        continue;

                    section.chords.push_back (c);
                    song.composition.flat.push_back (c);
                }

                song.composition.sections.push_back (std::move (section));
            }
        }

        if (song.composition.sections.empty() || song.composition.flat.empty())
        {
            error = "Song has no chords";
            return false;
        }

        song.composition.settings = song.settings;

        if (const auto* arrangement = xml.getChildByName ("arrangement"))
        {
            for (const auto* rx : arrangement->getChildWithTagNameIterator ("role"))
            {
                const int r = rx->getIntAttribute ("index", -1);

                if (r < 0 || r >= kRoleCount)
                    continue;

                auto& role = song.arrangement.roles[r];
                role.enabled = rx->getBoolAttribute ("enabled", role.enabled);
                role.gain = (float) juce::jlimit (0.0, 4.0, rx->getDoubleAttribute ("gain", role.gain));
                role.pan = (float) juce::jlimit (0.0, 1.0, rx->getDoubleAttribute ("pan", role.pan));
                role.octave = juce::jlimit (-2, 2, rx->getIntAttribute ("octave", role.octave));
                role.mode = juce::jlimit (0, 15, rx->getIntAttribute ("mode", role.mode));
                role.rate = juce::jlimit (1, 16, rx->getIntAttribute ("rate", role.rate));
                role.strumMs = (float) juce::jlimit (0.0, 500.0, rx->getDoubleAttribute ("strumMs", role.strumMs));
                role.gatePct = (float) juce::jlimit (5.0, 400.0, rx->getDoubleAttribute ("gatePct", role.gatePct));
            }
        }

        if (const auto* groove = xml.getChildByName ("groove"))
        {
            song.groove.density = (float) juce::jlimit (0.0, 1.0, groove->getDoubleAttribute ("density", song.groove.density));
            song.groove.sustain = (float) juce::jlimit (0.0, 1.0, groove->getDoubleAttribute ("sustain", song.groove.sustain));
            song.groove.strum = (float) juce::jlimit (0.0, 1.0, groove->getDoubleAttribute ("strum", song.groove.strum));
            song.groove.swing = (float) juce::jlimit (-1.0, 1.0, groove->getDoubleAttribute ("swing", song.groove.swing));
            song.groove.humanize = (float) juce::jlimit (0.0, 1.0, groove->getDoubleAttribute ("humanize", song.groove.humanize));
        }

        out = std::move (song);
        return true;
    }
}
