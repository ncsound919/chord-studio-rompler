#include "Harmony.h"
#include "Scale.h"
#include "util/NumParse.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

namespace cs
{
    namespace
    {
        struct DegreeSpec
        {
            const char* deg;
            int offset;
            HarmonicFunction fn;
        };

        const DegreeSpec DIATONIC[] = {
            { "I",   0,  HarmonicFunction::Tonic },
            { "ii",  2,  HarmonicFunction::Subdominant },
            { "iii", 4,  HarmonicFunction::TonicSubstitute },
            { "IV",  5,  HarmonicFunction::Subdominant },
            { "V",   7,  HarmonicFunction::Dominant },
            { "vi",  9,  HarmonicFunction::TonicSubstitute },
            { "vii", 11, HarmonicFunction::Dominant },
        };

        const DegreeSpec BORROWED[] = {
            { "iv",   5,  HarmonicFunction::SubdominantMinor },
            { "bVI",  8,  HarmonicFunction::SubdominantMinor },
            { "bVII", 10, HarmonicFunction::SubdominantMinor },
            { "bII",  1,  HarmonicFunction::Dominant },
            { "bIII", 3,  HarmonicFunction::TonicSubstitute },
        };

        struct VariantSpec { const char* suffix; const char* quality; int level; };

        // Roman-numeral suffix and quality for each available variant of a degree.
        // The plain seventh gets an explicit suffix (Imaj7, ii7, V7) so cadence and
        // reharm lookups can address it by name.
        std::vector<VariantSpec> variantsFor (const std::string& deg)
        {
            if (deg == "I" || deg == "IV")
                return { { "", "", 1 }, { "mu", "mu", 2 }, { "maj7", "maj7", 2 }, { "maj9", "maj9", 3 },
                         { "maj13", "maj13", 4 }, { "6", "6", 2 }, { "add9", "add9", 3 } };

            if (deg == "ii" || deg == "vi")
                return { { "", "m", 1 }, { "7", "m7", 2 }, { "9", "m9", 3 }, { "11", "m11", 4 } };

            if (deg == "iii")
                return { { "", "m", 1 }, { "7", "m7", 2 }, { "9", "m9", 3 } };

            if (deg == "V")
                return { { "", "", 1 }, { "7", "7", 2 }, { "9", "9", 3 }, { "13", "13", 4 },
                         { "7b9", "7b9", 4 }, { "7#9", "7#9", 4 }, { "9sus4", "9sus4", 3 } };

            if (deg == "vii")
                return { { "", "dim", 1 }, { "7", "m7b5", 2 } };

            // Borrowed from parallel minor
            if (deg == "iv")
                return { { "", "m", 1 }, { "7", "m7", 2 }, { "9", "m9", 3 } };

            if (deg == "bVI")
                return { { "", "", 1 }, { "maj7", "maj7", 2 }, { "maj9", "maj9", 3 } };

            if (deg == "bVII")
                return { { "", "", 1 }, { "7", "7", 2 }, { "13", "13", 4 } };

            if (deg == "bII")
                return { { "", "", 1 }, { "7", "7", 2 }, { "7b9", "7b9", 4 } };

            if (deg == "bIII")
                return { { "", "", 1 }, { "maj7", "maj7", 2 } };

            return { { "", "", 1 } };
        }

        std::map<std::string, ChordNode> build()
        {
            std::map<std::string, ChordNode> nodes;

            auto add = [&nodes] (const std::string& roman, int offset, const std::string& quality,
                                 HarmonicFunction fn, bool borrowed, int level)
            {
                ChordNode n;
                n.roman = roman;
                n.rootOffset = offset;
                n.quality = quality;
                n.fn = fn;
                n.isBorrowed = borrowed;
                n.extensionLevel = level;
                nodes[roman] = n;
            };

            for (const auto& d : DIATONIC)
                for (const auto& v : variantsFor (d.deg))
                    add (std::string (d.deg) + v.suffix, d.offset, v.quality, d.fn, false, v.level);

            for (const auto& b : BORROWED)
                for (const auto& v : variantsFor (b.deg))
                    add (std::string (b.deg) + v.suffix, b.offset, v.quality, b.fn, true, v.level);

            // Computed secondary dominants: V/x for every diatonic degree except V and vii
            for (const auto& d : DIATONIC)
            {
                const std::string deg (d.deg);

                if (deg == "V" || deg == "vii")
                    continue;

                const int domOffset = ((d.offset + 7) % 12 + 12) % 12;

                ChordNode sd;
                sd.roman = "V7/" + deg;
                sd.rootOffset = domOffset;
                sd.quality = "7";
                sd.fn = HarmonicFunction::Dominant;
                sd.isSecondaryDominant = true;
                sd.extensionLevel = 2;
                nodes[sd.roman] = sd;

                ChordNode sd13 = sd;
                sd13.roman = "V13/" + deg;
                sd13.quality = "13";
                sd13.extensionLevel = 4;
                nodes[sd13.roman] = sd13;
            }

            // Computed tritone substitutes for every dominant-quality node
            std::vector<ChordNode> dominants;

            for (const auto& kv : nodes)
                if (isDominantQuality (kv.second.quality))
                    dominants.push_back (kv.second);

            for (const auto& dom : dominants)
            {
                ChordNode sub = dom;
                sub.roman = "sub(" + dom.roman + ")";
                sub.rootOffset = ((dom.rootOffset + 6) % 12 + 12) % 12;
                sub.fn = HarmonicFunction::Dominant;

                if (nodes.find (sub.roman) == nodes.end())
                    nodes[sub.roman] = sub;
            }

            return nodes;
        }
    } // namespace

    const std::map<std::string, ChordNode>& nodeSet()
    {
        static const std::map<std::string, ChordNode> nodes = build();
        return nodes;
    }

    std::vector<const ChordNode*> nodesForComplexity (int complexity)
    {
        const int maxLevel = complexity <= 1 ? 1 : (complexity == 2 ? 2 : 4);
        std::vector<const ChordNode*> out;

        for (const auto& kv : nodeSet())
            if (kv.second.extensionLevel <= maxLevel)
                out.push_back (&kv.second);

        return out;
    }

    // Mutable so loadStyleProfilesFromCsv() can extend it, matching how
    // Scale.cpp lets scales.csv extend the built-in scale library.
    static std::vector<StyleProfile>& mutableStyleProfiles()
    {
        static std::vector<StyleProfile> profiles = {
            { "polished-jazzpop", "Polished Jazz-Pop", 1.8, 1.6, 0.9, 1.3, 1.3, 1.0, Cadence::Authentic, VoicingStyle::Drop2, 0.05, 96 },
            { "velvet-ballad", "Velvet Ballad", 0.7, 0.5, 1.3, 1.6, 0.8, 1.0, Cadence::Backdoor, VoicingStyle::Drop2, 0.0, 74 },
            { "behind-beat-neosoul", "Slurred Neo-Soul", 1.2, 1.0, 1.5, 1.7, 1.4, 1.0, Cadence::Deceptive, VoicingStyle::Rootless, 0.12, 84 },
            { "sparse-souljazz", "Sparse Soul-Jazz", 1.4, 1.5, 1.1, 1.4, 1.5, 1.0, Cadence::Authentic, VoicingStyle::Rootless, 0.08, 100 },
            { "silk-storm", "Silk Storm Ballad", 1.0, 0.6, 1.5, 1.7, 0.9, 1.0, Cadence::Deceptive, VoicingStyle::Drop2, 0.02, 76 },
            { "kin-harmony-early", "Close-Harmony Family Soul", 0.8, 0.4, 1.4, 1.2, 0.7, 1.0, Cadence::Plagal, VoicingStyle::Close, 0.02, 94 },
            { "street-cinema", "Cinematic Street-Funk", 0.8, 0.6, 1.2, 1.1, 0.7, 1.0, Cadence::Plagal, VoicingStyle::Close, 0.06, 96 },
            { "jazz", "Jazz standard", 1.6, 1.7, 1.2, 1.4, 1.5, 1.0, Cadence::Authentic, VoicingStyle::Rootless, 0.10, 120 },
            { "soul", "70s soul", 1.0, 0.8, 1.3, 1.2, 0.8, 1.0, Cadence::Plagal, VoicingStyle::Close, 0.05, 92 },
            { "rnb", "R&B", 0.9, 0.7, 1.1, 1.1, 0.8, 1.0, Cadence::Authentic, VoicingStyle::Drop2, 0.0, 80 },
            { "gospel", "Gospel", 1.4, 1.2, 1.4, 1.2, 0.7, 1.0, Cadence::Plagal, VoicingStyle::Drop2, 0.05, 76 },
            { "funk", "Funk", 1.2, 0.8, 1.1, 1.3, 0.9, 1.0, Cadence::Authentic, VoicingStyle::Close, 0.08, 104 },
            { "pop", "Pop", 0.4, 0.2, 0.5, 0.3, 0.5, 1.0, Cadence::Authentic, VoicingStyle::Close, 0.0, 110 },
        };
        return profiles;
    }

    // Legacy artist-derived ids kept only as load aliases: an old project or CSV
    // that names one resolves to its generic canonical id. No artist name is a
    // live id any more.
    const std::map<std::string, std::string>& styleAliases()
    {
        static const std::map<std::string, std::string> aliases = {
            { "steely", "polished-jazzpop" },
            { "isley", "velvet-ballad" },
            { "dangelo", "behind-beat-neosoul" },
            { "ahmadJamal", "sparse-souljazz" },
            { "winbush", "silk-storm" },
            { "sylvers", "kin-harmony-early" },
            { "blaxploitation", "street-cinema" },
        };
        return aliases;
    }

    std::string canonicalStyleId (const std::string& id)
    {
        const auto it = styleAliases().find (id);
        return it != styleAliases().end() ? it->second : id;
    }

    const std::vector<StyleProfile>& styleProfiles()
    {
        return mutableStyleProfiles();
    }

    namespace
    {
        bool cadenceFromId (const std::string& id, Cadence& out)
        {
            if (id == "authentic") { out = Cadence::Authentic; return true; }
            if (id == "plagal")    { out = Cadence::Plagal;    return true; }
            if (id == "backdoor")  { out = Cadence::Backdoor;  return true; }
            if (id == "deceptive") { out = Cadence::Deceptive; return true; }
            return false;
        }

        std::vector<std::string> splitFields (const std::string& line, char separator)
        {
            std::vector<std::string> fields;
            std::string current;

            for (char c : line)
            {
                if (c == separator)
                {
                    fields.push_back (current);
                    current.clear();
                }
                else if (c != '\r')
                {
                    current += c;
                }
            }

            fields.push_back (current);
            return fields;
        }

        std::string trimmed (const std::string& in)
        {
            const auto first = in.find_first_not_of (" \t");

            if (first == std::string::npos)
                return {};

            const auto last = in.find_last_not_of (" \t");
            return in.substr (first, last - first + 1);
        }
    }

    int loadStyleProfilesFromCsv (const std::string& path)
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

            const auto fields = splitFields (line, ',');

            if (fields.size() < 10)
                continue;

            StyleProfile profile;
            profile.id = trimmed (fields[0]);
            profile.name = trimmed (fields[1]);

            if (profile.id.empty() || findStyleProfile (profile.id) != nullptr)
                continue;

            profile.favorsSecondaryDominants = cs::num::parseDouble (trimmed (fields[2]));
            profile.favorsTritoneSubs        = cs::num::parseDouble (trimmed (fields[3]));
            profile.favorsBorrowed           = cs::num::parseDouble (trimmed (fields[4]));
            profile.favorsExtensions         = cs::num::parseDouble (trimmed (fields[5]));

            if (! cadenceFromId (trimmed (fields[6]), profile.preferredCadence))
                continue;

            if (! voicingStyleFromId (trimmed (fields[7]), profile.defaultVoicing))
                continue;

            profile.swing = cs::num::parseDouble (trimmed (fields[8]));
            profile.defaultTempo = std::atoi (trimmed (fields[9]).c_str());

            // Optional trailing weights (default 1.0): planing, staticVamp.
            // 10-field rows from before this change keep loading unchanged.
            if (fields.size() >= 11 && ! trimmed (fields[10]).empty())
                profile.favorsPlaning = cs::num::parseDouble (trimmed (fields[10]));
            if (fields.size() >= 12 && ! trimmed (fields[11]).empty())
                profile.favorsStaticVamp = cs::num::parseDouble (trimmed (fields[11]));

            if (profile.favorsPlaning < 0.0)
                profile.favorsPlaning = 0.0;
            if (profile.favorsStaticVamp <= 0.0)
                profile.favorsStaticVamp = 1.0;

            // A profile the engine cannot use is worse than one that is absent.
            if (profile.name.empty() || profile.defaultTempo <= 0)
                continue;

            mutableStyleProfiles().push_back (profile);
            ++added;
        }

        return added;
    }

    const StyleProfile* findStyleProfile (const std::string& id)
    {
        const std::string canonical = canonicalStyleId (id);

        for (const auto& p : styleProfiles())
            if (p.id == canonical)
                return &p;

        return nullptr;
    }

    StyleProfile blendStyles (const std::vector<std::pair<std::string, double>>& styles)
    {
        double total = 0.0;

        for (const auto& s : styles)
            total += std::max (0.0, s.second);

        const StyleProfile* base = nullptr;
        const StyleProfile* dominant = nullptr;
        double dominantWeight = -1.0;

        for (const auto& s : styles)
        {
            if (const auto* p = findStyleProfile (s.first))
            {
                if (base == nullptr)
                    base = p;

                if (s.second > dominantWeight)
                {
                    dominantWeight = s.second;
                    dominant = p;
                }
            }
        }

        if (base == nullptr)
            base = findStyleProfile ("soul");

        if (base == nullptr)
            return StyleProfile {};

        // Continuous fields average by weight; the dominant contributor supplies
        // the categorical ones (cadence, default voicing, tempo) via the copy.
        StyleProfile merged = *(dominant != nullptr ? dominant : base);
        merged.id = "blend";
        merged.name = "Blend";

        if (total > 0.0)
        {
            auto average = [&styles, total] (auto StyleProfile::*member)
            {
                double sum = 0.0;

                for (const auto& s : styles)
                    if (const auto* p = findStyleProfile (s.first))
                        sum += (p->*member) * std::max (0.0, s.second);

                return sum / total;
            };

            merged.favorsSecondaryDominants = average (&StyleProfile::favorsSecondaryDominants);
            merged.favorsTritoneSubs        = average (&StyleProfile::favorsTritoneSubs);
            merged.favorsBorrowed           = average (&StyleProfile::favorsBorrowed);
            merged.favorsExtensions         = average (&StyleProfile::favorsExtensions);
            merged.favorsPlaning            = average (&StyleProfile::favorsPlaning);
            merged.favorsStaticVamp         = average (&StyleProfile::favorsStaticVamp);
            merged.swing                    = average (&StyleProfile::swing);
            merged.defaultTempo             = (int) std::lround (average (&StyleProfile::defaultTempo));
        }

        return merged;
    }

    StyleProfile resolveStyle (const std::string& styleId,
                               const std::vector<std::pair<std::string, double>>& blend)
    {
        if (! blend.empty())
            return blendStyles (blend);

        if (const auto* style = findStyleProfile (styleId))
            return *style;

        if (const auto* fallback = findStyleProfile ("soul"))
            return *fallback;

        return StyleProfile {};
    }

    double functionTransitionWeight (HarmonicFunction from, HarmonicFunction to)
    {
        using F = HarmonicFunction;

        if (from == F::Tonic)
        {
            if (to == F::Subdominant) return 3.0;
            if (to == F::SubdominantMinor) return 2.0;
            if (to == F::Dominant) return 1.0;
            if (to == F::TonicSubstitute) return 2.0;
            if (to == F::Tonic) return 1.0;
        }
        else if (from == F::TonicSubstitute)
        {
            if (to == F::Subdominant) return 3.0;
            if (to == F::SubdominantMinor) return 2.0;
            if (to == F::Dominant) return 1.0;
            if (to == F::Tonic) return 2.0;
        }
        else if (from == F::Subdominant)
        {
            if (to == F::Dominant) return 3.0;
            if (to == F::SubdominantMinor) return 1.0;
            if (to == F::Tonic) return 1.0;
            if (to == F::Subdominant) return 1.0;
        }
        else if (from == F::SubdominantMinor)
        {
            if (to == F::Dominant) return 2.0;
            if (to == F::Tonic) return 3.0;
            if (to == F::Subdominant) return 1.0;
        }
        else if (from == F::Dominant)
        {
            if (to == F::Tonic) return 4.0;
            if (to == F::TonicSubstitute) return 2.0;
            if (to == F::SubdominantMinor) return 1.0;
        }

        return 0.5;
    }

    double scoreTransition (const ChordNode& from, const ChordNode& to, const StyleProfile& profile)
    {
        double weight = functionTransitionWeight (from.fn, to.fn);

        if (to.isSecondaryDominant)
            weight *= profile.favorsSecondaryDominants;

        if (to.roman.rfind ("sub(", 0) == 0)
            weight *= profile.favorsTritoneSubs;

        if (to.isBorrowed)
            weight *= profile.favorsBorrowed;

        const bool extended = to.quality.find ('9') != std::string::npos
                           || to.quality.find ("11") != std::string::npos
                           || to.quality.find ("13") != std::string::npos;

        if (extended)
            weight *= profile.favorsExtensions;

        // Parallel planing: same chord family slid +/-1-2 semitones
        // (B7->C7#11, Dm9->Db7 shapes). Jazz/soul-jazz voices lean in;
        // straight pop leans out. Secondary to the functional weight.
        {
            const int fromFam = chordFamily (from.quality);
            const int toFam = chordFamily (to.quality);
            const int up = ((to.rootOffset - from.rootOffset) % 12 + 12) % 12;
            const int step = std::min (up, 12 - up);

            if (fromFam >= 0 && fromFam == toFam && (step == 1 || step == 2))
                weight *= profile.favorsPlaning;
        }

        // Same-roman repeats: a held vamp. The base weight scales with
        // staticVamp so vamp styles can genuinely sit; non-vamp styles keep it
        // low enough that the walk ignores it (and chooseNext blocks it anyway
        // below 1.5).
        if (to.roman == from.roman)
            weight = 1.2 * profile.favorsStaticVamp;

        return std::max (weight, 0.01);
    }

    ChordNode tritoneSubOf (const ChordNode& node)
    {
        ChordNode sub = node;
        sub.roman = "sub(" + node.roman + ")";
        sub.rootOffset = ((node.rootOffset + 6) % 12 + 12) % 12;
        sub.fn = HarmonicFunction::Dominant;
        return sub;
    }

    ChordNode secondaryDominantOf (const ChordNode& target, bool extended)
    {
        ChordNode sd;
        sd.roman = std::string (extended ? "V13/" : "V7/") + target.roman;
        sd.rootOffset = ((target.rootOffset + 7) % 12 + 12) % 12;
        sd.quality = extended ? "13" : "7";
        sd.fn = HarmonicFunction::Dominant;
        sd.isSecondaryDominant = true;
        sd.extensionLevel = extended ? 4 : 2;
        return sd;
    }

    Chord chordForNode (int keyPc, const ChordNode& node)
    {
        Chord c;
        c.rootPc = ((keyPc + node.rootOffset) % 12 + 12) % 12;
        c.spec = node.quality;

        if (node.bassOffset >= 0)
            c.slashBassPc = ((keyPc + node.bassOffset) % 12 + 12) % 12;

        return c;
    }

    std::string chordNameFor (int keyPc, const ChordNode& node)
    {
        return chordForNode (keyPc, node).symbol();
    }

    const ChordNode* findNode (const std::string& roman)
    {
        const auto& nodes = nodeSet();
        const auto it = nodes.find (roman);
        return it != nodes.end() ? &it->second : nullptr;
    }

    const ChordNode* findNodeByOffsetQuality (int rootOffset, const std::string& quality)
    {
        for (const auto& kv : nodeSet())
            if (kv.second.rootOffset == rootOffset && kv.second.quality == quality)
                return &kv.second;

        return nullptr;
    }

    // -----------------------------------------------------------------------
    // Scale-aware derivation
    // -----------------------------------------------------------------------
    namespace
    {
        int noteAt (const std::vector<int>& scale, int index)
        {
            const int n = (int) scale.size();
            const int oct = index >= 0 ? index / n : -(((-index) + n - 1) / n);
            const int i = ((index % n) + n) % n;
            return scale[(size_t) i] + 12 * oct;
        }

        bool isMinorSpec (const std::string& q)
        {
            const int fam = chordFamily (q);
            return fam == 1 || fam == 3;
        }

        std::string suffixForQuality (const std::string& q)
        {
            if (q == "" || q == "m") return "";
            if (q == "dim") return "dim";
            if (q == "aug") return "aug";
            if (q == "sus4") return "sus4";
            if (q == "sus2") return "sus2";
            if (q == "5") return "5";
            if (q == "maj7") return "maj7";
            if (q == "maj9") return "maj9";
            if (q == "maj13") return "maj13";
            if (q == "6") return "6";
            if (q == "m6") return "6";
            if (q == "m7") return "7";
            if (q == "m9") return "9";
            if (q == "m11") return "11";
            if (q == "7") return "7";
            if (q == "9") return "9";
            if (q == "13") return "13";
            if (q == "m7b5") return "7b5";
            if (q == "dim7") return "dim7";
            if (q == "mMaj7") return "maj7";
            if (q == "7sus4") return "7sus4";
            if (q == "7#5") return "7#5";
            if (q == "maj7#5") return "maj7#5";
            return q;
        }

        std::string romanForOffset (int offset, bool minorQuality)
        {
            // Chromatic degrees are spelled as flats of the degree above
            // (bII, bIII, bVI, bVII) -- the convention every chord chart uses;
            // the tritone is #IV. The old nearest-degree search broke ties
            // toward the lower degree, so minor keys showed #II / #V / #VI.
            static const char* rom[12] = { "I", "bII", "II", "bIII", "III", "IV",
                                           "#IV", "V", "bVI", "VI", "bVII", "VII" };
            std::string r = rom[((offset % 12) + 12) % 12];

            if (minorQuality)
                for (char& c : r)
                    if (c >= 'A' && c <= 'Z')
                        c = (char) (c - 'A' + 'a');

            return r;
        }

        HarmonicFunction functionFor (int offset, const std::string&)
        {
            if (offset == 0)                                  return HarmonicFunction::Tonic;
            if (offset == 7)                                  return HarmonicFunction::Dominant;
            if (offset == 5 || offset == 2)                   return HarmonicFunction::Subdominant;
            if (offset == 3 || offset == 4 || offset == 9)    return HarmonicFunction::TonicSubstitute;
            if (offset == 8 || offset == 10)                  return HarmonicFunction::SubdominantMinor;
            if (offset == 11 || offset == 1 || offset == 6)   return HarmonicFunction::Dominant;
            return HarmonicFunction::Subdominant;
        }

        std::string qualityFromTones (int third, int fifth, int seventh)
        {
            third = ((third % 12) + 12) % 12;
            fifth = ((fifth % 12) + 12) % 12;
            seventh = ((seventh % 12) + 12) % 12;

            bool minorTriad = false, dimTriad = false, augTriad = false, sus = false;
            std::string base;

            if (third == 4 && fifth == 7)       base = "";
            else if (third == 3 && fifth == 7)  { base = "m";   minorTriad = true; }
            else if (third == 3 && fifth == 6)  { base = "dim"; minorTriad = true; dimTriad = true; }
            else if (third == 4 && fifth == 6)  { base = "dim"; dimTriad = true; }
            else if (third == 4 && fifth == 8)  { base = "aug"; augTriad = true; }
            else if (third == 3 && fifth == 8)  { base = "aug"; augTriad = true; }
            else if (third == 5)                { base = "sus4"; sus = true; }
            else if (third == 2)                { base = "sus2"; sus = true; }
            else if (third == 3)                { base = "m"; minorTriad = true; }
            else                                base = "";

            if (sus)
                return (seventh == 10 && base == "sus4") ? "7sus4" : base;

            if (dimTriad)
            {
                if (seventh == 9)  return "dim7";
                if (seventh == 10) return "m7b5";
                return base;
            }

            if (minorTriad)
            {
                if (seventh == 10) return "m7";
                if (seventh == 11) return "mMaj7";
                if (seventh == 9)  return "dim7";
                return base;
            }

            if (augTriad)
            {
                if (seventh == 11) return "maj7#5";
                if (seventh == 10) return "7#5";
                return base;
            }

            if (seventh == 11) return "maj7";
            if (seventh == 10) return "7";
            if (seventh == 9)  return "6";
            return base;
        }

        std::map<std::string, ChordNode> buildBasic (const std::vector<int>& scale)
        {
            std::map<std::string, ChordNode> nodes;
            const int n = (int) scale.size();

            for (int i = 0; i < n; ++i)
            {
                const int r = noteAt (scale, i);
                const std::string q = qualityFromTones (noteAt (scale, i + 2) - r,
                                                        noteAt (scale, i + 4) - r,
                                                        noteAt (scale, i + 6) - r);
                const int offset = ((r % 12) + 12) % 12;
                const bool minorQ = isMinorSpec (q);

                ChordNode node;
                node.roman = romanForOffset (offset, minorQ) + suffixForQuality (q);
                node.rootOffset = offset;
                node.quality = q;
                node.fn = functionFor (offset, q);
                node.extensionLevel = (q == "maj7" || q == "m7" || q == "7" || q == "m7b5"
                                       || q == "dim7" || q == "mMaj7" || q == "6" || q == "m6"
                                       || q == "7sus4" || q == "7#5" || q == "maj7#5") ? 2 : 1;
                nodes[node.roman] = node;
            }

            return nodes;
        }

        void addChromatics (std::map<std::string, ChordNode>& nodes)
        {
            std::vector<ChordNode> dominants;

            for (const auto& kv : nodes)
                if (isDominantQuality (kv.second.quality))
                    dominants.push_back (kv.second);

            for (const auto& dom : dominants)
            {
                ChordNode sub = dom;
                sub.roman = "sub(" + dom.roman + ")";
                sub.rootOffset = ((dom.rootOffset + 6) % 12 + 12) % 12;
                sub.fn = HarmonicFunction::Dominant;

                if (nodes.find (sub.roman) == nodes.end())
                    nodes[sub.roman] = sub;
            }

            std::vector<ChordNode> targets;

            for (const auto& kv : nodes)
            {
                const auto& n = kv.second;

                if (n.isSecondaryDominant || n.roman.rfind ("sub(", 0) == 0)
                    continue;

                if (n.fn == HarmonicFunction::Tonic || n.fn == HarmonicFunction::Subdominant
                    || n.fn == HarmonicFunction::TonicSubstitute)
                    targets.push_back (n);
            }

            for (const auto& t : targets)
            {
                ChordNode sd;
                sd.roman = "V7/" + t.roman;
                sd.rootOffset = ((t.rootOffset + 7) % 12 + 12) % 12;
                sd.quality = "7";
                sd.fn = HarmonicFunction::Dominant;
                sd.isSecondaryDominant = true;
                sd.extensionLevel = 2;
                nodes[sd.roman] = sd;
            }
        }

        // Keep only chords whose tones all lie in the scale. Non-heptatonic
        // scales (pentatonic, blues, symmetric, exotic) stack scale-thirds that
        // can name a quality whose standard intervals fall outside the scale --
        // e.g. a sus4 introducing the 7th degree -- so the derived chord sounds
        // out of key. A usable in-scale vocabulary is preferred over a "pure"
        // but empty one, so the unfiltered set is kept when filtering would
        // leave too little.
        std::map<std::string, ChordNode> dropOutOfScale (const std::map<std::string, ChordNode>& in,
                                                         const std::vector<int>& scale)
        {
            auto inScale = [&scale] (int pc)
            {
                const int p = ((pc % 12) + 12) % 12;
                return std::find (scale.begin(), scale.end(), p) != scale.end();
            };

            std::map<std::string, ChordNode> kept;
            const ChordNode* tonic = nullptr;

            for (const auto& kv : in)
            {
                if (kv.second.fn == HarmonicFunction::Tonic && tonic == nullptr)
                    tonic = &kv.second;

                std::vector<int> iv;

                if (! chordQualityIntervals (kv.second.quality, iv))
                {
                    kept[kv.first] = kv.second;
                    continue;
                }

                bool ok = true;

                for (int t : iv)
                    if (! inScale (kv.second.rootOffset + t)) { ok = false; break; }

                if (ok)
                    kept[kv.first] = kv.second;
            }

            const bool hasTonic = std::any_of (kept.begin(), kept.end(),
                [] (const auto& kv) { return kv.second.fn == HarmonicFunction::Tonic; });

            if (! hasTonic && tonic != nullptr)
                kept[tonic->roman] = *tonic;

            return kept.size() >= 3 ? kept : in;
        }
    }

    const std::map<std::string, ChordNode>& nodeSetForScale (const std::string& scaleId)
    {
        static std::map<std::string, std::map<std::string, ChordNode>> cache;

        if (scaleId == "major")
            return nodeSet();

        const auto it = cache.find (scaleId);

        if (it != cache.end())
            return it->second;

        const auto intervals = scaleIntervalsOrMajor (scaleId);
        auto nodes = buildBasic (intervals);

        // Only the natural-minor *modes* borrow the harmonic-minor leading tone
        // to complete V7 / vii. The old substring match on "minor" also caught
        // minorPentatonic and minorBlues and mixed a full harmonic-minor chord
        // set (with the raised 7th) into a five-note scale.
        const bool naturalMinorMode = scaleId == "minor" || scaleId == "aeolian"
                                   || scaleId == "dorian" || scaleId == "phrygian"
                                   || scaleId == "locrian";

        if (naturalMinorMode)
            for (const auto& kv : buildBasic ({ 0, 2, 3, 5, 7, 8, 11 }))
                if (nodes.find (kv.first) == nodes.end())
                    nodes[kv.first] = kv.second;

        // Secondary dominants and tritone subs are functional devices that need a
        // diatonic, heptatonic scale; adding them to a pentatonic/blues/symmetric
        // set manufactures out-of-key roots.
        if (intervals.size() == 7)
            addChromatics (nodes);
        else
            nodes = dropOutOfScale (nodes, intervals);

        return cache.emplace (scaleId, std::move (nodes)).first->second;
    }

    std::vector<const ChordNode*> nodesForComplexityForScale (int complexity, const std::string& scaleId)
    {
        const int maxLevel = complexity <= 1 ? 1 : (complexity == 2 ? 2 : 4);
        std::vector<const ChordNode*> out;

        for (const auto& kv : nodeSetForScale (scaleId))
            if (kv.second.extensionLevel <= maxLevel)
                out.push_back (&kv.second);

        if (out.empty())
            for (const auto& kv : nodeSetForScale (scaleId))
                out.push_back (&kv.second);

        return out;
    }

    const ChordNode* findNodeIn (const std::map<std::string, ChordNode>& nodes, const std::string& roman)
    {
        const auto it = nodes.find (roman);
        return it != nodes.end() ? &it->second : nullptr;
    }

    const ChordNode* tonicNode (const std::map<std::string, ChordNode>& nodes)
    {
        if (nodes.empty())
            return nullptr;

        const ChordNode* best = nullptr;

        for (const auto& kv : nodes)
        {
            if (kv.second.rootOffset != 0 || kv.second.isSecondaryDominant || kv.second.isBorrowed)
                continue;

            if (best == nullptr || kv.second.extensionLevel < best->extensionLevel)
                best = &kv.second;
        }

        return best != nullptr ? best : &nodes.begin()->second;
    }
}
