#pragma once

#include "FMPatch.h"

#include <string>
#include <vector>

namespace cs::fm
{
    // One browsable sound. Factory entries are authored in code; user entries
    // come from .cspatch files dropped under data/patches/<Category>/.
    struct LibraryPatch
    {
        FMPatch patch;
        std::string category;
        std::string source;   // "Factory" or the bank file name
    };

    class PatchLibrary
    {
    public:
        // Authored starter bank, grouped by category.
        void loadFactory();

        // Scans root/<Category>/*.cspatch (recursively). Files directly in root
        // are categorized from the patch name. Existing user entries replaced.
        void scanDirectory (const std::string& root);

        const std::vector<LibraryPatch>& patches() const { return items; }
        const LibraryPatch* at (int index) const;

        // Ordered unique category names, with counts.
        struct Category { std::string name; int count; };
        std::vector<Category> categories() const;

        static std::string categorizeByName (const std::string& patchName);

    private:
        void add (LibraryPatch patch);
        std::vector<LibraryPatch> items;
    };
}
