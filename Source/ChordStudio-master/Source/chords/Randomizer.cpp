#include "Randomizer.h"
#include "Archetype.h"
#include "Harmony.h"
#include "Persona.h"
#include "Scale.h"
#include "SongForm.h"

#include <algorithm>
#include <array>
#include <random>
#include <vector>

namespace cs
{
    namespace
    {
        template <typename T>
        const T& pick (const std::vector<T>& values, std::mt19937& rng)
        {
            std::uniform_int_distribution<size_t> dist (0, values.size() - 1);
            return values[dist (rng)];
        }

        int weightedIndex (const std::vector<int>& weights, std::mt19937& rng)
        {
            std::discrete_distribution<size_t> dist (weights.begin(), weights.end());
            return (int) dist (rng);
        }

        // Common keys are more likely than the far corners of the circle.
        int rollKey (std::mt19937& rng)
        {
            static const std::array<int, 12> weights { 4, 1, 3, 1, 2, 3, 1, 4, 1, 3, 2, 1 };
            return weightedIndex ({ weights.begin(), weights.end() }, rng);
        }

        std::string rollScale (std::mt19937& rng)
        {
            const auto& lib = scaleLibrary();

            if (lib.empty())
                return "major";

            static const std::vector<std::pair<std::string, int>> preferred {
                { "major", 6 }, { "minor", 5 }, { "dorian", 4 }, { "mixolydian", 3 },
                { "lydian", 2 }, { "harmonicMinor", 2 }, { "melodicMinor", 2 },
                { "majorPentatonic", 3 }, { "minorPentatonic", 3 }, { "minorBlues", 2 },
            };

            std::vector<int> weights;
            weights.reserve (lib.size());

            for (const auto& s : lib)
            {
                int w = 1;

                for (const auto& p : preferred)
                    if (p.first == s.id)
                    {
                        w = p.second;
                        break;
                    }

                weights.push_back (w);
            }

            return lib[(size_t) weightedIndex (weights, rng)].id;
        }
    }

    EngineSettings randomizeSettings (const EngineSettings& base,
                                      const RandomizeLocks& locks,
                                      unsigned seed)
    {
        std::mt19937 rng (seed != 0 ? seed : std::random_device{}());
        EngineSettings out = base;

        if (! locks.key)
            out.keyPc = rollKey (rng);

        if (! locks.scale)
            out.scale = rollScale (rng);

        if (! locks.style)
            if (const auto& styles = styleProfiles(); ! styles.empty())
                out.styleId = pick (styles, rng).id;

        if (! locks.writer)
            if (const auto& writers = writerProfiles(); ! writers.empty())
                out.writerId = pick (writers, rng).id;

        if (! locks.complexity)
        {
            static const std::array<int, 3> options { 1, 2, 3 };
            static const std::array<int, 3> weights { 1, 3, 3 };
            out.complexity = options[(size_t) weightedIndex ({ weights.begin(), weights.end() }, rng)];
        }

        if (! locks.reharm)
        {
            static const std::array<int, 7> options { 0, 1, 3, 4, 8, 9, 11 };
            static const std::array<int, 7> weights { 5, 2, 2, 2, 1, 1, 1 };
            out.reharmStrategy = options[(size_t) weightedIndex ({ weights.begin(), weights.end() }, rng)];
        }

        if (! locks.tempo)
        {
            int baseTempo = 92;

            if (const auto* style = findStyleProfile (out.styleId))
                baseTempo = style->defaultTempo;

            std::uniform_int_distribution<int> jitter (-10, 10);
            out.tempo = (double) std::clamp (baseTempo + jitter (rng), 60, 170);
        }

        if (! locks.form)
        {
            static const std::array<int, 4> sections { 0, 0, 4, 8 };
            static const std::array<int, 4> sectionWeights { 3, 3, 1, 1 };
            out.sections = sections[(size_t) weightedIndex ({ sectionWeights.begin(), sectionWeights.end() }, rng)];

            static const std::array<int, 4> bars { 0, 0, 4, 8 };
            static const std::array<int, 4> barWeights { 3, 3, 1, 1 };
            out.barsPerSection = bars[(size_t) weightedIndex ({ barWeights.begin(), barWeights.end() }, rng)];
        }

        if (! locks.facets)
        {
            // Facets roll independently per slot, so one dice hit can pair a
            // dusty loop with a mack bass and silk keys. Archetype stays empty
            // about a third of the time so the pure walk still happens.
            std::uniform_real_distribution<double> coin (0.0, 1.0);

            if (! archetypeLibrary().empty() && coin (rng) < 0.66)
                out.archetypeId = pick (archetypeLibrary(), rng).id;
            else
                out.archetypeId.clear();

            auto rollPersona = [&rng] (const char* instrument)
            {
                std::vector<PlayerPersona> pool;

                for (const auto& p : personaLibrary())
                    if (p.instrument == instrument)
                        pool.push_back (p);

                return pool.empty() ? std::string() : pick (pool, rng).id;
            };

            out.keysPersonaId = rollPersona ("keys");
            out.bassPersonaId = rollPersona ("bass");
            out.guitarPersonaId = rollPersona ("guitar");
        }

        // 0 lets the engine pick a fresh progression on every generate; a caller
        // that passed a seed pinned one above.
        out.seed = seed;

        return out;
    }
}
