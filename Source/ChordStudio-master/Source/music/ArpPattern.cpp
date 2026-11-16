#include "ArpPattern.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace cs
{
    namespace
    {
        int positiveMod (int v, int m)
        {
            if (m <= 0)
                return 0;

            return ((v % m) + m) % m;
        }

        std::vector<int> expandOctaves (const std::vector<int>& base, int octaves)
        {
            std::vector<int> out;
            out.reserve (base.size() * (size_t) std::max (1, octaves));

            for (int o = 0; o < octaves; ++o)
                for (int n : base)
                    out.push_back (n + 12 * o);

            return out;
        }

        std::vector<ArpStep> cycleFromPitches (const std::vector<int>& pitches)
        {
            std::vector<ArpStep> steps;
            steps.reserve (pitches.size());

            for (int n : pitches)
            {
                ArpStep s;
                s.notes.push_back (n);
                steps.push_back (std::move (s));
            }

            return steps;
        }
    }

    const char* arpActionId (ArpAction action)
    {
        switch (action)
        {
            case ArpAction::Arp:     return "arp";
            case ArpAction::Rhythm:  return "rhythm";
            case ArpAction::Pattern: return "pattern";
        }
        return "arp";
    }

    const char* arpTypeId (ArpType type)
    {
        switch (type)
        {
            case ArpType::Up:    return "up";
            case ArpType::Down:  return "down";
            case ArpType::Incl:  return "incl";
            case ArpType::Excl:  return "excl";
            case ArpType::Rand:  return "rand";
            case ArpType::Order: return "order";
            case ArpType::Chord: return "chord";
        }
        return "up";
    }

    const char* arpTypeName (ArpType type)
    {
        switch (type)
        {
            case ArpType::Up:    return "Up";
            case ArpType::Down:  return "Down";
            case ArpType::Incl:  return "Incl";
            case ArpType::Excl:  return "Excl";
            case ArpType::Rand:  return "Rand";
            case ArpType::Order: return "Order";
            case ArpType::Chord: return "Chord";
        }
        return "Up";
    }

    ArpType arpTypeFromId (const std::string& id)
    {
        if (id == "down")  return ArpType::Down;
        if (id == "incl")  return ArpType::Incl;
        if (id == "excl")  return ArpType::Excl;
        if (id == "rand")  return ArpType::Rand;
        if (id == "order") return ArpType::Order;
        if (id == "chord") return ArpType::Chord;
        return ArpType::Up;
    }

    const char* arpDivisionId (ArpDivision division)
    {
        switch (division)
        {
            case ArpDivision::Quarter:           return "1/4";
            case ArpDivision::Eighth:            return "1/8";
            case ArpDivision::Sixteenth:         return "1/16";
            case ArpDivision::EighthTriplet:     return "1/8T";
            case ArpDivision::SixteenthTriplet:  return "1/16T";
        }
        return "1/16";
    }

    const char* arpDivisionName (ArpDivision division)
    {
        switch (division)
        {
            case ArpDivision::Quarter:           return "1/4";
            case ArpDivision::Eighth:            return "1/8";
            case ArpDivision::Sixteenth:         return "1/16";
            case ArpDivision::EighthTriplet:     return "1/8T";
            case ArpDivision::SixteenthTriplet:  return "1/16T";
        }
        return "1/16";
    }

    ArpDivision arpDivisionFromId (const std::string& id)
    {
        if (id == "1/4")   return ArpDivision::Quarter;
        if (id == "1/8")   return ArpDivision::Eighth;
        if (id == "1/16")  return ArpDivision::Sixteenth;
        if (id == "1/8T")  return ArpDivision::EighthTriplet;
        if (id == "1/16T") return ArpDivision::SixteenthTriplet;
        return ArpDivision::Sixteenth;
    }

    double arpDivisionBeats (ArpDivision division)
    {
        switch (division)
        {
            case ArpDivision::Quarter:           return 1.0;
            case ArpDivision::Eighth:            return 0.5;
            case ArpDivision::Sixteenth:         return 0.25;
            case ArpDivision::EighthTriplet:     return 1.0 / 3.0;
            case ArpDivision::SixteenthTriplet:  return 1.0 / 6.0;
        }
        return 0.25;
    }

    const ArpStep& ArpPattern::at (int index) const
    {
        static const ArpStep emptyStep;
        const int n = length();

        if (n <= 0)
            return emptyStep;

        return steps[(size_t) positiveMod (index, n)];
    }

    ArpPattern buildArpPattern (const std::vector<int>& heldNotes,
                                ArpType type,
                                int octaves,
                                int variation,
                                int patternLength,
                                unsigned seed)
    {
        ArpPattern pattern;

        if (heldNotes.empty())
            return pattern;

        octaves = std::max (1, std::min (4, octaves));

        // Chord is a single simultaneous step, so octaves/variation have no
        // ordering to work on. Everything else builds a one-cycle ordering.
        if (type == ArpType::Chord)
        {
            ArpStep s;
            s.notes = expandOctaves (heldNotes, octaves);
            pattern.steps.push_back (std::move (s));
            return pattern;
        }

        std::vector<ArpStep> cycle;

        if (type == ArpType::Order)
        {
            // As-played, octave by octave. No sorting: the performance order is
            // the point.
            cycle = cycleFromPitches (expandOctaves (heldNotes, octaves));
        }
        else
        {
            std::vector<int> base = heldNotes;
            std::sort (base.begin(), base.end());

            std::vector<int> asc = expandOctaves (base, octaves);
            std::vector<int> desc (asc.rbegin(), asc.rend());

            std::vector<int> pitches;

            switch (type)
            {
                case ArpType::Up:
                    pitches = asc;
                    break;

                case ArpType::Down:
                    pitches = desc;
                    break;

                case ArpType::Incl:
                    // Up then down, both endpoints retriggered.
                    pitches = asc;
                    pitches.insert (pitches.end(), desc.begin(), desc.end());
                    break;

                case ArpType::Excl:
                {
                    // Up then down, endpoints not retriggered: drop the top
                    // (desc.front()) and the bottom (desc.back()).
                    pitches = asc;

                    if (desc.size() > 2)
                        pitches.insert (pitches.end(), desc.begin() + 1, desc.end() - 1);

                    break;
                }

                case ArpType::Rand:
                {
                    pitches = asc;
                    std::mt19937 rng (seed != 0 ? seed : 2166136261u);
                    std::shuffle (pitches.begin(), pitches.end(), rng);
                    break;
                }

                case ArpType::Order:
                case ArpType::Chord:
                    break;   // handled above / never reached
            }

            cycle = cycleFromPitches (pitches);
        }

        const int cycleLen = (int) cycle.size();

        if (cycleLen > 0 && variation != 0)
        {
            const int rot = positiveMod (variation, cycleLen);
            std::rotate (cycle.begin(), cycle.begin() + rot, cycle.end());
        }

        // patternLength tiles the natural cycle to an explicit loop length (so
        // e.g. a 4-note Incl can drive a 16-step pattern) or trims it.
        if (patternLength > 0 && cycleLen > 0)
        {
            const int target = std::min (patternLength, 128);
            std::vector<ArpStep> tiled;
            tiled.reserve ((size_t) target);

            for (int i = 0; i < target; ++i)
                tiled.push_back (cycle[(size_t) (i % cycleLen)]);

            pattern.steps = std::move (tiled);
        }
        else
        {
            pattern.steps = std::move (cycle);
        }

        return pattern;
    }

    ArpPattern buildArpPattern (const std::vector<int>& heldNotes,
                                const ArpSettings& settings,
                                unsigned seed)
    {
        return buildArpPattern (heldNotes,
                                settings.type,
                                settings.octaves,
                                settings.variation,
                                settings.patternLength,
                                seed);
    }
}
