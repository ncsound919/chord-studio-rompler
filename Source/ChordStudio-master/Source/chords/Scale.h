#pragma once

#include <string>
#include <vector>

namespace cs
{
    struct ScaleDef
    {
        std::string id;
        std::string name;
        std::vector<int> intervals;   // semitones from tonic, ascending, within one octave
    };

    const std::vector<ScaleDef>& scaleLibrary();
    const ScaleDef* findScale (const std::string& id);
    std::vector<int> scaleIntervalsOrMajor (const std::string& id);

    // Resolve a scale reference to a canonical library id. Accepts an id, a
    // built-in display name, or a known foreign alias (e.g. MPC's "Natural
    // Minor", "Pentatonic Minor"), case-insensitively. Returns {} when the
    // reference matches nothing - callers must treat that as "unknown", not
    // fall back silently.
    std::string resolveScaleId (const std::string& nameOrId);

    // Pitch class 0..11 for a note name (C=0), accepting sharps and flats
    // ("C#", "Db", "Bb"). Leading/trailing text is ignored, so MPC-style labels
    // like "Ab-Maj" resolve. Returns -1 when no valid note name is found.
    int noteNameToPitchClass (const std::string& name);

    // Optional: append scales from a CSV file with rows "id,name,0;2;4;5;7;9;11".
    // Lets you drop in the Scala archive or an open dataset without a rebuild.
    // Returns the number of scales added.
    int loadScalesFromCsv (const std::string& path);
}
