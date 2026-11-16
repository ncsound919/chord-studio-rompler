#include "PadPerform.h"

#include "chords/Scale.h"

#include <cctype>

namespace cs
{
    namespace
    {
        int clampInt (int v, int lo, int hi)
        {
            return v < lo ? lo : (v > hi ? hi : v);
        }

        struct NamedQuality { PadChordQuality quality; const char* name; int intervals[5]; int count; };

        // The chord menu offered by MPC's Chromatic-Chords mode. Interval sets
        // are mathematical facts.
        const NamedQuality kQualities[] = {
            { PadChordQuality::Major,       "Major",       { 0, 4, 7, -1, -1 }, 3 },
            { PadChordQuality::Minor,       "Minor",       { 0, 3, 7, -1, -1 }, 3 },
            { PadChordQuality::Dominant7,   "Dominant7",   { 0, 4, 7, 10, -1 }, 4 },
            { PadChordQuality::Major7,      "Major7",      { 0, 4, 7, 11, -1 }, 4 },
            { PadChordQuality::Minor7,      "Minor7",      { 0, 3, 7, 10, -1 }, 4 },
            { PadChordQuality::Sus2,        "Sus2",        { 0, 2, 7, -1, -1 }, 3 },
            { PadChordQuality::Sus4,        "Sus4",        { 0, 5, 7, -1, -1 }, 3 },
            { PadChordQuality::Diminished,  "Diminished",  { 0, 3, 6, -1, -1 }, 3 },
            { PadChordQuality::Augmented,   "Augmented",   { 0, 4, 8, -1, -1 }, 3 },
            { PadChordQuality::Major6,      "Major6",      { 0, 4, 7, 9, -1 }, 4 },
            { PadChordQuality::Minor6,      "Minor6",      { 0, 3, 7, 9, -1 }, 4 },
            { PadChordQuality::Major9,      "Major9",      { 0, 4, 7, 11, 14 }, 5 },
            { PadChordQuality::Minor9,      "Minor9",      { 0, 3, 7, 10, 14 }, 5 },
            { PadChordQuality::Dominant9,   "Dominant9",   { 0, 4, 7, 10, 14 }, 5 },
        };

        const NamedQuality* findQuality (PadChordQuality q)
        {
            for (const auto& nq : kQualities)
                if (nq.quality == q)
                    return &nq;

            return &kQualities[0];
        }

        struct NamedType { PadPerformType type; const char* name; };

        const NamedType kTypes[] = {
            { PadPerformType::Chromatic,       "Chromatic" },
            { PadPerformType::Notes,           "Notes" },
            { PadPerformType::Chords,          "Chords" },
            { PadPerformType::ChromaticChords, "ChromaticChords" },
            { PadPerformType::Progressions,    "Progressions" },
            { PadPerformType::Custom,          "Custom" },
        };
    }

    std::vector<int> padChordQualityIntervals (PadChordQuality quality)
    {
        const auto* nq = findQuality (quality);
        std::vector<int> out;
        out.reserve ((size_t) nq->count);

        for (int i = 0; i < nq->count; ++i)
            out.push_back (nq->intervals[i]);

        return out;
    }

    const char* padPerformTypeName (PadPerformType type)
    {
        for (const auto& nt : kTypes)
            if (nt.type == type)
                return nt.name;

        return kTypes[0].name;
    }

    PadPerformType padPerformTypeFromName (const std::string& name, PadPerformType fallback)
    {
        for (const auto& nt : kTypes)
        {
            std::string lhs (nt.name);
            std::string rhs = name;

            for (auto& c : lhs) c = (char) std::tolower ((unsigned char) c);
            for (auto& c : rhs) c = (char) std::tolower ((unsigned char) c);

            if (lhs == rhs)
                return nt.type;
        }

        return fallback;
    }

    const char* padChordQualityName (PadChordQuality quality)
    {
        return findQuality (quality)->name;
    }

    PadChordQuality padChordQualityFromName (const std::string& name, PadChordQuality fallback)
    {
        for (const auto& nq : kQualities)
        {
            std::string lhs (nq.name);
            std::string rhs = name;

            for (auto& c : lhs) c = (char) std::tolower ((unsigned char) c);
            for (auto& c : rhs) c = (char) std::tolower ((unsigned char) c);

            if (lhs == rhs)
                return nq.quality;
        }

        return fallback;
    }

    std::vector<int> padPerformNotes (const PadPerformSettings& settings,
                                      const PadPerformContext& context,
                                      int padIndex,
                                      int padCount)
    {
        if (padIndex < 0 || padCount <= 0)
            return {};

        const int rootPc = (settings.baseNotePc >= 0 && settings.baseNotePc <= 11)
                               ? settings.baseNotePc
                               : context.keyPc;

        const std::string scaleId = settings.scaleId.empty() ? context.scaleId : settings.scaleId;

        const int startOctave = clampInt (settings.startOctave, -2, 2);
        const int rootMidi = 60 + rootPc + 12 * startOctave;

        // Bank behaviour: Continue lets the mapping run on across the four
        // 16-pad banks; Reset restarts it at the top of every bank.
        const int mapped = settings.bankBehaviour == 1 ? (padIndex % 16) : padIndex;

        auto intervals = scaleIntervalsOrMajor (scaleId);

        if (intervals.empty())
            intervals = { 0, 2, 4, 5, 7, 9, 11 };

        const int size = (int) intervals.size();

        switch (settings.type)
        {
            case PadPerformType::Chromatic:
                return { rootMidi + mapped };

            case PadPerformType::Notes:
            {
                const int note = rootMidi + intervals[(size_t) (mapped % size)] + 12 * (mapped / size);
                return { note };
            }

            case PadPerformType::Chords:
            {
                const int degree = mapped % size;
                const int count = 3 + clampInt (settings.scaleBasedChord, 0, 2);
                std::vector<int> notes;
                notes.reserve ((size_t) count);

                for (int k = 0; k < count; ++k)
                {
                    const int d = degree + k * 2;
                    notes.push_back (rootMidi + intervals[(size_t) (d % size)] + 12 * (d / size));
                }

                return notes;
            }

            case PadPerformType::ChromaticChords:
            {
                const int degree = mapped % size;
                const int root = rootMidi + intervals[(size_t) (degree % size)] + 12 * (degree / size);
                auto quality = padChordQualityIntervals (settings.chromaticChord);
                std::vector<int> notes;
                notes.reserve (quality.size());

                for (int i : quality)
                    notes.push_back (root + i);

                return notes;
            }

            case PadPerformType::Progressions:
            case PadPerformType::Custom:
            default:
                return {}; // resolved by the caller
        }
    }
}
