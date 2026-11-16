#include "Archetype.h"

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

    static std::vector<Archetype>& mutableArchetypes()
    {
        static std::vector<Archetype> lib = {
            { "kin-turnaround", "Kin Turnaround",
              { "I", "iii", "vi", "ii", "V" }, { "V9sus4", "V9" }, "groove" },
            { "storm-loop", "Storm Loop",
              { "Imaj9", "vi9", "ii9", "V13" }, { "bVII13", "IVmaj9" }, "ballad" },
            { "world-loop", "World Loop",
              { "vi9", "bII7", "vi9", "ii9", "iv9" }, { "ii9", "iv9" }, "groove" },
            { "mystic-slide", "Mystic Slide",
              { "I", "bVII", "IV", "bIII" }, { "I", "bII7" }, "groove" },
            { "vamp-nocturne", "Nocturne Vamp",
              { "vi9", "ii9" }, {}, "ballad" },
            { "chase-vamp", "Chase Vamp",
              { "i", "bVII", "bVI", "V" }, { "iv", "V" }, "chase" },
            { "mack-theme", "Mack Theme",
              { "Imaj9", "vi9", "ii9", "V13" }, { "ii7", "V7" }, "groove" },
            { "canon-descent", "Descending Canon",
              { "I", "V", "vi", "iii", "IV", "I", "IV", "V" }, { "V7", "I" }, "ballad" },
            { "axis-loop", "Four-Chord Axis",
              { "I", "V", "vi", "IV" }, { "V7", "I" }, "groove" },
        };
        return lib;
    }

    const std::vector<Archetype>& archetypeLibrary()
    {
        return mutableArchetypes();
    }

    const Archetype* findArchetype (const std::string& id)
    {
        for (const auto& a : archetypeLibrary())
            if (a.id == id)
                return &a;

        return nullptr;
    }

    int loadArchetypesFromCsv (const std::string& path)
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

            if (fields.size() < 5)
                continue;

            Archetype arch;
            arch.id = trimmedField (fields[0]);
            arch.name = trimmedField (fields[1]);

            if (arch.id.empty() || arch.name.empty() || findArchetype (arch.id) != nullptr)
                continue;

            for (const auto& r : splitOn (trimmedField (fields[2]), ';'))
            {
                const auto roman = trimmedField (r);

                if (! roman.empty())
                    arch.romans.push_back (roman);
            }

            if (arch.romans.empty())
                continue;

            const auto turn = trimmedField (fields[3]);

            if (turn != "-" && ! turn.empty())
                for (const auto& r : splitOn (turn, '-'))
                {
                    const auto roman = trimmedField (r);

                    if (! roman.empty())
                        arch.turnaround.push_back (roman);
                }

            arch.feel = trimmedField (fields[4]);

            mutableArchetypes().push_back (arch);
            ++added;
        }

        return added;
    }
}
