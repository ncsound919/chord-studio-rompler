#include "ChordDetector.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>

namespace cs
{
    namespace
    {
        const char* const kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F",
                                             "F#", "G", "G#", "A", "A#", "B" };

        int pitchClass (int midi)
        {
            return ((midi % 12) + 12) % 12;
        }

        bool setContains (const std::vector<int>& pcs, int pc)
        {
            return std::find (pcs.begin(), pcs.end(), pc) != pcs.end();
        }

        std::vector<int> uniquePitchClasses (const std::vector<int>& midiNotes)
        {
            std::vector<int> pcs;

            for (int m : midiNotes)
            {
                const int pc = pitchClass (m);

                if (! setContains (pcs, pc))
                    pcs.push_back (pc);
            }

            return pcs;
        }

        struct ChordTemplate
        {
            const char* suffix;
            std::vector<int> intervals;
            int priority;      // lower wins ties
        };

        const std::vector<ChordTemplate>& chordTemplates()
        {
            static const std::vector<ChordTemplate> templates = {
                { "",      { 0, 4, 7 },       0 },
                { "m",     { 0, 3, 7 },       0 },
                { "maj7",  { 0, 4, 7, 11 },   0 },
                { "m7",    { 0, 3, 7, 10 },   0 },
                { "7",     { 0, 4, 7, 10 },   0 },
                { "6",     { 0, 4, 7, 9 },    1 },
                { "m6",    { 0, 3, 7, 9 },    1 },
                { "dim",   { 0, 3, 6 },       2 },
                { "aug",   { 0, 4, 8 },       2 },
                { "sus2",  { 0, 2, 7 },       1 },
                { "sus4",  { 0, 5, 7 },       1 },
                { "m7b5",  { 0, 3, 6, 10 },   1 },
                { "dim7",  { 0, 3, 6, 9 },    1 },
                { "7sus4", { 0, 5, 7, 10 },   2 },
                { "maj9",  { 0, 2, 4, 7, 11 }, 1 },
                { "m9",    { 0, 2, 3, 7, 10 }, 1 },
                { "9",     { 0, 2, 4, 7, 10 }, 1 },
                { "add9",  { 0, 2, 4, 7 },    2 },
            };

            return templates;
        }

        double pearson (const std::array<double, 12>& a, const std::array<double, 12>& b)
        {
            double ma = 0.0, mb = 0.0;

            for (int i = 0; i < 12; ++i) { ma += a[(size_t) i]; mb += b[(size_t) i]; }
            ma /= 12.0; mb /= 12.0;

            double num = 0.0, da = 0.0, db = 0.0;

            for (int i = 0; i < 12; ++i)
            {
                const double x = a[(size_t) i] - ma;
                const double y = b[(size_t) i] - mb;
                num += x * y; da += x * x; db += y * y;
            }

            const double den = std::sqrt (da * db);
            return den > 1e-12 ? num / den : 0.0;
        }

        // Krumhansl-Kessler key profiles.
        const std::array<double, 12> kMajorProfile = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
                                                       2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        const std::array<double, 12> kMinorProfile = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
                                                       2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        void rotateTowards (const std::array<double, 12>& profile, int tonic,
                            std::array<double, 12>& out)
        {
            for (int i = 0; i < 12; ++i)
                out[(size_t) i] = profile[(size_t) ((i - tonic + 12) % 12)];
        }
    }

    std::string detectChordSymbol (const std::vector<int>& midiNotes)
    {
        if (midiNotes.empty())
            return {};

        int lowest = midiNotes[0];
        for (int m : midiNotes)
            lowest = std::min (lowest, m);

        const auto pcs = uniquePitchClasses (midiNotes);

        if (pcs.empty())
            return {};

        if (pcs.size() == 1)
            return std::string (kNoteNames[pcs[0]]);

        if (pcs.size() == 2)
        {
            const int diff = (pcs[1] - pcs[0] + 12) % 12;
            return std::string (kNoteNames[pcs[0]]) + (diff == 7 ? "5" : "");
        }

        struct Best { int score = INT_MIN; int root = -1; int tmpl = -1; };
        Best best;
        const auto& templates = chordTemplates();

        for (int root = 0; root < 12; ++root)
        {
            for (int ti = 0; ti < (int) templates.size(); ++ti)
            {
                const auto& t = templates[(size_t) ti];
                int matched = 0;

                for (int iv : t.intervals)
                    if (setContains (pcs, (root + iv) % 12))
                        ++matched;

                if (matched < 2)
                    continue;

                const int missing = (int) t.intervals.size() - matched;
                const bool rootIn = setContains (pcs, root);
                const int extra = (int) pcs.size() - matched;
                const int score = matched * 10 - missing * 6 - extra * 5 - (rootIn ? 0 : 8);

                const bool better = score > best.score
                                    || (score == best.score && best.tmpl >= 0
                                        && t.priority < templates[(size_t) best.tmpl].priority);

                if (better)
                    best = { score, root, ti };
            }
        }

        if (best.root < 0)
            return std::string (kNoteNames[pitchClass (lowest)]);

        std::string symbol = std::string (kNoteNames[best.root])
                                 + templates[(size_t) best.tmpl].suffix;

        const int lowestPc = pitchClass (lowest);

        if (pcs.size() >= 3 && lowestPc != best.root)
        {
            bool bassIsChordTone = false;

            for (int iv : templates[(size_t) best.tmpl].intervals)
                if ((best.root + iv) % 12 == lowestPc)
                    bassIsChordTone = true;

            if (bassIsChordTone)
                symbol += std::string ("/") + kNoteNames[lowestPc];
        }

        return symbol;
    }

    bool detectProgression (const std::vector<DetectedNote>& notes,
                            Progression& out,
                            const ChordDetectorOptions& options)
    {
        out = Progression {};

        if (notes.empty())
            return false;

        double start = notes[0].startBeat;
        double end = notes[0].startBeat + std::max (0.05, notes[0].durationBeats);
        std::array<double, 12> histogram {};

        for (const auto& n : notes)
        {
            const double d = std::max (0.05, n.durationBeats);
            start = std::min (start, n.startBeat);
            end = std::max (end, n.startBeat + d);
            const double w = d * (double) std::max (1, std::min (127, n.velocity)) / 127.0;
            histogram[(size_t) pitchClass (n.midi)] += w;
        }

        if (end - start <= 1e-9)
            return false;

        // The note span comes from the file's (untrusted) timestamps. A fixed
        // 0.125-beat hop over a hostile span would run for hours, so the hop is
        // coarsened until the window count fits a work budget. Real material
        // never reaches the budget, so its resolution is unchanged.
        constexpr double kMaxScanWork = 50.0e6; // windows x notes examined
        // No floor on the window count: a floor would let a large note count
        // push work back over the budget (256 x notes). With no floor the hop
        // grows so windows x notes <= kMaxScanWork in every regime; a small
        // note count still resolves at hopBeats because the hop only grows.
        const double maxWindows = std::max (1.0, kMaxScanWork / (double) std::max<size_t> (1, notes.size()));
        const double hop = std::max ({ 0.125, options.hopBeats, (end - start) / maxWindows });

        struct Run
        {
            std::string symbol;
            std::vector<int> notes;
            double start;
            double end;
        };

        std::vector<Run> runs;

        for (double t = start; t < end - 1e-9; t += hop)
        {
            std::vector<int> midis;

            for (const auto& n : notes)
            {
                const double e = n.startBeat + std::max (0.05, n.durationBeats);

                // Any part of the note inside [t, t+hop) counts: this keeps
                // arpeggiated and held chords together instead of splitting them.
                if (n.startBeat < t + hop - 1e-9 && e > t + 1e-9)
                    midis.push_back (n.midi);
            }

            if (midis.empty())
                continue;

            std::sort (midis.begin(), midis.end());
            midis.erase (std::unique (midis.begin(), midis.end()), midis.end());

            if (uniquePitchClasses (midis).size() < 2)
                continue; // a lone note is not a chord

            const auto symbol = detectChordSymbol (midis);

            if (! runs.empty() && runs.back().symbol == symbol)
            {
                runs.back().end = t + hop;

                if (midis.size() > runs.back().notes.size())
                    runs.back().notes = midis;
            }
            else
            {
                runs.push_back ({ symbol, midis, t, t + hop });
            }
        }

        if (runs.empty())
            return false;

        for (const auto& run : runs)
        {
            if (run.end - run.start + 1e-9 < options.minChordBeats)
                continue;

            ProgressionChord chord;
            chord.name = run.symbol;
            chord.role = out.chords.empty() ? "Root" : "Normal";
            chord.roleKind = out.chords.empty() ? ProgressionRole::Root : ProgressionRole::Normal;
            chord.notes = run.notes;
            out.chords.push_back (std::move (chord));

            if ((int) out.chords.size() >= std::max (1, options.maxChords))
                break;
        }

        if (out.chords.empty())
            return false;

        // Key: correlate the duration/velocity-weighted pitch-class histogram
        // against rotated major/minor profiles and take the best fit.
        double bestCorr = -2.0;
        int bestTonic = 0;
        bool bestMinor = false;

        for (int tonic = 0; tonic < 12; ++tonic)
        {
            std::array<double, 12> majorRot {}, minorRot {};
            rotateTowards (kMajorProfile, tonic, majorRot);
            rotateTowards (kMinorProfile, tonic, minorRot);

            const double cmaj = pearson (histogram, majorRot);

            if (cmaj > bestCorr) { bestCorr = cmaj; bestTonic = tonic; bestMinor = false; }

            const double cmin = pearson (histogram, minorRot);

            if (cmin > bestCorr) { bestCorr = cmin; bestTonic = tonic; bestMinor = true; }
        }

        out.rootPc = bestTonic;
        out.rootNote = kNoteNames[bestTonic];
        out.scaleId = bestMinor ? "minor" : "major";
        out.scale = bestMinor ? "Natural Minor" : "Major";
        out.recordingOctave = 4;

        return true;
    }
}
