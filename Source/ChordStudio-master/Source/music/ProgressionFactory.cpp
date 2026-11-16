#include "music/ProgressionFactory.h"

#include "chords/Critic.h"
#include "chords/Harmony.h"
#include "chords/Randomizer.h"
#include "chords/Scale.h"

#include <utility>

namespace cs
{
    namespace
    {
        // MPC spells accidentals with sharps ("A#"), while pitchClassName uses
        // flats ("Bb"). The .progression rootNote field is consumed by MPC, so
        // write it in MPC's spelling.
        const char* mpcPitchClassName (int pitchClass)
        {
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F",
                                           "F#", "G", "G#", "A", "A#", "B" };
            return names[((pitchClass % 12) + 12) % 12];
        }

        std::string mpcScaleName (const std::string& scaleId)
        {
            if (scaleId == "major")          return "Major";
            if (scaleId == "minor")          return "Natural Minor";
            if (scaleId == "harmonicMinor")  return "Harmonic Minor";
            if (scaleId == "melodicMinor")   return "Melodic Minor";
            if (scaleId == "dorian")         return "Dorian";
            if (scaleId == "mixolydian")     return "Mixolydian";
            if (scaleId == "lydian")         return "Lydian";

            if (const auto* scale = findScale (scaleId))
                return scale->name;

            return scaleId;
        }

        struct StarterSpec
        {
            const char* styleId;
            const char* writerId;
            int keyPc;
            const char* scale;
            unsigned seed;
        };

        // Built-in styles and writers (not the CSV additions) so the bank is
        // available before loadExternalData() runs and on any machine. Spread
        // across keys and scales so the library starts varied rather than all
        // in C major.
        constexpr StarterSpec kStarters[] = {
            { "jazz",                "sparse-jazz-form",       0, "major",          11 },
            { "behind-beat-neosoul", "neo-soul-vamp",          2, "minor",          22 },
            { "velvet-ballad",       "velvet-ballad-form",     5, "major",          33 },
            { "street-cinema",       "street-cinema-form",     7, "minor",          44 },
            { "soul",                "message-soul",           9, "major",          55 },
            { "gospel",              "murk-funk",             10, "minor",          66 },
        };
    }

    Progression progressionFromComposition (const GeneratedComposition& comp,
                                            const std::string& name)
    {
        Progression out;
        out.name = name;
        out.rootPc = comp.settings.keyPc;
        out.rootNote = mpcPitchClassName (comp.settings.keyPc);
        out.scaleId = comp.settings.scale;
        out.scale = mpcScaleName (comp.settings.scale);
        out.recordingOctave = 4;
        out.styleId = comp.settings.styleId;
        out.writerId = comp.settings.writerId;

        std::string previousSymbol;

        for (const auto& gc : comp.flat)
        {
            const std::string symbol = gc.chord.symbol();

            // Collapse consecutive repeats (a chord held across bars appears
            // once), matching how the MIDI detector segments chord changes.
            if (symbol == previousSymbol)
                continue;

            previousSymbol = symbol;

            ProgressionChord pc;
            pc.name = symbol;
            pc.role = out.chords.empty() ? "Root" : "Normal";
            pc.roleKind = out.chords.empty() ? ProgressionRole::Root
                                             : ProgressionRole::Normal;
            pc.notes = gc.voicing.notes;
            pc.bassMidi = gc.bass.midi;
            out.chords.push_back (std::move (pc));
        }

        // Score the generated arrangement with the same Critic the UI shows, so
        // the .progression export carries a real, non-fabricated quality signal
        // (the style lens is applied exactly as the app does). Imported MIDI
        // progressions never reach here and keep score = -1.
        out.score = applyStyleLens (critiqueComposition (comp),
                                    comp.settings.writerId,
                                    comp.settings.styleId).score;

        return out;
    }

    std::vector<Progression> generateStarterProgressions()
    {
        std::vector<Progression> out;

        for (const auto& spec : kStarters)
        {
            ChordEngine engine;

            EngineSettings settings;
            settings.keyPc = spec.keyPc;
            settings.scale = spec.scale;
            settings.styleId = spec.styleId;
            settings.writerId = spec.writerId;
            settings.seed = spec.seed;

            const auto comp = engine.generate (settings);

            if (comp.flat.empty())
                continue;

            const std::string name = std::string (mpcPitchClassName (spec.keyPc))
                                     + " " + mpcScaleName (spec.scale)
                                     + " - " + spec.styleId;

            out.push_back (progressionFromComposition (comp, name));
        }

        return out;
    }

    Progression generateRandomProgression (const RandomProgressionParams& params)
    {
        EngineSettings base;
        RandomizeLocks locks;

        // A field the caller set is locked (kept); a field at its "roll"
        // default is re-rolled by randomizeSettings.
        if (params.keyPc >= 0)
        {
            base.keyPc = params.keyPc;
            locks.key = true;
        }

        if (! params.scale.empty())
        {
            base.scale = params.scale;
            locks.scale = true;
        }

        if (! params.styleId.empty())
        {
            base.styleId = params.styleId;
            locks.style = true;
        }

        if (! params.writerId.empty())
        {
            base.writerId = params.writerId;
            locks.writer = true;
        }

        if (params.complexity > 0)
        {
            base.complexity = params.complexity;
            locks.complexity = true;
        }

        const auto settings = randomizeSettings (base, locks, params.seed);

        ChordEngine engine;
        const auto comp = engine.generate (settings);

        // Name the result from what was actually generated, so the library
        // dropdown reads as "C Major - jazz" rather than an opaque roll.
        const auto style = resolveStyle (settings.styleId, settings.styleBlend);
        std::string name = std::string (mpcPitchClassName (settings.keyPc))
                           + " " + mpcScaleName (settings.scale)
                           + " - " + (style.name.empty() ? settings.styleId : style.name);

        return progressionFromComposition (comp, name);
    }
}