#pragma once

#include "chords/ChordEngine.h"
#include <string>
#include <vector>

namespace cs
{
    enum class Severity { Info, Suggestion, Warning, Problem };

    const char* severityName (Severity severity);

    struct CriticFinding
    {
        std::string id;
        Severity severity = Severity::Info;
        std::string category;      // register_collision, voice_leading, harmonic_stasis, arc, style_fidelity, voicing_density
        int sectionIndex = 0;
        int bar = 0;
        std::string message;
        std::string suggestion;
        std::string fixType;       // "", resubstitute, revoice, thin_voicing, add_motion

        // Style-lens results
        Severity adjustedSeverity = Severity::Info;
        bool styleExcused = false;
        std::string styleNote;
    };

    struct Critique
    {
        std::vector<CriticFinding> findings;
        int score = 100;
        std::string summary;
        int scoreDelta = 0;
        int contradictionsFound = 0;
    };

    // Generic, style-agnostic arrangement critique (ported from the analyser).
    Critique critiqueComposition (const GeneratedComposition& composition);

    // Re-weights findings that are actually stylistic signatures of the writer.
    // styleId optionally names the harmonic voice (defaults to the writer's);
    // vamp-loving styles excuse static harmony the same way groove writers do.
    Critique applyStyleLens (const Critique& critique, const std::string& writerId,
                             const std::string& styleId = {});
}
