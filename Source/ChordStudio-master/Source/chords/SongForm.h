#pragma once

#include "Harmony.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cs
{
    enum class SectionRole
    {
        Intro,
        Verse,
        PreChorus,
        Chorus,
        Bridge,
        Breakdown,
        VampOut,
        Interlude
    };

    const char* roleName (SectionRole role);

    struct SectionRoleProfile
    {
        double harmonicRhythmBars = 1.0;
        double chordsPerBar = 1.0;
        int complexityBias = 2;
        int dynamicLevel = 3;
        bool allowsKeyChange = false;
        bool allowsMeterShift = false;
    };

    const SectionRoleProfile& sectionRoleProfile (SectionRole role);

    enum class FormArchetype
    {
        AabaClassic,
        VersePreChorusChorus,
        GrooveBreakdownForm,
        SteelyThroughComposed,
        SylversDanceForm,
        JazzStandardForm,
        NeoSoulForm,
        BalladForm
    };

    const std::vector<SectionRole>& formFor (FormArchetype form);
    const char* formName (FormArchetype form);

    struct WriterProfile
    {
        std::string id;
        std::string name;
        FormArchetype form = FormArchetype::VersePreChorusChorus;
        std::string styleId = "soul";
        std::map<SectionRole, int> sectionLengthBars;
        bool meterShifts = false;
        bool keyChangeOnBridge = false;
        bool breakdownToGroove = false;
        bool extendedVampOutro = false;
        bool hornsAsHarmonyCarrier = false;
        bool chromaticInterludeModulation = false;
    };

    const std::vector<WriterProfile>& writerProfiles();
    const WriterProfile* findWriter (const std::string& id);

    // Append writer profiles from a CSV file, so an arrangement personality can
    // be added without a rebuild. Companion to loadStyleProfilesFromCsv().
    // Row format:
    //   id,name,form,styleId,flags,sectionLengths
    // `form` matches a formName() spelling ("Neo-Soul", "AABA Classic", ...),
    // case-insensitively. `flags` is a possibly empty ';'-separated list drawn
    // from: meterShifts, keyChangeOnBridge, breakdownToGroove,
    // extendedVampOutro, hornsAsHarmonyCarrier, chromaticInterludeModulation.
    // `sectionLengths` is a ';'-separated list of Role=bars using roleName()
    // spellings, e.g. "Intro=4;Verse=8;Chorus=8". Lines beginning with # are
    // comments, and a row whose id already exists is skipped.
    // Returns the number of profiles added.
    int loadWriterProfilesFromCsv (const std::string& path);

    struct SectionDef
    {
        std::string id;
        std::string name;
        std::string styleId;
        int lengthBars = 8;
        int beatsPerBar = 4;
        double chordsPerBar = 1.0;
        int complexity = 2;
        int keyShift = 0;
        SectionRole role = SectionRole::Verse;
    };

    struct FramedSong
    {
        std::vector<SectionDef> sections;
        std::vector<SectionRole> roles;
        std::string styleId;
    };

    WriterProfile blendWriters (const std::vector<std::pair<std::string, double>>& writers);
    WriterProfile resolveWriter (const std::string& writerId,
                                 const std::vector<std::pair<std::string, double>>& blend);
    FramedSong frameSong (const WriterProfile& profile, int maxSections = 0);
}
