#pragma once

#include <string>
#include <vector>

namespace cs
{
    // A named loop template: a familiar progression seed the engine varies.
    // Generic IDs only (no song titles, no artist names).
    struct Archetype
    {
        std::string id;
        std::string name;
        std::vector<std::string> romans;      // seed loop, key-relative roman spelling
        std::vector<std::string> turnaround;  // last-two lead-in pair (may be empty)
        std::string feel;                     // ballad | groove | chase (free text)
    };

    const std::vector<Archetype>& archetypeLibrary();
    const Archetype* findArchetype (const std::string& id);

    // Append archetypes from a CSV file (additive, no rebuild).
    // Row format:
    //   id,name,romans,turnaround,feel
    // `romans` is ';'-separated, `turnaround` is '-'-separated ("-" = none).
    // Lines beginning with # are comments; unknown ids already present are
    // skipped. Returns the number of archetypes added.
    int loadArchetypesFromCsv (const std::string& path);
}
