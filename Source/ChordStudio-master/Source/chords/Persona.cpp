#include "Persona.h"
#include "util/NumParse.h"

#include <fstream>

namespace cs
{
    namespace
    {
        std::string trimmedField (const std::string& in)
        {
            const auto first = in.find_first_not_of (" \t\r");

            if (first == std::string::npos)
                return {};

            const auto last = in.find_last_not_of (" \t\r");
            return in.substr (first, last - first + 1);
        }

        std::vector<std::string> splitOn (const std::string& line, char separator)
        {
            std::vector<std::string> parts;
            std::string current;

            for (char c : line)
            {
                if (c == separator)
                {
                    parts.push_back (current);
                    current.clear();
                }
                else
                {
                    current += c;
                }
            }

            parts.push_back (current);
            return parts;
        }
    }

    static std::vector<PlayerPersona>& mutablePersonas()
    {
        static std::vector<PlayerPersona> lib = {
            { "counterpoint-pocket", "Counterpoint Pocket Bass", "bass", VoicingStyle::Close,
              0.04, "pocket", "medium", "harmonic counter-melody", "counterpoint" },
            { "pocket-root", "Pocket Root Bass", "bass", VoicingStyle::Close,
              0.02, "pocket", "sparse", "root fifth octave rests", "pocket" },
            { "pedal-preach", "Pedal Point Bass", "bass", VoicingStyle::Close,
              0.0, "pocket", "sparse", "pedal under changing chords", "pedal" },
            { "walk-talk", "Walking Talk Bass", "bass", VoicingStyle::Close,
              0.06, "pocket", "dense", "quarter-note walk", "walk" },
            { "velvet-hammer", "Velvet Hammer Keys", "keys", VoicingStyle::Close,
              0.02, "pocket", "medium", "block anticipations", "" },
            { "smoked-glass", "Smoked Glass Keys", "keys", VoicingStyle::Rootless,
              0.10, "laidback", "medium", "wide spread extensions", "" },
            { "ink-minimal", "Ink Minimal Keys", "keys", VoicingStyle::Rootless,
              0.03, "pocket", "sparse", "shells and space", "" },
            { "dusty-rhodes", "Dusty Rhodes Keys", "keys", VoicingStyle::Close,
              0.10, "laidback", "medium", "four-note planing", "" },
            { "wah-pocket", "Wah Pocket Guitar", "guitar", VoicingStyle::Close,
              0.06, "driving", "dense", "muted shells backbeat", "" },
            { "finger-silk", "Finger Silk Guitar", "guitar", VoicingStyle::Spread,
              0.02, "laidback", "sparse", "arpeggiated extensions", "" },
        };
        return lib;
    }

    const std::vector<PlayerPersona>& personaLibrary()
    {
        return mutablePersonas();
    }

    const PlayerPersona* findPersona (const std::string& id)
    {
        for (const auto& p : personaLibrary())
            if (p.id == id)
                return &p;

        return nullptr;
    }

    int loadPersonasFromCsv (const std::string& path)
    {
        std::ifstream in (path);

        if (! in.is_open())
            return 0;

        int added = 0;
        std::string line;

        while (std::getline (in, line))
        {
            if (line.empty() || line[0] == '#')
                continue;

            const auto fields = splitOn (line, ',');

            if (fields.size() < 8)
                continue;

            PlayerPersona persona;
            persona.id = trimmedField (fields[0]);
            persona.name = trimmedField (fields[1]);
            persona.instrument = trimmedField (fields[2]);

            if (persona.id.empty() || persona.name.empty() || findPersona (persona.id) != nullptr)
                continue;

            if (persona.instrument != "keys" && persona.instrument != "bass"
                && persona.instrument != "guitar")
                continue;

            if (! voicingStyleFromId (trimmedField (fields[3]), persona.voicing))
                continue;

            persona.swing = cs::num::parseDouble (trimmedField (fields[4]));
            persona.feel = trimmedField (fields[5]);
            persona.density = trimmedField (fields[6]);
            persona.note = trimmedField (fields[7]);
            persona.motion = fields.size() >= 9 ? trimmedField (fields[8]) : "pocket";

            if (persona.motion != "pocket" && persona.motion != "pedal"
                && persona.motion != "walk" && persona.motion != "counterpoint")
                persona.motion = "pocket";

            mutablePersonas().push_back (persona);
            ++added;
        }

        return added;
    }
}
