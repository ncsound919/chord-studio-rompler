#pragma once

#include "Voicing.h"
#include <string>
#include <vector>

namespace cs
{
    // How one instrumentalist plays: touch, voicing and feel. Generic IDs only.
    struct PlayerPersona
    {
        std::string id;
        std::string name;
        std::string instrument = "keys";   // keys | bass | guitar
        VoicingStyle voicing = VoicingStyle::Close;
        double swing = 0.0;
        std::string feel;                  // laidback | pocket | driving
        std::string density;               // sparse | medium | dense
        std::string note;
        std::string motion;                // bass only: pocket | pedal | walk | counterpoint
    };

    const std::vector<PlayerPersona>& personaLibrary();
    const PlayerPersona* findPersona (const std::string& id);

    // Append personas from a CSV file (additive, no rebuild).
    // Row format:
    //   id,name,instrument,voicing,swing,tempoFeel,density,note[,motion]
    // voicing is close|drop2|drop3|rootless|spread, instrument is
    // keys|bass|guitar. motion defaults to "pocket" for bass. Lines beginning
    // with # are comments; duplicate ids are skipped. Returns the count added.
    int loadPersonasFromCsv (const std::string& path);
}
