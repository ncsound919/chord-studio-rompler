#include "Voicing.h"

#include <cstdlib>

#include <algorithm>
#include <cstddef>
#include <cmath>

namespace cs
{
    static int positiveMod (int v, int m) { return ((v % m) + m) % m; }

    const char* voicingStyleId (VoicingStyle style)
    {
        switch (style)
        {
            case VoicingStyle::Close:    return "close";
            case VoicingStyle::Drop2:    return "drop2";
            case VoicingStyle::Drop3:    return "drop3";
            case VoicingStyle::Rootless: return "rootless";
            case VoicingStyle::Spread:   return "spread";
        }

        return "close";
    }

    bool voicingStyleFromId (const std::string& id, VoicingStyle& out)
    {
        if (id == "close")    { out = VoicingStyle::Close;    return true; }
        if (id == "drop2")    { out = VoicingStyle::Drop2;    return true; }
        if (id == "drop3")    { out = VoicingStyle::Drop3;    return true; }
        if (id == "rootless") { out = VoicingStyle::Rootless; return true; }
        if (id == "spread")   { out = VoicingStyle::Spread;   return true; }

        return false;
    }

    VoicingStyle pickVoicingStyle (const std::vector<std::pair<std::string, double>>& blend,
                                   VoicingStyle fallback, std::mt19937& rng)
    {
        if (blend.empty())
            return fallback;

        double total = 0.0;

        for (const auto& b : blend)
            total += std::max (0.0, b.second);

        if (total <= 0.0)
            return fallback;

        std::uniform_real_distribution<double> dist (0.0, total);
        double roll = dist (rng);
        VoicingStyle last = fallback;
        bool matched = false;

        for (const auto& b : blend)
        {
            VoicingStyle style;

            if (! voicingStyleFromId (b.first, style))
                continue;

            last = style;
            matched = true;
            roll -= std::max (0.0, b.second);

            if (roll <= 0.0)
                return style;
        }

        return matched ? last : fallback;
    }

    static std::vector<int> buildClosePosition (const Chord& chord, int targetOctave)
    {
        const int rootMidi = midiForPitchClass (chord.rootPc, targetOctave);
        std::vector<int> notes;

        for (int iv : chord.intervals())
            notes.push_back (rootMidi + iv);

        std::sort (notes.begin(), notes.end());
        notes.erase (std::unique (notes.begin(), notes.end()), notes.end());
        return notes;
    }

    static std::vector<int> dropVoice (std::vector<int> notes, int indexFromTop)
    {
        if ((int) notes.size() < indexFromTop + 1)
            return notes;

        std::sort (notes.begin(), notes.end());
        const int idx = (int) notes.size() - 1 - indexFromTop;
        notes[(size_t) idx] -= 12;
        std::sort (notes.begin(), notes.end());
        return notes;
    }

    static std::vector<int> buildRootless (const Chord& chord, int targetOctave)
    {
        const auto ivs = chord.intervals();
        std::vector<int> kept;

        for (int iv : ivs)
            if (positiveMod (iv, 12) != 0)
                kept.push_back (iv);

        if (kept.empty())
            return buildClosePosition (chord, targetOctave);

        const int rootMidi = midiForPitchClass (chord.rootPc, targetOctave);
        std::vector<int> notes;

        for (int iv : kept)
            notes.push_back (rootMidi + iv);

        std::sort (notes.begin(), notes.end());
        notes.erase (std::unique (notes.begin(), notes.end()), notes.end());
        return notes;
    }

    static std::vector<int> buildSpread (const Chord& chord, int targetOctave)
    {
        auto close = buildClosePosition (chord, targetOctave);

        if ((int) close.size() < 3)
            return close;

        for (int i = 1; i < (int) close.size(); i += 2)
            close[(size_t) i] += 12;

        std::sort (close.begin(), close.end());
        return close;
    }

    static bool containsEssential (const Chord& chord, const std::vector<int>& notes)
    {
        const auto ess = chord.essentialIntervals();

        for (int iv : ess)
        {
            const int pc = positiveMod (chord.rootPc + iv, 12);
            bool found = false;

            for (int n : notes)
                if (positiveMod (n, 12) == pc)
                {
                    found = true;
                    break;
                }

            if (! found)
                return false;
        }

        return true;
    }

    namespace
    {
        // Low-interval limits: no seconds below G3 and no thirds below E3 in a
        // keys voicing (they turn to mud).
        bool muddy (const std::vector<int>& notes)
        {
            for (size_t k = 0; k + 1 < notes.size(); ++k)
            {
                const int gap = notes[k + 1] - notes[k];

                if ((notes[k] < 52 && gap <= 4) || (notes[k] < 55 && gap <= 2))
                    return true;
            }

            return false;
        }

        bool inKeysRange (const std::vector<int>& notes)
        {
            return ! notes.empty() && notes.front() >= 45 && notes.back() <= 88;
        }
    }

    std::vector<Voicing> generateVoicingCandidates (const Chord& chord, int targetOctave)
    {
        std::vector<Voicing> candidates;

        auto push = [&] (std::vector<int> notes, VoicingStyle style)
        {
            std::sort (notes.begin(), notes.end());
            notes.erase (std::unique (notes.begin(), notes.end()), notes.end());

            if (notes.empty() || ! containsEssential (chord, notes))
                return;

            for (const auto& c : candidates)
                if (c.notes == notes)
                    return;

            Voicing v;
            v.notes = std::move (notes);
            v.style = style;
            v.rootPc = chord.rootPc;
            v.bassNote = v.notes.front();
            candidates.push_back (std::move (v));
        };

        // Root-position shapes first (the first-chord pick takes the first
        // Close candidate).
        const auto close = buildClosePosition (chord, targetOctave);
        std::vector<std::pair<std::vector<int>, VoicingStyle>> shapes;
        shapes.push_back ({ close, VoicingStyle::Close });

        if ((int) close.size() >= 4)
        {
            shapes.push_back ({ dropVoice (close, 1), VoicingStyle::Drop2 });
            shapes.push_back ({ dropVoice (close, 2), VoicingStyle::Drop3 });
        }

        shapes.push_back ({ buildRootless (chord, targetOctave), VoicingStyle::Rootless });
        shapes.push_back ({ buildSpread (chord, targetOctave), VoicingStyle::Spread });

        for (const auto& shape : shapes)
            push (shape.first, shape.second);

        // Inversions and octave placements of every shape, so voice leading
        // can keep the top voice moving by step. Root-anchored shapes alone
        // left the top voice jumping ~5 semitones per change.
        for (const auto& shape : shapes)
        {
            auto notes = shape.first;
            std::sort (notes.begin(), notes.end());

            for (size_t inv = 1; inv < notes.size(); ++inv)
            {
                std::vector<int> rotated = notes;

                for (size_t k = 0; k < inv; ++k)
                    rotated[k] += 12;

                std::sort (rotated.begin(), rotated.end());

                for (int shift : { 0, -12, 12 })
                {
                    std::vector<int> placed = rotated;

                    for (int& n : placed)
                        n += shift;

                    if (inKeysRange (placed) && ! muddy (placed))
                        push (placed, shape.second);
                }
            }
        }

        if (candidates.empty())
        {
            Voicing v;
            v.notes = close;
            v.rootPc = chord.rootPc;
            v.bassNote = close.empty() ? 60 : close.front();
            candidates.push_back (v);
        }

        return candidates;
    }

    double voiceLeadingCost (const std::vector<int>& previous, const std::vector<int>& next)
    {
        if (previous.empty() || next.empty())
            return 0.0;

        std::vector<int> a = previous, b = next;
        std::sort (a.begin(), a.end());
        std::sort (b.begin(), b.end());

        const std::size_t m = a.size();
        const std::size_t n = b.size();

        // Optimal non-crossing alignment of the two voicings, by DP over the
        // sorted notes. This replaces a greedy nearest-unclaimed pass that took
        // whichever pairing it reached first and could settle well above the
        // best one; the alignment here is exact, and O(m*n) on voicings that
        // never exceed a handful of notes.
        //
        // Crossings are excluded by construction rather than charged a flat
        // penalty afterwards: a monotonic alignment is what "voices move to the
        // nearest note without swapping places" actually means.
        //
        // A voice with no counterpart - the voicings differ in size, as
        // Rootless and Close do - costs kVoiceChange. The previous code instead
        // padded the shorter voicing by repeating its top note, which invented a
        // voice and then charged for moving it. Charging nothing would be just
        // as wrong in the other direction: fewer voices always means less total
        // motion, so free omissions would make thin voicings win by default.
        constexpr double kVoiceChange = 2.0;
        constexpr double kCommonToneBonus = 2.0;
        constexpr double kUnreachable = 1.0e12;

        std::vector<std::vector<double>> dp (m + 1, std::vector<double> (n + 1, kUnreachable));
        dp[0][0] = 0.0;

        for (std::size_t i = 0; i <= m; ++i)
        {
            for (std::size_t j = 0; j <= n; ++j)
            {
                const double here = dp[i][j];

                if (here >= kUnreachable)
                    continue;

                if (i < m && j < n)
                {
                    const double motion = std::abs ((double) (a[i] - b[j]));
                    const double bonus = (a[i] == b[j]) ? kCommonToneBonus : 0.0;
                    dp[i + 1][j + 1] = std::min (dp[i + 1][j + 1], here + motion - bonus);
                }

                if (i < m)
                    dp[i + 1][j] = std::min (dp[i + 1][j], here + kVoiceChange);

                if (j < n)
                    dp[i][j + 1] = std::min (dp[i][j + 1], here + kVoiceChange);
            }
        }

        return dp[m][n];
    }

    Voicing pickBestVoicing (const std::vector<Voicing>& candidates, const Voicing* previous)
    {
        return pickBestVoicing (candidates, previous, 0.0);
    }

    Voicing pickBestVoicing (const std::vector<Voicing>& candidates, const Voicing* previous,
                             double densityBias)
    {
        if (candidates.empty())
        {
            Voicing v;
            v.notes = { 60, 64, 67 };
            v.bassNote = 60;
            return v;
        }

        if (previous == nullptr)
        {
            // First chord: density == 0 keeps the historic Close preference;
            // sparse/dense personas tilt toward fewer/more notes.
            if (densityBias == 0.0)
            {
                for (const auto& c : candidates)
                    if (c.style == VoicingStyle::Close)
                        return c;

                return candidates.front();
            }

            const Voicing* best = &candidates.front();

            for (const auto& c : candidates)
            {
                const bool fewer = densityBias < 0.0
                    && (double) (int) c.notes.size() < (double) (int) best->notes.size();
                const bool more = densityBias > 0.0
                    && (double) (int) c.notes.size() > (double) (int) best->notes.size();

                if (fewer || more)
                    best = &c;
            }

            return *best;
        }

        const Voicing* best = &candidates.front();
        double bestCost = 1.0e12;

        for (const auto& c : candidates)
        {
            const double cost = voiceLeadingCost (previous->notes, c.notes)
                              + densityBias * (double) (int) c.notes.size();

            if (cost < bestCost)
            {
                bestCost = cost;
                best = &c;
            }
        }

        return *best;
    }

    BassMotion bassMotionFromId (const std::string& id)
    {
        if (id == "pedal")        return BassMotion::Pedal;
        if (id == "walk")         return BassMotion::Walk;
        if (id == "counterpoint") return BassMotion::Counterpoint;

        return BassMotion::Pocket;
    }

    BassNote generateBassNote (int rootPc, int nextRootPc, bool hasNext, int octave)
    {
        return generateBassNoteWithMotion (rootPc, nextRootPc, hasNext, BassMotion::Pocket, octave);
    }

    BassNote generateBassNoteWithMotion (int rootPc, int nextRootPc, bool hasNext,
                                         BassMotion motion, int octave)
    {
        BassNote note;
        note.midi = midiForPitchClass (rootPc, octave);
        note.role = BassNote::Role::Root;

        if (! hasNext || motion == BassMotion::Pedal)
            return note;

        const int nextRoot = midiForPitchClass (nextRootPc, octave);
        const int diff = nextRoot - note.midi;

        if (diff == 0)
            return note;

        if (motion == BassMotion::Walk || motion == BassMotion::Counterpoint)
        {
            // Chromatic approach into the next root, whatever the distance.
            note.pickup = nextRoot - (diff > 0 ? 1 : -1);
            note.pickupRole = motion == BassMotion::Walk ? BassNote::Role::Passing
                                                         : BassNote::Role::Approach;
            return note;
        }

        // Pocket: a step away gets a chromatic approach; a leap gets the fifth
        // (above or below, whichever sits nearer the next root).
        if (std::abs (diff) <= 2)
        {
            note.pickup = nextRoot - (diff > 0 ? 1 : -1);
            note.pickupRole = BassNote::Role::Approach;
            return note;
        }

        const int fifthUp = note.midi + 7;
        const int fifthDown = note.midi - 5;
        note.pickup = std::abs (fifthUp - nextRoot) <= std::abs (fifthDown - nextRoot) ? fifthUp : fifthDown;
        note.pickupRole = BassNote::Role::Fifth;
        return note;
    }
}
