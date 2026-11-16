#include "SongForm.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>

namespace cs
{
    namespace
    {
        const std::map<SectionRole, SectionRoleProfile>& roleProfiles()
        {
            static const std::map<SectionRole, SectionRoleProfile> profiles = {
                { SectionRole::Intro,      { 2.0, 0.5,  2, 2, false, false } },
                { SectionRole::Verse,      { 1.0, 1.0,  2, 2, false, false } },
                { SectionRole::PreChorus,  { 0.5, 2.0,  3, 3, false, true  } },
                { SectionRole::Chorus,     { 1.0, 1.0,  2, 4, false, false } },
                { SectionRole::Bridge,     { 1.0, 1.0,  3, 3, true,  true  } },
                { SectionRole::Breakdown,  { 4.0, 0.25, 1, 2, false, false } },
                { SectionRole::VampOut,    { 2.0, 0.5,  2, 3, false, false } },
                { SectionRole::Interlude,  { 1.0, 1.0,  3, 2, true,  false } },
            };
            return profiles;
        }

        const std::map<FormArchetype, std::vector<SectionRole>>& forms()
        {
            static const std::map<FormArchetype, std::vector<SectionRole>> f = {
                { FormArchetype::AabaClassic, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::PreChorus, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::PreChorus, SectionRole::Chorus,
                    SectionRole::Bridge, SectionRole::Chorus } },
                { FormArchetype::VersePreChorusChorus, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::PreChorus, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::PreChorus, SectionRole::Chorus,
                    SectionRole::Bridge, SectionRole::Chorus, SectionRole::VampOut } },
                { FormArchetype::GrooveBreakdownForm, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::Chorus, SectionRole::Breakdown,
                    SectionRole::Chorus, SectionRole::VampOut } },
                { FormArchetype::SteelyThroughComposed, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Interlude, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Bridge, SectionRole::Chorus, SectionRole::VampOut } },
                { FormArchetype::SylversDanceForm, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::Chorus, SectionRole::Breakdown,
                    SectionRole::Chorus, SectionRole::Chorus, SectionRole::VampOut } },
                { FormArchetype::JazzStandardForm, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Bridge, SectionRole::Chorus, SectionRole::VampOut } },
                { FormArchetype::NeoSoulForm, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::Chorus, SectionRole::Breakdown,
                    SectionRole::VampOut } },
                { FormArchetype::BalladForm, {
                    SectionRole::Intro, SectionRole::Verse, SectionRole::Chorus,
                    SectionRole::Verse, SectionRole::Chorus, SectionRole::Bridge,
                    SectionRole::Chorus, SectionRole::VampOut } },
            };
            return f;
        }
    }

    const char* roleName (SectionRole role)
    {
        switch (role)
        {
            case SectionRole::Intro:     return "Intro";
            case SectionRole::Verse:     return "Verse";
            case SectionRole::PreChorus: return "Pre-Chorus";
            case SectionRole::Chorus:    return "Chorus";
            case SectionRole::Bridge:    return "Bridge";
            case SectionRole::Breakdown: return "Breakdown";
            case SectionRole::VampOut:   return "Outro Vamp";
            case SectionRole::Interlude: return "Interlude";
        }
        return "Section";
    }

    const SectionRoleProfile& sectionRoleProfile (SectionRole role)
    {
        return roleProfiles().at (role);
    }

    const std::vector<SectionRole>& formFor (FormArchetype form)
    {
        return forms().at (form);
    }

    const char* formName (FormArchetype form)
    {
        switch (form)
        {
            case FormArchetype::AabaClassic:          return "AABA Classic";
            case FormArchetype::VersePreChorusChorus: return "Verse/Pre/Chorus";
            case FormArchetype::GrooveBreakdownForm:  return "Groove/Breakdown";
            case FormArchetype::SteelyThroughComposed:return "Through-Composed";
            case FormArchetype::SylversDanceForm:     return "Dance Form";
            case FormArchetype::JazzStandardForm:     return "Jazz Standard";
            case FormArchetype::NeoSoulForm:          return "Neo-Soul";
            case FormArchetype::BalladForm:           return "Ballad";
        }
        return "Form";
    }

    // Mutable so loadWriterProfilesFromCsv() can extend it, matching how
    // Scale.cpp lets scales.csv extend the built-in scale library.
    static std::vector<WriterProfile>& mutableWriterProfiles()
    {
        static std::vector<WriterProfile> profiles = {
            { "angular-pop", "Angular Pop Architect", FormArchetype::VersePreChorusChorus, "jazz",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::PreChorus, 4 },
                { SectionRole::Chorus, 8 }, { SectionRole::Bridge, 8 }, { SectionRole::VampOut, 4 } },
              true, true, false, false, true, true },

            { "family-dance", "Family Dance Architect", FormArchetype::AabaClassic, "kin-harmony-early",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Bridge, 8 } },
              false, true, true, false, true, false },

            { "message-soul", "Message-Soul Cinematist", FormArchetype::GrooveBreakdownForm, "street-cinema",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Breakdown, 8 }, { SectionRole::VampOut, 16 } },
              false, false, true, true, true, false },

            { "murk-funk", "Murk-Funk Collective", FormArchetype::GrooveBreakdownForm, "gospel",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Breakdown, 8 }, { SectionRole::VampOut, 16 } },
              false, false, true, true, true, false },

            { "through-composed-studio", "Through-Composed Studio", FormArchetype::SteelyThroughComposed, "polished-jazzpop",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Interlude, 4 }, { SectionRole::Bridge, 8 }, { SectionRole::VampOut, 8 } },
              false, true, false, true, false, true },

            { "neo-soul-vamp", "Neo-Soul Vamp Architect", FormArchetype::NeoSoulForm, "behind-beat-neosoul",
              { { SectionRole::Intro, 8 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Breakdown, 8 }, { SectionRole::VampOut, 16 } },
              false, false, true, true, true, false },

            { "velvet-ballad-form", "Velvet Ballad Architect", FormArchetype::BalladForm, "velvet-ballad",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Bridge, 8 }, { SectionRole::VampOut, 8 } },
              false, true, false, true, true, false },

            { "silk-storm-form", "Silk Storm Architect", FormArchetype::AabaClassic, "silk-storm",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Bridge, 8 } },
              false, true, false, false, true, false },

            { "sparse-jazz-form", "Sparse Jazz Architect", FormArchetype::JazzStandardForm, "sparse-souljazz",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Bridge, 8 }, { SectionRole::VampOut, 8 } },
              false, false, false, true, false, false },

            { "street-cinema-form", "Street Cinema Architect", FormArchetype::GrooveBreakdownForm, "street-cinema",
              { { SectionRole::Intro, 4 }, { SectionRole::Verse, 8 }, { SectionRole::Chorus, 8 },
                { SectionRole::Breakdown, 8 }, { SectionRole::VampOut, 16 } },
              false, false, true, true, true, false },
        };
        return profiles;
    }

    // Legacy artist-derived writer ids kept only as load aliases.
    const std::map<std::string, std::string>& writerAliases()
    {
        static const std::map<std::string, std::string> aliases = {
            { "bacharach", "angular-pop" },
            { "sylvers", "family-dance" },
            { "mayfield", "message-soul" },
            { "sly_stone", "murk-funk" },
            { "steely_dan", "through-composed-studio" },
            { "dangelo", "neo-soul-vamp" },
            { "isley", "velvet-ballad-form" },
            { "winbush", "silk-storm-form" },
            { "ahmad_jamal", "sparse-jazz-form" },
            { "blaxploitation", "street-cinema-form" },
        };
        return aliases;
    }

    std::string canonicalWriterId (const std::string& id)
    {
        const auto it = writerAliases().find (id);
        return it != writerAliases().end() ? it->second : id;
    }

    const std::vector<WriterProfile>& writerProfiles()
    {
        return mutableWriterProfiles();
    }

    namespace
    {
        std::string lowered (const std::string& in)
        {
            std::string out = in;

            for (char& c : out)
                if (c >= 'A' && c <= 'Z')
                    c = (char) (c - 'A' + 'a');

            return out;
        }

        std::string trimmedField (const std::string& in)
        {
            const auto first = in.find_first_not_of (" \t\r");

            if (first == std::string::npos)
                return {};

            const auto last = in.find_last_not_of (" \t\r");
            return in.substr (first, last - first + 1);
        }

        std::vector<std::string> splitOn (const std::string& line, char separator)
        {
            std::vector<std::string> parts;
            std::string current;

            for (char c : line)
            {
                if (c == separator)
                {
                    parts.push_back (current);
                    current.clear();
                }
                else
                {
                    current += c;
                }
            }

            parts.push_back (current);
            return parts;
        }

        // Reverse lookups against the canonical spellings, so the enum names and
        // the file format cannot drift apart.
        bool formFromName (const std::string& name, FormArchetype& out)
        {
            const auto wanted = lowered (name);

            for (int i = 0; i <= (int) FormArchetype::BalladForm; ++i)
            {
                const auto form = (FormArchetype) i;

                if (lowered (formName (form)) == wanted)
                {
                    out = form;
                    return true;
                }
            }

            return false;
        }

        bool roleFromName (const std::string& name, SectionRole& out)
        {
            const auto wanted = lowered (name);

            for (int i = 0; i <= (int) SectionRole::Interlude; ++i)
            {
                const auto role = (SectionRole) i;

                if (lowered (roleName (role)) == wanted)
                {
                    out = role;
                    return true;
                }
            }

            return false;
        }

        void applyFlag (WriterProfile& profile, const std::string& flag)
        {
            if (flag == "metershifts")                   profile.meterShifts = true;
            else if (flag == "keychangeonbridge")        profile.keyChangeOnBridge = true;
            else if (flag == "breakdowntogroove")        profile.breakdownToGroove = true;
            else if (flag == "extendedvampoutro")        profile.extendedVampOutro = true;
            else if (flag == "hornsasharmonycarrier")    profile.hornsAsHarmonyCarrier = true;
            else if (flag == "chromaticinterludemodulation") profile.chromaticInterludeModulation = true;
        }
    }

    int loadWriterProfilesFromCsv (const std::string& path)
    {
        std::ifstream in (path);

        if (! in.is_open())
            return 0;

        int added = 0;
        std::string line;

        while (std::getline (in, line))
        {
            if (line.empty() || line[0] == '#')
                continue;

            const auto fields = splitOn (line, ',');

            if (fields.size() < 6)
                continue;

            WriterProfile profile;
            profile.id = trimmedField (fields[0]);
            profile.name = trimmedField (fields[1]);

            if (profile.id.empty() || profile.name.empty() || findWriter (profile.id) != nullptr)
                continue;

            if (! formFromName (trimmedField (fields[2]), profile.form))
                continue;

            profile.styleId = trimmedField (fields[3]);

            for (const auto& flag : splitOn (trimmedField (fields[4]), ';'))
                applyFlag (profile, lowered (trimmedField (flag)));

            for (const auto& entry : splitOn (trimmedField (fields[5]), ';'))
            {
                const auto trimmedEntry = trimmedField (entry);
                const auto equals = trimmedEntry.find ('=');

                if (equals == std::string::npos)
                    continue;

                SectionRole role;

                if (! roleFromName (trimmedField (trimmedEntry.substr (0, equals)), role))
                    continue;

                const int bars = std::atoi (trimmedField (trimmedEntry.substr (equals + 1)).c_str());

                if (bars > 0)
                    profile.sectionLengthBars[role] = bars;
            }

            // A writer with no section lengths would frame an empty song.
            if (profile.sectionLengthBars.empty())
                continue;

            mutableWriterProfiles().push_back (profile);
            ++added;
        }

        return added;
    }

    const WriterProfile* findWriter (const std::string& id)
    {
        const std::string canonical = canonicalWriterId (id);

        for (const auto& w : writerProfiles())
            if (w.id == canonical)
                return &w;

        return nullptr;
    }

    WriterProfile blendWriters (const std::vector<std::pair<std::string, double>>& writers)
    {
        if (writers.empty())
            return *findWriter ("bacharach");

        double total = 0.0;

        for (const auto& w : writers)
            total += w.second;

        const auto dominant = *std::max_element (writers.begin(), writers.end(),
                                                 [] (const auto& a, const auto& b) { return a.second < b.second; });

        const WriterProfile* base = findWriter (dominant.first);

        if (base == nullptr)
            base = findWriter ("bacharach");

        WriterProfile merged = *base;

        auto mergeDevice = [&writers, total] (bool WriterProfile::*member) -> bool
        {
            double support = 0.0;

            for (const auto& w : writers)
                if (const auto* p = findWriter (w.first))
                    if (p->*member)
                        support += w.second;

            return total > 0.0 ? (support / total) >= 0.3 : false;
        };

        merged.meterShifts                = mergeDevice (&WriterProfile::meterShifts);
        merged.keyChangeOnBridge          = mergeDevice (&WriterProfile::keyChangeOnBridge);
        merged.breakdownToGroove          = mergeDevice (&WriterProfile::breakdownToGroove);
        merged.extendedVampOutro          = mergeDevice (&WriterProfile::extendedVampOutro);
        merged.hornsAsHarmonyCarrier      = mergeDevice (&WriterProfile::hornsAsHarmonyCarrier);
        merged.chromaticInterludeModulation = mergeDevice (&WriterProfile::chromaticInterludeModulation);

        return merged;
    }

    WriterProfile resolveWriter (const std::string& writerId,
                                 const std::vector<std::pair<std::string, double>>& blend)
    {
        if (! blend.empty())
            return blendWriters (blend);

        if (const auto* writer = findWriter (writerId))
            return *writer;

        if (const auto* fallback = findWriter ("steely_dan"))
            return *fallback;

        return WriterProfile {};
    }

    FramedSong frameSong (const WriterProfile& profile, int maxSections)
    {
        FramedSong out;
        out.styleId = profile.styleId;

        const auto& roleSequence = formFor (profile.form);
        const int count = maxSections > 0 ? maxSections : (int) roleSequence.size();

        for (int i = 0; i < count; ++i)
        {
            const SectionRole role = roleSequence[(size_t) (i % roleSequence.size())];
            const auto& rp = sectionRoleProfile (role);

            SectionDef def;
            def.id = std::string (roleName (role)) + "_" + std::to_string (i);
            def.name = roleName (role);
            def.styleId = profile.styleId;
            def.role = role;
            def.beatsPerBar = 4;
            def.chordsPerBar = rp.chordsPerBar;
            def.complexity = rp.complexityBias;

            const auto lenIt = profile.sectionLengthBars.find (role);
            def.lengthBars = lenIt != profile.sectionLengthBars.end() ? lenIt->second : 8;

            if (role == SectionRole::Bridge && profile.keyChangeOnBridge)
                def.keyShift = 3;

            if (role == SectionRole::Interlude && profile.chromaticInterludeModulation)
                def.keyShift = 4;

            out.sections.push_back (def);
            out.roles.push_back (role);
        }

        return out;
    }
}
