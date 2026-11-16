#include "Critic.h"
#include "Harmony.h"
#include "Scale.h"
#include "SongForm.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        double penaltyFor (Severity s)
        {
            switch (s)
            {
                case Severity::Info:       return 0.5;
                case Severity::Suggestion: return 1.5;
                case Severity::Warning:    return 4.0;
                case Severity::Problem:    return 9.0;
            }
            return 1.0;
        }

        int severityIndex (Severity s)
        {
            switch (s)
            {
                case Severity::Info:       return 0;
                case Severity::Suggestion: return 1;
                case Severity::Warning:    return 2;
                case Severity::Problem:    return 3;
            }
            return 0;
        }

        Severity severityFromIndex (int i)
        {
            switch (std::max (0, std::min (3, i)))
            {
                case 0:  return Severity::Info;
                case 1:  return Severity::Suggestion;
                case 2:  return Severity::Warning;
                default: return Severity::Problem;
            }
        }

        int scoreFrom (const std::vector<CriticFinding>& findings)
        {
            double total = 0.0;

            for (const auto& f : findings)
                total += penaltyFor (f.severity);

            return std::max (0, (int) std::round (100.0 - total));
        }

        std::string summarize (const std::vector<CriticFinding>& findings, int score)
        {
            int warnings = 0, problems = 0;

            for (const auto& f : findings)
            {
                if (f.severity == Severity::Warning) ++warnings;
                if (f.severity == Severity::Problem) ++problems;
            }

            const auto s = std::to_string (score);

            if (score >= 90)
                return "Solid arrangement (" + s + "/100). " + std::to_string (warnings)
                       + " minor issue(s) worth a look, nothing structural.";

            if (score >= 70)
                return "Workable arrangement (" + s + "/100) with " + std::to_string (warnings)
                       + " warning(s) -- mostly voice-leading/ergonomics polish, not rewrites.";

            if (problems > 0)
                return "Needs real revision (" + s + "/100): " + std::to_string (problems)
                       + " structural problem(s) plus " + std::to_string (warnings) + " warning(s).";

            return "Rough draft quality (" + s + "/100). Review findings before treating this as final.";
        }
    }

    const char* severityName (Severity severity)
    {
        switch (severity)
        {
            case Severity::Info:       return "info";
            case Severity::Suggestion: return "suggestion";
            case Severity::Warning:    return "warning";
            case Severity::Problem:    return "problem";
        }
        return "info";
    }

    Critique critiqueComposition (const GeneratedComposition& composition)
    {
        Critique critique;

        for (size_t s = 0; s < composition.sections.size(); ++s)
        {
            const auto& section = composition.sections[s];
            const auto& chords = section.chords;

            // 1. Register collisions (bass vs comp voicing).
            for (const auto& gc : chords)
            {
                if (gc.voicing.notes.empty())
                    continue;

                const int bassMidi = gc.bass.midi;
                const int pianoLow = *std::min_element (gc.voicing.notes.begin(), gc.voicing.notes.end());
                const int gap = pianoLow - bassMidi;

                if (gap >= 0 && gap <= 3 && bassMidi < 48)
                {
                    CriticFinding f;
                    f.id = "reg-coll-" + std::to_string (s) + "-" + std::to_string (gc.bar);
                    f.severity = Severity::Warning;
                    f.category = "register_collision";
                    f.sectionIndex = (int) s;
                    f.bar = gc.bar;
                    f.fixType = "revoice";
                    f.message = "Bass and comp voicing collide in the low register at bar "
                                + std::to_string (gc.bar) + " (" + gc.chord.symbol() + ").";
                    f.suggestion = "Lift the comp voicing or drop the bass an octave.";
                    critique.findings.push_back (f);
                }
            }

            // 2. Voice leading between consecutive chords.
            for (size_t i = 1; i < chords.size(); ++i)
            {
                if (chords[i - 1].voicing.notes.empty() || chords[i].voicing.notes.empty())
                    continue;

                auto a = chords[i - 1].voicing.notes;
                auto b = chords[i].voicing.notes;
                std::sort (a.begin(), a.end());
                std::sort (b.begin(), b.end());

                const int len = (int) std::min (a.size(), b.size());
                int maxLeap = 0;

                for (int v = 0; v < len; ++v)
                    maxLeap = std::max (maxLeap, std::abs (a[(size_t) v] - b[(size_t) v]));

                if (maxLeap >= 7)
                {
                    CriticFinding f;
                    f.id = "voice-leading-" + std::to_string (s) + "-" + std::to_string (chords[i].bar);
                    f.severity = maxLeap >= 12 ? Severity::Problem : Severity::Warning;
                    f.category = "voice_leading";
                    f.sectionIndex = (int) s;
                    f.bar = chords[i].bar;
                    f.fixType = "revoice";
                    f.message = "Large voice leap (" + std::to_string (maxLeap) + " semitones) from "
                                + chords[i - 1].chord.symbol() + " to " + chords[i].chord.symbol() + ".";
                    f.suggestion = "Revoice one chord to keep voices moving stepwise.";
                    critique.findings.push_back (f);
                }
            }

            // 3. Harmonic stasis.
            int staticRun = 1;

            for (size_t i = 1; i < chords.size(); ++i)
            {
                if (chords[i].roman == chords[i - 1].roman)
                {
                    ++staticRun;
                }
                else
                {
                    if (staticRun >= 4)
                    {
                        CriticFinding f;
                        f.id = "stasis-" + std::to_string (s) + "-" + std::to_string (chords[i - 1].bar);
                        f.severity = Severity::Suggestion;
                        f.category = "harmonic_stasis";
                        f.sectionIndex = (int) s;
                        f.bar = chords[i - 1].bar;
                        f.fixType = "add_motion";
                        f.message = "Harmony sits on " + chords[i - 1].chord.symbol() + " for "
                                    + std::to_string (staticRun) + " chords.";
                        f.suggestion = "Add a passing chord or reharmonise for motion.";
                        critique.findings.push_back (f);
                    }

                    staticRun = 1;
                }
            }

            if (staticRun >= 4 && ! chords.empty())
            {
                CriticFinding f;
                f.id = "stasis-end-" + std::to_string (s) + "-" + std::to_string (chords.back().bar);
                f.severity = Severity::Suggestion;
                f.category = "harmonic_stasis";
                f.sectionIndex = (int) s;
                f.bar = chords.back().bar;
                f.fixType = "resubstitute";
                f.message = "Section ends static on " + chords.back().chord.symbol() + ".";
                f.suggestion = "Vary the final chords.";
                critique.findings.push_back (f);
            }

            // 4. Arc: density should develop across a longer section.
            if (chords.size() >= 6)
            {
                const size_t third = chords.size() / 3;

                if (third > 0)
                {
                    auto avgDensity = [&chords] (size_t from, size_t to)
                    {
                        if (to <= from) return 0.0;
                        double sum = 0.0;

                        for (size_t i = from; i < to; ++i)
                            sum += (double) chords[i].voicing.notes.size();

                        return sum / (double) (to - from);
                    };

                    const double first = avgDensity (0, third);
                    const double last = avgDensity (chords.size() - third, chords.size());

                    if (std::abs (first - last) < 0.5)
                    {
                        CriticFinding f;
                        f.id = "arc-" + std::to_string (s);
                        f.severity = Severity::Info;
                        f.category = "arc";
                        f.sectionIndex = (int) s;
                        f.bar = chords.front().bar;
                        f.message = "Arrangement density barely changes across the section.";
                        f.suggestion = "Thin the intro of the section or open up the ending.";
                        critique.findings.push_back (f);
                    }
                }
            }

            // 5. Style fidelity.
            if (const auto* profile = findStyleProfile (composition.settings.styleId))
            {
                bool hasTritoneSub = false, hasSecondaryDom = false, hasExtension = false;

                for (const auto& gc : chords)
                {
                    if (gc.roman.rfind ("sub(", 0) == 0) hasTritoneSub = true;
                    if (gc.roman.find ('/') != std::string::npos) hasSecondaryDom = true;

                    if (gc.roman.find ('9') != std::string::npos
                        || gc.roman.find ("11") != std::string::npos
                        || gc.roman.find ("13") != std::string::npos)
                        hasExtension = true;
                }

                auto styleFinding = [&] (const std::string& key, const std::string& text)
                {
                    CriticFinding f;
                    f.id = "style-" + key + "-" + std::to_string (s);
                    f.severity = Severity::Info;
                    f.category = "style_fidelity";
                    f.sectionIndex = (int) s;
                    f.bar = chords.empty() ? 1 : chords.front().bar;
                    f.message = text;
                    f.suggestion = "Push the style profile further if you want a stronger fingerprint.";
                    critique.findings.push_back (f);
                };

                if (profile->favorsTritoneSubs > 0.65 && ! hasTritoneSub)
                    styleFinding ("tritone", "Style favours tritone subs but this section has none.");
                if (profile->favorsExtensions > 0.65 && ! hasExtension)
                    styleFinding ("ext", "Style favours 9/11/13 extensions but this section has none.");
                if (profile->favorsSecondaryDominants > 0.65 && ! hasSecondaryDom)
                    styleFinding ("secdom", "Style favours secondary dominants but this section has none.");
            }

            // 6. Voicing density.
            for (size_t i = 0; i < chords.size(); ++i)
            {
                if (chords[i].voicing.notes.size() >= 6)
                {
                    CriticFinding f;
                    f.id = "density-" + std::to_string (s) + "-" + std::to_string (chords[i].bar)
                         + "-" + std::to_string (i);
                    f.severity = Severity::Suggestion;
                    f.category = "voicing_density";
                    f.sectionIndex = (int) s;
                    f.bar = chords[i].bar;
                    f.fixType = "thin_voicing";
                    f.message = "Comp voicing has " + std::to_string (chords[i].voicing.notes.size())
                                + " notes at bar " + std::to_string (chords[i].bar) + ".";
                    f.suggestion = "Thin the voicing or spread it across registers.";
                    critique.findings.push_back (f);
                }
            }
        }

        // Key conformance. Borrowed / secondary / passing chords are welcome in
        // small doses, but a progression that sits largely outside its declared
        // scale does not "make sense" to a listener. Scoring it here means the
        // Critic score (and the exported training target built from it) reflects
        // whether the music is actually in key.
        {
            const auto scale = scaleIntervalsOrMajor (composition.settings.scale);
            auto inScale = [&scale] (int pc)
            {
                const int p = ((pc % 12) + 12) % 12;
                return std::find (scale.begin(), scale.end(), p) != scale.end();
            };

            int totalTones = 0, outTones = 0;

            for (const auto& gc : composition.flat)
                for (int pc : gc.chord.pitchClasses())
                {
                    ++totalTones;

                    if (! inScale (pc))
                        ++outTones;
                }

            if (totalTones > 0)
            {
                const double ratio = (double) outTones / (double) totalTones;

                if (ratio > 0.10)
                {
                    CriticFinding f;
                    f.id = "key-conformance";
                    f.severity = ratio > 0.35 ? Severity::Problem
                               : ratio > 0.20 ? Severity::Warning
                                              : Severity::Suggestion;
                    f.category = "key_conformance";
                    f.message = std::to_string ((int) std::round (ratio * 100.0))
                                + "% of chord tones fall outside the " + composition.settings.scale
                                + " scale.";
                    f.suggestion = "Pull the borrowed/accidental chords back toward the key, or change the declared scale.";
                    critique.findings.push_back (f);
                }
            }
        }

        for (auto& f : critique.findings)
            f.adjustedSeverity = f.severity;

        critique.score = scoreFrom (critique.findings);
        critique.summary = summarize (critique.findings, critique.score);
        return critique;
    }

    Critique applyStyleLens (const Critique& critique, const std::string& writerId,
                             const std::string& styleId)
    {
        Critique out = critique;

        const WriterProfile* writer = findWriter (writerId);
        const StyleProfile* style = ! styleId.empty() ? findStyleProfile (styleId)
            : (writer != nullptr ? findStyleProfile (writer->styleId) : nullptr);

        const bool thickVoicingStyle = style != nullptr
            && (style->id == "polished-jazzpop" || style->id == "jazz" || style->id == "rnb"
                || style->id == "behind-beat-neosoul" || style->id == "velvet-ballad"
                || style->id == "kin-harmony-early" || style->id == "sparse-souljazz"
                || style->id == "silk-storm" || style->favorsExtensions >= 1.5);

        const bool vampStyle = style != nullptr && style->favorsStaticVamp >= 1.4;

        double delta = 0.0;
        int contradictions = 0;

        for (auto& f : out.findings)
        {
            double discount = 1.0;
            const char* reason = nullptr;

            if (f.category == "harmonic_stasis" && writer != nullptr && writer->breakdownToGroove)
            {
                discount = 0.1;
                reason = "Extended static breakdowns are this writer's structural device, not an oversight.";
            }
            else if (f.category == "harmonic_stasis" && vampStyle)
            {
                discount = 0.2;
                reason = "Static vamps are this style's signature; sitting still is intentional.";
            }
            else if (f.category == "voicing_density" && thickVoicingStyle)
            {
                discount = 0.3;
                reason = "Thick stacked-extension voicings are a signature of this style, not overcrowding.";
            }
            else if (f.category == "arc" && writer != nullptr && writer->extendedVampOutro)
            {
                discount = 0.2;
                reason = "Vamp-outro writers deliberately hold density; the flat arc is intentional.";
            }
            else if (f.category == "voice_leading" && writer != nullptr && writer->meterShifts)
            {
                discount = 0.5;
                reason = "Meter shifts intentionally produce larger leaps at phrase boundaries.";
            }

            if (reason == nullptr)
                continue;

            ++contradictions;
            const int idx = severityIndex (f.severity);
            const int newIdx = std::max (0, (int) std::round ((double) idx * discount));
            f.adjustedSeverity = severityFromIndex (newIdx);
            f.styleExcused = true;
            f.styleNote = reason;
            delta += penaltyFor (f.severity) - penaltyFor (f.adjustedSeverity);
        }

        out.contradictionsFound = contradictions;
        out.scoreDelta = (int) std::round (delta);
        out.score = std::max (0, std::min (100, out.score + out.scoreDelta));
        out.summary = summarize (out.findings, out.score);
        return out;
    }
}
