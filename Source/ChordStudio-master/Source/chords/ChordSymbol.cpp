#include "ChordSymbol.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace cs
{
    namespace
    {
        std::string replaceAll (std::string s, const std::string& from, const std::string& to)
        {
            if (from.empty())
                return s;

            size_t pos = 0;

            while ((pos = s.find (from, pos)) != std::string::npos)
            {
                s.replace (pos, from.size(), to);
                pos += to.size();
            }

            return s;
        }

        bool known (const std::string& spec)
        {
            std::vector<int> iv;
            return chordQualityIntervals (spec, iv);
        }
    }

    int pitchClassFromName (const std::string& name)
    {
        if (name.empty())
            return -1;

        static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
        const char letter = (char) std::toupper ((unsigned char) name[0]);

        if (letter < 'A' || letter > 'G')
            return -1;

        int pc = base[letter - 'A'];

        for (size_t i = 1; i < name.size(); ++i)
        {
            if (name[i] == '#') ++pc;
            else if (name[i] == 'b') --pc;
            else return -1;
        }

        return ((pc % 12) + 12) % 12;
    }

    bool normalizeChordQuality (const std::string& raw, std::string& canonical)
    {
        std::string q;

        for (char c : raw)
            if (! std::isspace ((unsigned char) c))
                q += c;

        // Minor prefixes as lead sheets write them: "min7", "mi7", "-7", "-maj7",
        // "-9" (Real Book: C-9 is C minor 9, not an added b9). A bare "-5" stays
        // an alteration, and "minor"/"min"/"mi"/"-" alone are exact aliases below.
        const auto startsWith = [&q] (const char* p) { return q.rfind (p, 0) == 0; };

        if (startsWith ("min") && q.size() > 3 && q != "minor")
            q = "m" + q.substr (3);
        else if (startsWith ("mi") && ! startsWith ("min") && q.size() > 2)
            q = "m" + q.substr (2);
        else if (q.size() > 1 && q[0] == '-' && q != "-5"
                 && (std::isdigit ((unsigned char) q[1]) || startsWith ("-maj") || startsWith ("-M")
                     || startsWith ("-Δ") || startsWith ("-(")))
            q = "m" + q.substr (1);

        // Exact aliases first: these spellings are ambiguous under generic rules.
        static const std::map<std::string, std::string> aliases = {
            { "M", "" }, { "maj", "" }, { "Maj", "" }, { "ma", "" }, { "major", "" },
            { "min", "m" }, { "mi", "m" }, { "-", "m" }, { "minor", "m" },
            { "+", "aug" }, { "#5", "aug" }, { "+5", "aug" }, { "(#5)", "aug" }, { "aug", "aug" },
            { "o", "dim" }, { "°", "dim" }, { "mb5", "dim" }, { "m-5", "dim" }, { "m(b5)", "dim" },
            { "o7", "dim7" }, { "°7", "dim7" },
            { "ø", "m7b5" }, { "ø7", "m7b5" }, { "m7-5", "m7b5" },
            { "Δ", "maj7" }, { "Δ7", "maj7" }, { "M7", "maj7" }, { "Maj7", "maj7" }, { "ma7", "maj7" },
            { "M9", "maj9" }, { "Maj9", "maj9" }, { "ma9", "maj9" },
            { "M11", "maj11" }, { "M13", "maj13" }, { "ma13", "maj13" },
            { "2", "add2" }, { "sus", "sus4" }, { "7sus", "7sus4" },
            { "69", "6/9" }, { "6add9", "6/9" }, { "m69", "m6/9" }, { "m6add9", "m6/9" },
            { "7+", "7#5" }, { "aug7", "7#5" }, { "+7", "7#5" },
            { "maj7+", "maj7#5" }, { "M7+5", "maj7#5" }, { "M7#5", "maj7#5" },
            { "m+", "m#5" }, { "m+5", "m#5" },
            { "mmaj7", "mMaj7" }, { "mM7", "mMaj7" }, { "m(maj7)", "mMaj7" }, { "minmaj7", "mMaj7" },
            { "mmaj9", "mMaj9" }, { "mM9", "mMaj9" },
            { "(b9)", "addb9" }, { "b9", "addb9" },
            { "mΔ", "mMaj7" }, { "mΔ7", "mMaj7" },
            { "7add4", "7add11" }, { "6add4", "6add11" }, { "m7add4", "m7add11" },
            { "5", "5" }, { "no3", "5" }, { "(no3)", "5" },
            { "7alt", "alt" }, { "sus7", "7sus4" }, { "9sus", "9sus4" }, { "7susb9", "7sus4b9" },
        };

        if (const auto it = aliases.find (q); it != aliases.end())
        {
            canonical = it->second;
            return known (canonical);
        }

        // Generic spellings: parentheses, +/- alterations, M/ma for major.
        q = replaceAll (q, "(", "");
        q = replaceAll (q, ")", "");

        if (const auto it = aliases.find (q); it != aliases.end())
        {
            canonical = it->second;
            return known (canonical);
        }

        if (q.size() >= 2 && q[0] == 'M' && std::isdigit ((unsigned char) q[1]))
            q = "maj" + q.substr (1);
        else if (q.size() >= 3 && q.rfind ("ma", 0) == 0 && std::isdigit ((unsigned char) q[2]))
            q = "maj" + q.substr (2);
        else if (q.rfind ("Maj", 0) == 0)
            q = "maj" + q.substr (3);

        if (q.rfind ("mmaj", 0) == 0)
            q = "mMaj" + q.substr (4);

        for (const char* n : { "5", "9", "11", "13" })
        {
            q = replaceAll (q, std::string ("+") + n, std::string ("#") + n);
            q = replaceAll (q, std::string ("-") + n, std::string ("b") + n);
        }

        // "7+" (augmented 7th) after the generic pass: a trailing '+' is #5.
        if (! q.empty() && q.back() == '+')
            q = q.substr (0, q.size() - 1) + "#5";

        if (const auto it = aliases.find (q); it != aliases.end())
            q = it->second;

        if (known (q))
        {
            canonical = q;
            return true;
        }

        // "7b13" style alterations written as add: "7addb13" -> "7b13".
        const std::string noAdd = replaceAll (q, "add", "");

        if (known (noAdd))
        {
            canonical = noAdd;
            return true;
        }

        return false;
    }

    std::optional<Chord> parseChordSymbolStrict (const std::string& text)
    {
        std::string body;

        for (char c : text)
            if (! std::isspace ((unsigned char) c))
                body += c;

        if (body.empty())
            return std::nullopt;

        Chord chord;

        // Trailing "/<note>" is a slash bass; "C6/9" is not (9 is not a note).
        if (const auto slash = body.find_last_of ('/'); slash != std::string::npos && slash > 0)
        {
            const int bass = pitchClassFromName (body.substr (slash + 1));

            if (bass >= 0)
            {
                chord.slashBassPc = bass;
                body = body.substr (0, slash);
            }
        }

        const size_t rootLength = (body.size() > 1 && (body[1] == '#' || body[1] == 'b')) ? 2 : 1;
        const int root = pitchClassFromName (body.substr (0, rootLength));

        if (root < 0)
            return std::nullopt;

        std::string spec;

        if (! normalizeChordQuality (body.substr (rootLength), spec))
            return std::nullopt;

        chord.rootPc = root;
        chord.spec = spec;
        return chord;
    }
}
