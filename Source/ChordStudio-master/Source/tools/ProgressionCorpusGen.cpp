// ProgressionCorpusGen — generate a scored .progression corpus from ChordStudio's
// own engine + Critic, for Recourse's `composer_retrain` job (features -> score).
//
// Pure C++ (no JUCE): links `chord_theory` only. Each file is written in the same
// shape as `ProgressionLibraryController::exportProgression`, including the
// `score` field added 2026-10-06, so Recourse's `chordStudioSource` reads it
// unchanged.
//
// This produces engine-generated, Critic-scored progressions (the app's real
// generation and real quality metric). It is a pipeline corpus, not a human
// preference set: human-rated ChordStudio exports can be dropped alongside it and
// the retrain job will use whichever set has signal.
//
// Build (standalone, because the GUI CMake configure is blocked by the Rompler
// webui npm step):
//   cl /nologo /std:c++17 /EHsc /DNOMINMAX /I Source <core .cpp...> \
//      Source/tools/ProgressionCorpusGen.cpp /Fe:corpusgen.exe /link /STACK:16777216
//
// Run:  corpusgen.exe <out-dir> [count]

#include "music/ProgressionFactory.h"
#include "music/Progression.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
    std::string jsonEscape (const std::string& s)
    {
        std::string out;
        out.reserve (s.size() + 4);

        for (char c : s)
        {
            switch (c)
            {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if ((unsigned char) c < 0x20) { /* drop control chars */ }
                    else out += c;
            }
        }

        return out;
    }

    std::string toJson (const cs::Progression& p)
    {
        std::string j = "{\"progression\":{";
        j += "\"name\":\"" + jsonEscape (p.name) + "\",";
        j += "\"rootNote\":\"" + jsonEscape (p.rootNote) + "\",";
        j += "\"scale\":\"" + jsonEscape (p.scale) + "\",";
        j += "\"recordingOctave\":" + std::to_string (p.recordingOctave) + ",";
        j += "\"score\":" + std::to_string (p.score) + ",";
        if (! p.styleId.empty())  j += "\"styleId\":\"" + jsonEscape (p.styleId) + "\",";
        if (! p.writerId.empty()) j += "\"writerId\":\"" + jsonEscape (p.writerId) + "\",";
        j += "\"chords\":[";

        for (size_t i = 0; i < p.chords.size(); ++i)
        {
            if (i) j += ",";

            const auto& c = p.chords[i];
            j += "{\"name\":\"" + jsonEscape (c.name) + "\",";
            j += "\"role\":\"" + jsonEscape (c.role) + "\",";
            j += "\"notes\":[";

            for (size_t k = 0; k < c.notes.size(); ++k)
            {
                if (k) j += ",";
                j += std::to_string (c.notes[k]);
            }

            j += "]";

            if (c.bassMidi >= 0)
                j += ",\"bass\":" + std::to_string (c.bassMidi);

            j += "}";
        }

        j += "]}}";
        return j;
    }
}

int main (int argc, char** argv)
{
    const std::string outDir = (argc > 1) ? argv[1] : ".";
    const int count = (argc > 2) ? std::atoi (argv[2]) : 48;

    namespace fs = std::filesystem;

    std::error_code ec;
    fs::create_directories (outDir, ec);

    if (ec)
    {
        std::printf ("cannot create %s: %s\n", outDir.c_str(), ec.message().c_str());
        return 1;
    }

    int written = 0;
    int skipped = 0;

    for (int i = 0; i < count; ++i)
    {
        cs::RandomProgressionParams params;
        // Deterministic, well-spread seeds so the corpus is reproducible and the
        // unlocked facets (key/scale/style/writer/complexity) actually vary.
        params.seed = (unsigned) (i * 7919u + 13u);

        const auto prog = cs::generateRandomProgression (params);

        if (prog.chords.empty() || prog.score < 0)
        {
            ++skipped;
            continue;
        }

        const fs::path file = fs::path (outDir) / ("cs-" + std::to_string (i) + ".progression");
        std::ofstream f (file, std::ios::binary | std::ios::trunc);
        f << toJson (prog);

        if (f.good())
            ++written;
    }

    std::printf ("wrote %d scored progressions to %s (%d skipped)\n",
                 written, outDir.c_str(), skipped);
    return written > 0 ? 0 : 1;
}
