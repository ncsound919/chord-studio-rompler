#include "Reharm.h"

namespace cs
{
    namespace
    {
        const ChordNode* findByOffsetQuality (const std::map<std::string, ChordNode>& nodes,
                                              int offset, const std::string& quality)
        {
            for (const auto& kv : nodes)
                if (kv.second.rootOffset == offset && kv.second.quality == quality)
                    return &kv.second;

            return nullptr;
        }

        const ChordNode* findAny (const std::map<std::string, ChordNode>& nodes,
                                  int offset, std::initializer_list<const char*> qualities)
        {
            for (const auto* q : qualities)
                if (const auto* n = findByOffsetQuality (nodes, offset, q))
                    return n;

            return nullptr;
        }

        int wrap12 (int v) { return ((v % 12) + 12) % 12; }

        // Collects the output while remembering which input slot each chord
        // belongs to and whether the strategy added it.
        struct Emitter
        {
            std::vector<ReharmedChord> out;

            void primary (const ChordNode& n, std::size_t origin)
            {
                out.push_back ({ n, origin, false });
            }

            void insert (const ChordNode& n, std::size_t origin)
            {
                out.push_back ({ n, origin, true });
            }
        };

        // A passing diminished seventh between two roots. Built here rather than
        // looked up: the functional node set carries no dim7 quality at all
        // (vii appears only as `dim` and `m7b5`), so a lookup can never succeed.
        ChordNode passingDiminished (int rootOffset, const ChordNode& target)
        {
            ChordNode d;
            d.roman = "dim7/" + target.roman;
            d.rootOffset = wrap12 (rootOffset);
            d.quality = "dim7";
            d.fn = HarmonicFunction::Dominant;
            d.extensionLevel = 4;
            return d;
        }
    }

    std::vector<ReharmedChord> reharmonizeMapped (const std::vector<ChordNode>& progression,
                                                  ReharmStrategy strategy,
                                                  const std::string& scaleId)
    {
        Emitter e;
        const auto& nodes = nodeSetForScale (scaleId);

        switch (strategy)
        {
            case ReharmStrategy::Identity:
                for (std::size_t i = 0; i < progression.size(); ++i)
                    e.primary (progression[i], i);
                return e.out;

            case ReharmStrategy::TritoneSub:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& n = progression[i];
                    e.primary (isDominantQuality (n.quality) ? tritoneSubOf (n) : n, i);
                }
                return e.out;

            case ReharmStrategy::TritoneSd:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& n = progression[i];

                    if (isDominantQuality (n.quality))
                    {
                        ChordNode s = n;
                        s.roman = n.roman.rfind ("sub(", 0) == 0 ? n.roman : "sub(" + n.roman + ")";
                        s.rootOffset = wrap12 (n.rootOffset + 6);
                        s.fn = HarmonicFunction::Dominant;
                        s.isSecondaryDominant = true;
                        e.primary (s, i);
                    }
                    else
                    {
                        e.primary (n, i);
                    }
                }
                return e.out;

            case ReharmStrategy::SecondaryDominant:
            {
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& cur = progression[i];
                    const bool hasNext = i + 1 < progression.size();

                    if (hasNext)
                    {
                        const auto& next = progression[i + 1];
                        const bool stable = ! next.isSecondaryDominant
                                         && (next.fn == HarmonicFunction::Tonic
                                             || next.fn == HarmonicFunction::Subdominant
                                             || next.fn == HarmonicFunction::TonicSubstitute);

                        if (stable)
                        {
                            // The approach dominant stands in for `cur`'s slot.
                            e.primary (secondaryDominantOf (next, true), i);
                            e.primary (next, i + 1);
                            ++i;
                            continue;
                        }
                    }

                    e.primary (cur, i);
                }
                return e.out;
            }

            case ReharmStrategy::Extension:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    ChordNode ext = progression[i];
                    const std::string& q = progression[i].quality;

                    if (q == "")          { ext.quality = (ext.fn == HarmonicFunction::Dominant) ? "7" : "maj7"; ext.extensionLevel = 2; }
                    else if (q == "m")    { ext.quality = "m7";    ext.extensionLevel = 2; }
                    else if (q == "maj7") { ext.quality = "maj9";  ext.extensionLevel = 3; }
                    else if (q == "m7")   { ext.quality = "m9";    ext.extensionLevel = 3; }
                    else if (q == "7")    { ext.quality = "9";     ext.extensionLevel = 3; }
                    else if (q == "maj9") { ext.quality = "maj13"; ext.extensionLevel = 4; }
                    else if (q == "m9")   { ext.quality = "m11";   ext.extensionLevel = 4; }
                    else if (q == "9")    { ext.quality = "13";    ext.extensionLevel = 4; }

                    e.primary (ext, i);
                }
                return e.out;

            case ReharmStrategy::ModalInterchange:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& n = progression[i];
                    const ChordNode* borrowed = nullptr;

                    if (n.roman == "I")        borrowed = findAny (nodes, 0, { "m7", "m" });
                    else if (n.roman == "IV")  borrowed = findAny (nodes, 5, { "m7", "m" });
                    else if (n.roman == "V" || n.roman == "V7") borrowed = findAny (nodes, 10, { "13", "7" });
                    else if (n.roman == "vi")  borrowed = findAny (nodes, 8, { "maj7" });
                    else if (n.roman == "iii") borrowed = findAny (nodes, 3, { "maj7" });

                    e.primary (borrowed != nullptr ? *borrowed : n, i);
                }
                return e.out;

            case ReharmStrategy::ChromaticApproach:
            {
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& target = progression[i];

                    if (target.fn == HarmonicFunction::Tonic || target.fn == HarmonicFunction::Subdominant)
                    {
                        ChordNode approach;
                        approach.roman = "bII7/" + target.roman;
                        approach.rootOffset = wrap12 (target.rootOffset + 1);
                        approach.quality = "7";
                        approach.fn = HarmonicFunction::Dominant;
                        approach.isSecondaryDominant = true;
                        approach.extensionLevel = 2;
                        e.insert (approach, i);
                    }

                    e.primary (target, i);
                }
                return e.out;
            }

            case ReharmStrategy::DiatonicPassing:
            {
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    e.primary (progression[i], i);

                    if (i + 1 >= progression.size())
                        continue;

                    const auto& a = progression[i];
                    const auto& b = progression[i + 1];
                    const int diff = wrap12 (b.rootOffset - a.rootOffset);

                    if (diff == 3 || diff == 4)
                    {
                        const int off = wrap12 (a.rootOffset + (diff == 4 ? 2 : 1));

                        if (const auto* p = findAny (nodes, off, { "m7", "m", "" }))
                            if (! p->isSecondaryDominant)
                                e.insert (*p, i);
                    }
                    else if (diff == 8 || diff == 9)
                    {
                        const int off = wrap12 (a.rootOffset - (diff == 8 ? 2 : 1));

                        if (const auto* p = findAny (nodes, off, { "m7", "m", "" }))
                            if (! p->isSecondaryDominant)
                                e.insert (*p, i);
                    }
                }
                return e.out;
            }

            case ReharmStrategy::DiminishedPassing:
            {
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    e.primary (progression[i], i);

                    if (i + 1 >= progression.size())
                        continue;

                    const auto& a = progression[i];
                    const auto& b = progression[i + 1];
                    const int diff = wrap12 (b.rootOffset - a.rootOffset);

                    if (diff == 2 || diff == 10)
                        e.insert (passingDiminished (a.rootOffset + (diff == 2 ? 1 : -1), b), i);
                }
                return e.out;
            }

            case ReharmStrategy::Backdoor:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& n = progression[i];

                    if (isDominantQuality (n.quality) && n.fn == HarmonicFunction::Dominant)
                    {
                        if (const auto* bd = findNodeIn (nodes, "bVII13"))
                            e.primary (*bd, i);
                        else
                            e.primary (n, i);
                    }
                    else
                    {
                        e.primary (n, i);
                    }
                }
                return e.out;

            case ReharmStrategy::NegativeHarmony:
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& n = progression[i];
                    ChordNode neg = n;
                    neg.rootOffset = wrap12 (5 - n.rootOffset);

                    if (n.quality == "maj7")      neg.quality = "m7";
                    else if (n.quality == "m7")   neg.quality = "maj7";
                    else if (n.quality == "maj9") neg.quality = "m9";
                    else if (n.quality == "m9")   neg.quality = "maj9";

                    neg.roman = "neg(" + n.roman + ")";
                    e.primary (neg, i);
                }
                return e.out;

            case ReharmStrategy::IiVExpansion:
            {
                for (std::size_t i = 0; i < progression.size(); ++i)
                {
                    const auto& cur = progression[i];
                    const bool hasNext = i + 1 < progression.size();

                    if (hasNext)
                    {
                        const auto& next = progression[i + 1];
                        const bool stable = ! next.isSecondaryDominant
                                         && (next.fn == HarmonicFunction::Tonic
                                             || next.fn == HarmonicFunction::Subdominant
                                             || next.fn == HarmonicFunction::TonicSubstitute);

                        if (stable)
                        {
                            const bool minor = next.quality.rfind ("m", 0) == 0
                                            && next.quality.rfind ("maj", 0) != 0;
                            const int iiOff = wrap12 (next.rootOffset + 2);
                            const int vOff = wrap12 (next.rootOffset + 7);

                            const auto* ii = findByOffsetQuality (nodes, iiOff, minor ? "m7b5" : "m7");
                            const auto* v = findByOffsetQuality (nodes, vOff, minor ? "7b9" : "7");

                            // The V stands in for `cur`'s slot; the ii is the
                            // addition, so it is the one to drop if space is tight.
                            if (ii != nullptr)
                                e.insert (*ii, i);

                            if (v != nullptr)
                                e.primary (*v, i);
                            else
                                e.primary (cur, i);

                            e.primary (next, i + 1);
                            ++i;
                            continue;
                        }
                    }

                    e.primary (cur, i);
                }
                return e.out;
            }
        }

        for (std::size_t i = 0; i < progression.size(); ++i)
            e.primary (progression[i], i);

        return e.out;
    }

    std::vector<ChordNode> reharmonize (const std::vector<ChordNode>& progression,
                                        ReharmStrategy strategy,
                                        const std::string& scaleId)
    {
        std::vector<ChordNode> out;

        for (const auto& entry : reharmonizeMapped (progression, strategy, scaleId))
            out.push_back (entry.chord);

        return out;
    }
}
