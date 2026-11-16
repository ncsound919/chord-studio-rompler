#pragma once

#include "Archetype.h"
#include "Harmony.h"
#include "Persona.h"
#include "SongForm.h"
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace cs
{
    struct EngineSettings
    {
        int keyPc = 0;                    // 0 = C
        std::string scale = "major";
        std::string styleId = "velvet-ballad";    // harmonic personality
        std::string writerId = "velvet-ballad-form";   // form / arrangement personality
        // Optional weighted blends. When non-empty these take precedence over
        // the single styleId / writerId, letting several sensibilities mix.
        std::vector<std::pair<std::string, double>> styleBlend;    // styleId -> weight
        std::vector<std::pair<std::string, double>> writerBlend;   // writerId -> weight
        std::vector<std::pair<std::string, double>> voicingBlend;  // voicingStyleId -> weight
        // Mix-and-match facets. Empty means "no override": the style/writer
        // defaults apply. archetypeId seeds the loop, the three personas set
        // keys voicing, bass motion and guitar voicing colour per chord.
        std::string archetypeId;
        std::string keysPersonaId;
        std::string bassPersonaId;
        std::string guitarPersonaId;
        // Exclusions: roman substrings never to select (e.g. "sub(", "V7/ii",
        // "bVII"). Mirrors Suno/Udio "exclude style" tags. Applies to the walk
        // and to archetype seeding.
        std::vector<std::string> excludePatterns;
        int complexity = 2;               // 1 triads, 2 sevenths, 3 extensions
        int reharmStrategy = 0;           // ReharmStrategy enum; 0 = identity
        // Optional per-section overrides, keyed by the section role's name as
        // roleName() spells it ("Verse", "Chorus", ...). A role listed here uses
        // its own strategy instead of reharmStrategy, including 0 to leave that
        // section alone while the rest of the song is reharmonized. Roles not
        // listed fall back to reharmStrategy.
        std::vector<std::pair<std::string, int>> reharmByRole;
        int sections = 0;                 // 0 = use the writer's full form
        int barsPerSection = 0;           // 0 = use the writer's per-role length
        double tempo = 92.0;              // BPM, fractional allowed
        unsigned int seed = 0;            // 0 = random
    };

    struct GeneratedChord
    {
        int bar = 1;
        int beat = 1;
        std::string roman;
        Chord chord;
        Voicing voicing;
        BassNote bass;
    };

    struct GeneratedSection
    {
        SectionDef def;
        std::vector<GeneratedChord> chords;
    };

    struct GeneratedComposition
    {
        EngineSettings settings;
        std::vector<GeneratedSection> sections;
        std::vector<GeneratedChord> flat;
    };

    class ChordEngine
    {
    public:
        GeneratedComposition generate (const EngineSettings& settings);

        // Re-voice an existing composition without changing its chords: the
        // sequence of (roman, chord) and the section/bar layout are preserved
        // exactly, but every chord is voiced and its bass line drawn using
        // `settings` (style voicing, personas, voicing blend). This is the
        // "same notes, different genre" operation.
        GeneratedComposition revoice (const GeneratedComposition& source,
                                      const EngineSettings& settings);
    };

    // Where a dominant-function / chromatic chord resolves. Returns nullptr if
    // the scale has no in-key target (such chords are excluded from generation).
    const ChordNode* resolveTarget (const ChordNode& node,
                                    const std::map<std::string, ChordNode>& nodes);
}
