#include "Scale.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace cs
{
    // Interval sets are mathematical facts, not copyrightable. The built-in
    // library covers the Western modal/jazz vocabulary plus common world scales.
    // Drop additional scales in via loadScalesFromCsv().
    static std::vector<ScaleDef>& mutableLibrary()
    {
        static std::vector<ScaleDef> lib = {
            // Major modes
            { "major",              "Major (Ionian)",        { 0, 2, 4, 5, 7, 9, 11 } },
            { "dorian",             "Dorian",                { 0, 2, 3, 5, 7, 9, 10 } },
            { "phrygian",           "Phrygian",              { 0, 1, 3, 5, 7, 8, 10 } },
            { "lydian",             "Lydian",                { 0, 2, 4, 6, 7, 9, 11 } },
            { "mixolydian",         "Mixolydian",            { 0, 2, 4, 5, 7, 9, 10 } },
            { "minor",              "Natural Minor (Aeolian)", { 0, 2, 3, 5, 7, 8, 10 } },
            { "locrian",            "Locrian",               { 0, 1, 3, 5, 6, 8, 10 } },

            // Melodic minor modes
            { "melodicMinor",       "Melodic Minor",         { 0, 2, 3, 5, 7, 9, 11 } },
            { "dorianB2",           "Dorian b2",             { 0, 1, 3, 5, 7, 9, 10 } },
            { "lydianAugmented",    "Lydian Augmented",      { 0, 2, 4, 6, 8, 9, 11 } },
            { "lydianDominant",     "Lydian Dominant",       { 0, 2, 4, 6, 7, 9, 10 } },
            { "mixolydianB6",       "Mixolydian b6",         { 0, 2, 4, 5, 7, 8, 10 } },
            { "locrianNat2",        "Locrian Natural 2",     { 0, 2, 3, 5, 6, 8, 10 } },
            { "altered",            "Altered / Super Locrian", { 0, 1, 3, 4, 6, 8, 10 } },

            // Harmonic minor modes
            { "harmonicMinor",      "Harmonic Minor",        { 0, 2, 3, 5, 7, 8, 11 } },
            { "locrianNat6",        "Locrian Natural 6",     { 0, 1, 3, 5, 6, 9, 10 } },
            { "ionianAug",          "Ionian Augmented",      { 0, 2, 4, 5, 8, 9, 11 } },
            { "dorianSharp4",       "Dorian #4",             { 0, 2, 3, 6, 7, 9, 10 } },
            { "phrygianDominant",   "Phrygian Dominant",     { 0, 1, 4, 5, 7, 8, 10 } },
            { "lydianSharp2",       "Lydian #2",             { 0, 1, 4, 6, 7, 9, 11 } },
            { "ultralocrian",       "Ultralocrian",          { 0, 1, 3, 4, 6, 8, 9 } },

            // Harmonic major modes
            { "harmonicMajor",      "Harmonic Major",        { 0, 2, 4, 5, 7, 8, 11 } },
            { "dorianB5",           "Dorian b5",             { 0, 2, 3, 5, 6, 9, 10 } },
            { "phrygianB4",         "Phrygian b4",           { 0, 1, 4, 5, 7, 8, 10 } },
            { "lydianB3",           "Lydian b3",             { 0, 2, 3, 6, 7, 9, 11 } },
            { "mixolydianB2",       "Mixolydian b2",         { 0, 1, 4, 5, 7, 9, 10 } },
            { "lydianAug2",         "Lydian Augmented #2",   { 0, 3, 4, 6, 8, 9, 11 } },

            // Symmetric
            { "wholeTone",          "Whole Tone",            { 0, 2, 4, 6, 8, 10 } },
            { "dimWholeHalf",       "Diminished (Whole-Half)", { 0, 2, 3, 5, 6, 8, 9, 11 } },
            { "dimHalfWhole",       "Diminished (Half-Whole)", { 0, 1, 3, 4, 6, 7, 9, 10 } },
            { "augmented",          "Augmented",             { 0, 3, 4, 7, 8, 11 } },
            { "chromatic",          "Chromatic",             { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },

            // Pentatonic / blues
            { "majorPentatonic",    "Major Pentatonic",      { 0, 2, 4, 7, 9 } },
            { "minorPentatonic",    "Minor Pentatonic",      { 0, 3, 5, 7, 10 } },
            { "hirajoshi",          "Hirajoshi",             { 0, 2, 3, 7, 8 } },
            { "inSen",              "In Sen",                { 0, 1, 5, 7, 10 } },
            { "iwato",              "Iwato",                 { 0, 1, 5, 6, 10 } },
            { "yo",                 "Yo",                    { 0, 2, 5, 7, 9 } },
            { "kumoi",              "Kumoi",                 { 0, 2, 3, 7, 9 } },
            { "egyptian",           "Egyptian",              { 0, 2, 5, 7, 10 } },
            { "minorBlues",         "Minor Blues",           { 0, 3, 5, 6, 7, 10 } },
            { "majorBlues",         "Major Blues",           { 0, 2, 3, 4, 7, 9 } },

            // Bebop
            { "bebopDominant",      "Bebop Dominant",        { 0, 2, 4, 5, 7, 9, 10, 11 } },
            { "bebopMajor",         "Bebop Major",           { 0, 2, 4, 5, 7, 8, 9, 11 } },
            { "bebopDorian",        "Bebop Dorian",          { 0, 2, 3, 4, 5, 7, 9, 10 } },
            { "bebopMinor",         "Bebop Minor",           { 0, 2, 3, 5, 7, 8, 10, 11 } },

            // Exotic / traditional
            { "doubleHarmonic",     "Double Harmonic",       { 0, 1, 4, 5, 7, 8, 11 } },
            { "hungarianMinor",     "Hungarian Minor",       { 0, 2, 3, 6, 7, 8, 11 } },
            { "romanianMinor",      "Romanian Minor",        { 0, 2, 3, 6, 7, 9, 10 } },
            { "neapolitanMinor",    "Neapolitan Minor",      { 0, 1, 3, 5, 7, 8, 11 } },
            { "neapolitanMajor",    "Neapolitan Major",      { 0, 1, 3, 5, 7, 9, 11 } },
            { "enigmatic",          "Enigmatic",             { 0, 1, 4, 6, 8, 10, 11 } },
            { "persian",            "Persian",               { 0, 1, 4, 5, 6, 8, 11 } },
            { "egyptianMinor",      "Egyptian Minor",        { 0, 1, 3, 5, 7, 8, 10 } },
            { "balinese",           "Balinese",              { 0, 1, 3, 7, 8 } },
            { "chinese",            "Chinese",               { 0, 4, 6, 7, 11 } },
            { "mongolian",          "Mongolian",             { 0, 2, 4, 7, 9 } },

            // Arabic / maqam-flavoured (12-TET approximations)
            { "hijaz",              "Hijaz",                 { 0, 1, 4, 5, 7, 8, 10 } },
            { "hijazKar",           "Hijaz Kar",             { 0, 1, 4, 5, 7, 8, 11 } },
            { "nahawand",           "Nahawand",              { 0, 2, 3, 5, 7, 8, 10 } },
            { "kurd",               "Kurd",                  { 0, 1, 3, 5, 7, 8, 10 } },
            { "saba",               "Saba",                  { 0, 1, 3, 4, 6, 8, 10 } },
            { "rast",               "Rast",                  { 0, 2, 4, 5, 7, 9, 10 } },
            { "bayati",             "Bayati",                { 0, 1, 3, 5, 7, 8, 10 } },

            // Indian raga-flavoured
            { "bhairav",            "Bhairav",               { 0, 1, 4, 5, 7, 8, 11 } },
            { "todi",               "Todi",                  { 0, 1, 3, 6, 7, 8, 11 } },
            { "purvi",              "Purvi",                 { 0, 1, 4, 6, 7, 8, 11 } },
            { "marva",              "Marva",                 { 0, 1, 4, 6, 7, 9, 11 } },
            { "kafi",               "Kafi",                  { 0, 2, 3, 5, 7, 9, 10 } },
            { "asavari",            "Asavari",               { 0, 2, 3, 5, 7, 8, 10 } },
            { "bhimpalasi",         "Bhimpalasi",            { 0, 2, 3, 5, 7, 9, 10 } },
            { "ahavaRaba",          "Ahava Raba",            { 0, 1, 4, 5, 7, 8, 10 } },

            // Gospel / soul colour
            { "gospel",             "Gospel (Major b6)",     { 0, 2, 4, 5, 7, 8, 11 } },
            { "mixoBlues",          "Mixolydian Blues",      { 0, 2, 3, 4, 5, 7, 9, 10 } },
        };
        return lib;
    }

    const std::vector<ScaleDef>& scaleLibrary()
    {
        return mutableLibrary();
    }

    const ScaleDef* findScale (const std::string& id)
    {
        for (const auto& s : scaleLibrary())
            if (s.id == id)
                return &s;

        return nullptr;
    }

    std::vector<int> scaleIntervalsOrMajor (const std::string& id)
    {
        if (const auto* s = findScale (id))
            return s->intervals;

        return { 0, 2, 4, 5, 7, 9, 11 };
    }

    static std::vector<int> parseIntervals (const std::string& text)
    {
        std::vector<int> out;
        std::string token;

        for (char c : text)
        {
            if (c == ';' || c == ',' || c == ' ')
            {
                if (! token.empty())
                {
                    out.push_back (std::atoi (token.c_str()));
                    token.clear();
                }
            }
            else
            {
                token += c;
            }
        }

        if (! token.empty())
            out.push_back (std::atoi (token.c_str()));

        return out;
    }

    int loadScalesFromCsv (const std::string& path)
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

            const auto first = line.find (',');
            const auto second = first == std::string::npos ? std::string::npos : line.find (',', first + 1);

            if (first == std::string::npos || second == std::string::npos)
                continue;

            ScaleDef def;
            def.id = line.substr (0, first);
            def.name = line.substr (first + 1, second - first - 1);
            def.intervals = parseIntervals (line.substr (second + 1));

            if (def.intervals.size() < 3 || findScale (def.id) != nullptr)
                continue;

            mutableLibrary().push_back (def);
            ++added;
        }

        return added;
    }

    namespace
    {
        // Trim ASCII whitespace and fold to lower case for reference matching.
        std::string normaliseRef (const std::string& text)
        {
            std::string folded;
            folded.reserve (text.size());

            for (char c : text)
                folded += (char) std::tolower ((unsigned char) c);

            const auto first = folded.find_first_not_of (" \t\r\n");

            if (first == std::string::npos)
                return {};

            const auto last = folded.find_last_not_of (" \t\r\n");
            return folded.substr (first, last - first + 1);
        }
    }

    std::string resolveScaleId (const std::string& nameOrId)
    {
        const auto key = normaliseRef (nameOrId);

        if (key.empty())
            return {};

        // An exact id always wins (also covers ids added via loadScalesFromCsv).
        if (findScale (nameOrId) != nullptr)
            return nameOrId;

        // Case-insensitive match against any built-in / imported id or name.
        for (const auto& s : scaleLibrary())
            if (normaliseRef (s.id) == key || normaliseRef (s.name) == key)
                return s.id;

        // Foreign display names not present in the library. MPC writes these
        // into .progression "scale" fields; map them to the closest built-in.
        // "Chromatic" resolves through the library above.
        static const struct { const char* from; const char* to; } aliases[] = {
            { "natural minor",    "minor" },
            { "aeolian",          "minor" },
            { "ionian",           "major" },
            { "pentatonic minor", "minorPentatonic" },
            { "pentatonic major", "majorPentatonic" },
            { "melodic",          "melodicMinor" },
            { "harmonic",         "harmonicMinor" },
            { "blues",            "minorBlues" },
            { "major blues",      "majorBlues" },
            { "major bebop",      "bebopMajor" },
            { "rock/blues",       "mixoBlues" },
            { "diminished",       "dimWholeHalf" },
        };

        for (const auto& a : aliases)
            if (key == a.from)
                return findScale (a.to) != nullptr ? std::string { a.to } : std::string {};

        return {};
    }

    int noteNameToPitchClass (const std::string& name)
    {
        std::size_t i = 0;

        while (i < name.size() && std::isspace ((unsigned char) name[i]))
            ++i;

        if (i >= name.size())
            return -1;

        int pc = -1;

        switch (std::toupper ((unsigned char) name[i]))
        {
            case 'C': pc = 0;  break;
            case 'D': pc = 2;  break;
            case 'E': pc = 4;  break;
            case 'F': pc = 5;  break;
            case 'G': pc = 7;  break;
            case 'A': pc = 9;  break;
            case 'B': pc = 11; break;
            default:  return -1;
        }

        ++i;

        if (i < name.size())
        {
            if (name[i] == '#')
                pc = (pc + 1) % 12;
            else if (name[i] == 'b')
                pc = (pc + 11) % 12;
        }

        return pc;
    }
}
