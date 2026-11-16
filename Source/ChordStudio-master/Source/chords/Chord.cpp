#include "Chord.h"

#include <algorithm>

namespace cs
{
    const char* pitchClassName (int pitchClass)
    {
        static const char* names[] = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        return names[((pitchClass % 12) + 12) % 12];
    }

    int midiForPitchClass (int pitchClass, int octave)
    {
        return (((pitchClass % 12) + 12) % 12) + (octave + 1) * 12;
    }

    int pitchClassFromMidi (int midiNote)
    {
        return ((midiNote % 12) + 12) % 12;
    }

    const std::vector<ChordSpec>& chordSpecLibrary()
    {
        static const std::vector<ChordSpec> lib = {
            // symbol, intervals, essential indices
            { "",        { 0, 4, 7 },                 { 0, 1, 2 } },
            { "5",       { 0, 7 },                    { 0, 1 } },
            { "m",       { 0, 3, 7 },                 { 0, 1, 2 } },
            { "dim",     { 0, 3, 6 },                 { 0, 1, 2 } },
            { "aug",     { 0, 4, 8 },                 { 0, 1, 2 } },
            { "sus4",    { 0, 5, 7 },                 { 0, 1, 2 } },
            { "sus2",    { 0, 2, 7 },                 { 0, 1, 2 } },
            { "mu",      { 0, 2, 4, 7 },              { 0, 1, 2, 3 } },
            { "6",       { 0, 4, 7, 9 },              { 0, 1, 3 } },
            { "m6",      { 0, 3, 7, 9 },              { 0, 1, 3 } },
            { "6/9",     { 0, 4, 7, 9, 14 },          { 0, 1, 3, 4 } },
            { "maj7",    { 0, 4, 7, 11 },             { 0, 1, 3 } },
            { "maj9",    { 0, 4, 7, 11, 14 },         { 0, 1, 3, 4 } },
            { "maj13",   { 0, 4, 7, 11, 14, 21 },     { 0, 1, 3, 5 } },
            { "maj7#11", { 0, 4, 7, 11, 18 },         { 0, 1, 3, 4 } },
            { "add9",    { 0, 4, 7, 14 },             { 0, 1, 2, 3 } },
            { "madd9",   { 0, 3, 7, 14 },             { 0, 1, 2, 3 } },
            { "7",       { 0, 4, 7, 10 },             { 0, 1, 3 } },
            { "9",       { 0, 4, 7, 10, 14 },         { 0, 1, 3, 4 } },
            { "13",      { 0, 4, 7, 10, 14, 21 },     { 0, 1, 3, 5 } },
            { "7b9",     { 0, 4, 7, 10, 13 },         { 0, 1, 3, 4 } },
            { "7#9",     { 0, 4, 7, 10, 15 },         { 0, 1, 3, 4 } },
            { "7#11",    { 0, 4, 7, 10, 18 },         { 0, 1, 3, 4 } },
            { "7b13",    { 0, 4, 7, 10, 20 },         { 0, 1, 3, 4 } },
            { "7sus4",   { 0, 5, 7, 10 },             { 0, 1, 3 } },
            { "9sus4",   { 0, 5, 7, 10, 14 },         { 0, 1, 3, 4 } },
            { "13sus4",  { 0, 5, 7, 10, 14, 21 },     { 0, 1, 3, 5 } },
            { "7#9#5",   { 0, 4, 8, 10, 15 },         { 0, 1, 2, 3 } },
            // Altered dominant: 1 3 b7 b9 #9 #11 b13 (no natural 5th, and a #11,
            // not the perfect 11th that clashes with the major 3rd).
            { "alt",     { 0, 4, 10, 13, 15, 18, 20 }, { 0, 1, 2, 3 } },
            { "m7",      { 0, 3, 7, 10 },             { 0, 1, 3 } },
            { "m9",      { 0, 3, 7, 10, 14 },         { 0, 1, 3, 4 } },
            { "m11",     { 0, 3, 7, 10, 14, 17 },     { 0, 1, 3, 5 } },
            { "m7b5",    { 0, 3, 6, 10 },             { 0, 1, 2, 3 } },
            { "dim7",    { 0, 3, 6, 9 },              { 0, 1, 2, 3 } },
            { "mMaj7",   { 0, 3, 7, 11 },             { 0, 1, 3 } },
            { "mMaj9",   { 0, 3, 7, 11, 14 },         { 0, 1, 3, 4 } },
            // Qualities the engine's scale builder, the MIDI chord detector and
            // the ChordSeqAI vocabulary produce. A quality missing from this
            // table used to play as a plain major triad.
            { "maj7#5",  { 0, 4, 8, 11 },             { 0, 1, 2, 3 } },
            { "7#5",     { 0, 4, 8, 10 },             { 0, 1, 2, 3 } },
            { "7b5",     { 0, 4, 6, 10 },             { 0, 1, 2, 3 } },
            { "maj7b5",  { 0, 4, 6, 11 },             { 0, 1, 2, 3 } },
            { "9b5",     { 0, 4, 6, 10, 14 },         { 0, 1, 2, 3 } },
            { "maj9b5",  { 0, 4, 6, 11, 14 },         { 0, 1, 2, 3 } },
            { "b5",      { 0, 4, 6 },                 { 0, 1, 2 } },
            { "m#5",     { 0, 3, 8 },                 { 0, 1, 2 } },
            { "m13",     { 0, 3, 7, 10, 14, 21 },     { 0, 1, 3, 5 } },
            { "11",      { 0, 7, 10, 14, 17 },        { 0, 2, 4 } },
            { "maj11",   { 0, 4, 7, 11, 14, 17 },     { 0, 1, 3, 5 } },
            { "add11",   { 0, 4, 7, 17 },             { 0, 1, 3 } },
            { "madd11",  { 0, 3, 7, 17 },             { 0, 1, 3 } },
            { "add4",    { 0, 4, 5, 7 },              { 0, 1, 2 } },
            { "madd4",   { 0, 3, 5, 7 },              { 0, 1, 2 } },
            { "add2",    { 0, 2, 4, 7 },              { 0, 1, 2 } },
            { "addb9",   { 0, 4, 7, 13 },             { 0, 1, 3 } },
            { "add9#11", { 0, 4, 7, 14, 18 },         { 0, 1, 3, 4 } },
            { "add4add9",{ 0, 4, 5, 7, 14 },          { 0, 1, 2, 4 } },
            { "5add9",   { 0, 7, 14 },                { 0, 1, 2 } },
            { "7sus2",   { 0, 2, 7, 10 },             { 0, 1, 3 } },
            { "maj7sus2",{ 0, 2, 7, 11 },             { 0, 1, 3 } },
            { "maj7sus4",{ 0, 5, 7, 11 },             { 0, 1, 3 } },
            { "6sus2",   { 0, 2, 7, 9 },              { 0, 1, 3 } },
            { "6sus4",   { 0, 5, 7, 9 },              { 0, 1, 3 } },
            { "6add11",  { 0, 4, 7, 9, 17 },          { 0, 1, 3, 4 } },
            { "7add11",  { 0, 4, 7, 10, 17 },         { 0, 1, 3, 4 } },
            { "m7add11", { 0, 3, 7, 10, 17 },         { 0, 1, 3, 4 } },
            { "maj7b13", { 0, 4, 7, 11, 20 },         { 0, 1, 3, 4 } },
            { "maj7add13",{ 0, 4, 7, 11, 21 },        { 0, 1, 3, 4 } },
            { "m6/9",    { 0, 3, 7, 9, 14 },          { 0, 1, 3, 4 } },
            { "m11b5",   { 0, 3, 6, 10, 14, 17 },     { 0, 1, 2, 3 } },
            { "dim9",    { 0, 3, 6, 9, 14 },          { 0, 1, 2, 3 } },
        };
        return lib;
    }

    const ChordSpec* findChordSpec (const std::string& symbol)
    {
        for (const auto& s : chordSpecLibrary())
            if (s.symbol == symbol)
                return &s;

        return nullptr;
    }

    namespace
    {
        // Compositional chord-quality grammar for spellings outside the table
        // ("7#5b9", "mmaj11", "9sus4", "13b9", "add#11", ...). Input uses
        // '#'/'b' for alterations (ChordSymbol normalises '+'/'-').
        bool buildQuality (const std::string& q, std::vector<int>& iv)
        {
            size_t i = 0;
            bool minor = false, dim = false, aug = false, majorSeventh = false;
            int third = 4, fifth = 7, number = 0;
            bool sus2 = false, sus4 = false, noThird = false, noFifth = false, alt = false;
            std::vector<int> adds, alters;

            auto starts = [&q, &i] (const char* t)
            {
                const std::string s (t);
                return q.compare (i, s.size(), s) == 0;
            };

            auto readNumber = [&q, &i]
            {
                int n = 0;
                size_t digits = 0;

                while (i < q.size() && q[i] >= '0' && q[i] <= '9' && digits < 2)
                {
                    n = n * 10 + (q[i] - '0');
                    ++i;
                    ++digits;
                }

                return n;
            };

            if (q == "5")  { iv = { 0, 7 }; return true; }
            if (q == "3")  { iv = { 0, 4 }; return true; }
            if (q == "4")  { iv = { 0, 5 }; return true; }

            if (starts ("mmaj") || starts ("mMaj")) { minor = true; majorSeventh = true; i += 4; }
            else if (starts ("maj"))                { majorSeventh = true; i += 3; }
            else if (starts ("dim"))                { dim = true; i += 3; }
            else if (starts ("aug"))                { aug = true; i += 3; }
            else if (starts ("m") && ! starts ("maj")) { minor = true; i += 1; }

            // "maj" alone (no number) is just a major triad marker.
            if (i < q.size() && q[i] >= '0' && q[i] <= '9')
            {
                number = readNumber();

                if (number == 69) { number = 6; adds.push_back (14); }
            }
            else if (majorSeventh && ! minor)
            {
                majorSeventh = number > 0;
            }

            while (i < q.size())
            {
                if (starts ("sus2"))      { sus2 = true; i += 4; }
                else if (starts ("sus4")) { sus4 = true; i += 4; }
                else if (starts ("sus"))  { sus4 = true; i += 3; }
                else if (starts ("alt"))  { alt = true; i += 3; }
                else if (starts ("no3"))  { noThird = true; i += 3; }
                else if (starts ("no5"))  { noFifth = true; i += 3; }
                else if (starts ("maj7")) { majorSeventh = true; number = std::max (number, 7); i += 4; }
                else if (starts ("add"))
                {
                    i += 3;
                    int accidental = 0;

                    if (i < q.size() && (q[i] == 'b' || q[i] == '#'))
                        accidental = q[i++] == 'b' ? -1 : 1;

                    const int n = readNumber();

                    switch (n)
                    {
                        case 2:  adds.push_back (2 + accidental); break;
                        case 4:  adds.push_back (5 + accidental); break;
                        case 6:  adds.push_back (9 + accidental); break;
                        case 9:  adds.push_back (14 + accidental); break;
                        case 11: adds.push_back (17 + accidental); break;
                        case 13: adds.push_back (21 + accidental); break;
                        default: return false;
                    }
                }
                else if (q[i] == 'b' || q[i] == '#')
                {
                    const int accidental = q[i++] == 'b' ? -1 : 1;
                    const int n = readNumber();

                    switch (n)
                    {
                        case 5:  alters.push_back (100 + (7 + accidental)); break;   // fifth replacement
                        case 9:  alters.push_back (14 + accidental); break;
                        case 11: alters.push_back (17 + accidental); break;
                        case 13: alters.push_back (21 + accidental); break;
                        default: return false;
                    }
                }
                else if (q[i] >= '0' && q[i] <= '9')
                {
                    // A trailing extension after sus etc. ("sus7", "9sus4" handled above).
                    const int n = readNumber();

                    if (n == 7 || n == 9 || n == 11 || n == 13)
                        number = std::max (number, n);
                    else if (n == 6)
                        adds.push_back (9);
                    else
                        return false;
                }
                else
                {
                    return false;
                }
            }

            if (number != 0 && number != 6 && number != 7 && number != 9 && number != 11 && number != 13)
                return false;

            if (minor) third = 3;
            if (dim) { third = 3; fifth = 6; }
            if (aug) fifth = 8;
            if (sus2) third = 2;
            if (sus4) third = 5;

            for (int a : alters)
                if (a >= 100)
                    fifth = a - 100;

            iv.clear();
            iv.push_back (0);

            if (! noThird)
                iv.push_back (third);

            if (! noFifth && ! alt)
                iv.push_back (fifth);

            if (number == 6)
                iv.push_back (9);
            else if (number >= 7)
                iv.push_back (dim && ! majorSeventh ? 9 : (majorSeventh ? 11 : 10));

            if (alt)
            {
                for (int x : { 13, 15, 18, 20 })
                    iv.push_back (x);
            }

            auto setTone = [&iv] (int natural, int value)
            {
                iv.erase (std::remove_if (iv.begin(), iv.end(), [natural] (int x) { return x == natural || x == natural - 1 || x == natural + 1; }), iv.end());
                iv.push_back (value);
            };

            if (number >= 9)  iv.push_back (14);
            if (number >= 11 && (minor || sus4 || number == 11)) iv.push_back (17);
            if (number == 11 && ! minor && ! sus4)
                iv.erase (std::remove (iv.begin(), iv.end(), 4), iv.end());   // dominant 11: omit the 3rd
            if (number >= 13) iv.push_back (21);

            for (int a : alters)
                if (a < 100)
                    setTone (a == 13 || a == 15 ? 14 : (a == 16 || a == 18 ? 17 : 21), a);

            for (int a : adds)
                iv.push_back (a);

            std::sort (iv.begin(), iv.end());
            iv.erase (std::unique (iv.begin(), iv.end()), iv.end());
            return iv.size() >= 2;
        }
    }

    bool chordQualityIntervals (const std::string& quality, std::vector<int>& intervals)
    {
        if (const auto* s = findChordSpec (quality))
        {
            intervals = s->intervals;
            return true;
        }

        return buildQuality (quality, intervals);
    }

    int chordFamily (const std::string& symbol)
    {
        static const char* major[]  = { "", "5", "6", "6/9", "maj7", "maj9", "maj13",
                                        "maj7#11", "add9", "mu", "maj11", "add11", "add4",
                                        "add2", "addb9", "add9#11", "add4add9", "5add9",
                                        "maj7sus2", "maj7sus4", "6sus2", "6sus4", "6add11",
                                        "maj7b13", "maj7add13", "maj7#5", "maj7b5", "maj9b5", "b5" };
        static const char* minor[]  = { "m", "m6", "m7", "m9", "m11", "m13", "m7b5",
                                        "mMaj7", "mMaj9", "madd9", "madd11", "madd4",
                                        "m7add11", "m6/9", "m11b5", "m#5" };
        static const char* dom[]    = { "7", "9", "11", "13", "7b9", "7#9", "7#11", "7b13",
                                        "7sus4", "9sus4", "13sus4", "7#9#5", "alt", "7#5",
                                        "7b5", "9b5", "7sus2", "7add11" };

        for (const auto* s : major) if (symbol == s) return 0;
        for (const auto* s : minor) if (symbol == s) return 1;
        for (const auto* s : dom)   if (symbol == s) return 2;

        if (symbol == "dim" || symbol == "dim7" || symbol == "dim9") return 3;
        if (symbol == "aug") return 4;
        if (symbol == "sus4" || symbol == "sus2") return 5;

        return -1;
    }

    bool isDominantQuality (const std::string& symbol)
    {
        return chordFamily (symbol) == 2;
    }

    std::vector<int> Chord::intervals() const
    {
        std::vector<int> iv;

        if (chordQualityIntervals (spec, iv))
            return iv;

        return { 0, 4, 7 };
    }

    std::vector<int> Chord::essentialIntervals() const
    {
        const auto* s = findChordSpec (spec);

        if (s == nullptr)
        {
            // Grammar-built quality: root, 3rd (or sus tone), 7th and every
            // altered tone are essential; plain 5ths and extensions are not.
            std::vector<int> iv, out;

            if (! chordQualityIntervals (spec, iv))
                return { 0, 4, 7 };

            for (int x : iv)
                if (x == 0 || (x >= 2 && x <= 5) || x == 6 || x == 8 || (x >= 9 && x <= 11)
                    || x == 13 || x == 15 || x == 18 || x == 20)
                    out.push_back (x);

            return out;
        }

        std::vector<int> out;

        for (int idx : s->essential)
            if (idx >= 0 && idx < (int) s->intervals.size())
                out.push_back (s->intervals[(size_t) idx]);

        return out;
    }

    std::string Chord::symbol() const
    {
        std::string s = pitchClassName (rootPc);
        s += spec;

        if (slashBassPc >= 0)
        {
            s += "/";
            s += pitchClassName (slashBassPc);
        }

        return s;
    }

    std::vector<int> Chord::pitchClasses() const
    {
        std::vector<int> out;

        for (int iv : intervals())
            out.push_back (((rootPc + iv) % 12 + 12) % 12);

        if (slashBassPc >= 0)
            out.push_back (slashBassPc);

        return out;
    }

    Chord transposeChord (const Chord& chord, int semitones)
    {
        Chord r = chord;
        r.rootPc = ((chord.rootPc + semitones) % 12 + 12) % 12;

        if (chord.slashBassPc >= 0)
            r.slashBassPc = ((chord.slashBassPc + semitones) % 12 + 12) % 12;

        return r;
    }
}
