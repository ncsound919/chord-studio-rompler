#include "PatchLibrary.h"
#include "Dx7FactoryPatches.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace cs::fm
{
    namespace
    {
        struct Env
        {
            int r1, r2, r3, r4;
            int l1, l2, l3, l4;
        };

        constexpr Env ENV_PLUCK   { 95, 72, 55, 72, 99, 72, 45, 0 };
        constexpr Env ENV_SUSTAIN { 95, 60, 50, 72, 99, 95, 90, 0 };
        constexpr Env ENV_SLOW    { 45, 55, 45, 55, 99, 90, 90, 0 };
        constexpr Env ENV_PERC    { 96, 82, 62, 76, 99, 52, 22, 0 };
        constexpr Env ENV_BELL    { 96, 58, 46, 62, 99, 72, 52, 0 };
        constexpr Env ENV_SHORT   { 98, 92, 84, 88, 99, 40,  0, 0 };

        struct OpSpec
        {
            double ratio = 1.0;
            int out = 0;
            Env env = ENV_SUSTAIN;
            int detune = 7;
            int kvs = 0;
            int rs = 0;
            int amp = 0;
            int mode = 0;
            int wave = 0;
        };

        int clampInt (int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

        void setOp (FMPatch& patch, int op, const OpSpec& spec)
        {
            auto& o = patch.op[(size_t) op];

            o.rate1 = clampInt (spec.env.r1, 0, 99);
            o.rate2 = clampInt (spec.env.r2, 0, 99);
            o.rate3 = clampInt (spec.env.r3, 0, 99);
            o.rate4 = clampInt (spec.env.r4, 0, 99);
            o.level1 = clampInt (spec.env.l1, 0, 99);
            o.level2 = clampInt (spec.env.l2, 0, 99);
            o.level3 = clampInt (spec.env.l3, 0, 99);
            o.level4 = clampInt (spec.env.l4, 0, 99);

            o.rateScale = clampInt (spec.rs, 0, 7);
            o.ampModSens = clampInt (spec.amp, 0, 3);
            o.keyVelSens = clampInt (spec.kvs, 0, 7);
            o.outputLevel = clampInt (spec.out, 0, 99);
            o.oscMode = clampInt (spec.mode, 0, 1);
            o.detune = clampInt (spec.detune, 0, 14);
            o.wave = clampInt (spec.wave, 0, 3);

            const double ratio = spec.ratio < 0.0 ? 0.0 : spec.ratio;

            if (ratio < 1.0)
                o.coarse = 0;
            else
                o.coarse = clampInt (static_cast<int> (ratio), 0, 31);

            o.fine = clampInt (static_cast<int> (std::lround ((ratio - std::floor (ratio)) * 100.0)), 0, 99);
        }

        FMPatch makePatch (const char* name, int algorithm, int feedback,
                           const std::array<OpSpec, 6>& ops,
                           int lfoSpeed = 0, int lfoDelay = 0, int lfoPitchDepth = 0,
                           int lfoAmpDepth = 0, int lfoWave = 0, int pitchModSens = 0)
        {
            FMPatch patch;

            for (int op = 0; op < 6; ++op)
                setOp (patch, op, ops[(size_t) op]);

            patch.algorithmIndex = clampInt (algorithm, 0, kNumAlgorithms - 1);
            patch.feedback = clampInt (feedback, 0, 7);
            patch.oscKeySync = 1;
            patch.transpose = 24;
            patch.pitchModSens = clampInt (pitchModSens, 0, 7);
            patch.lfoSpeed = clampInt (lfoSpeed, 0, 99);
            patch.lfoDelay = clampInt (lfoDelay, 0, 99);
            patch.lfoPitchDepth = clampInt (lfoPitchDepth, 0, 99);
            patch.lfoAmpDepth = clampInt (lfoAmpDepth, 0, 99);
            patch.lfoSync = 0;
            patch.lfoWave = clampInt (lfoWave, 0, 5);
            patch.pitchRate = { 0, 0, 0, 0 };
            patch.pitchLevel = { 50, 50, 50, 50 };

            patch.setName (name);
            return patch;
        }

        // Original CS-6 algorithms used by the factory bank.
        constexpr int ALG_PAIRS = 5;  // three 2-operator stacks
        constexpr int ALG_ADD   = 15; // six parallel carriers

        FMPatch makeAnalog (const char* name, AnalogPatch analog)
        {
            FMPatch patch;
            patch.engine = FMPatch::kEngineAnalog;
            patch.analog = analog;
            patch.setName (name);
            return patch;
        }

        std::string upper (std::string s)
        {
            std::transform (s.begin(), s.end(), s.begin(),
                            [] (unsigned char c) { return (char) std::toupper (c); });
            return s;
        }

        bool containsAny (const std::string& haystack, std::initializer_list<const char*> needles)
        {
            for (const char* n : needles)
                if (haystack.find (n) != std::string::npos)
                    return true;

            return false;
        }
    }

    std::string PatchLibrary::categorizeByName (const std::string& patchName)
    {
        const std::string n = upper (patchName);

        if (containsAny (n, { "BASS", "BAS ", "SUB" }))                       return "Bass";
        if (containsAny (n, { "PIANO", "EP", "E.P", "RHODES", "CLAV", "ORGAN", "HARPSI" })) return "Keys";
        if (containsAny (n, { "BRASS", "TRUMP", "HORN", "SAX", "TROMB" }))    return "Brass";
        if (containsAny (n, { "STRING", "PAD", "CHOIR", "VOCAL", "WARM", "GHOST" })) return "Pads";
        if (containsAny (n, { "LEAD", "SOLO", "SYN", "SAW" }))                return "Leads";
        if (containsAny (n, { "BELL", "CHIME", "GLOCK", "MARIMBA", "VIBE", "TUBUL", "CELEST" })) return "Bells";
        if (containsAny (n, { "PLUCK", "KOTO", "HARP", "GUITAR", "BANJO", "PIZZ" })) return "Plucks";
        if (containsAny (n, { "DRUM", "PERC", "TOM", "SNARE", "KICK", "HAT", "CYMB" })) return "Drums";
        if (containsAny (n, { "FX", "SPACE", "WIND", "NOISE", "SWEEP", "EFFECT", "SPACE" })) return "FX";

        return "Other";
    }

    void PatchLibrary::add (LibraryPatch patch)
    {
        items.push_back (std::move (patch));
    }

    void PatchLibrary::loadFactory()
    {
        items.clear();

        auto factory = [this] (const char* category, const char* name, int alg, int fb,
                               const std::array<OpSpec, 6>& ops,
                               int lfoSpeed = 0, int lfoDelay = 0, int lfoPitch = 0,
                               int lfoAmp = 0, int lfoWave = 0, int pms = 0)
        {
            LibraryPatch lp;
            lp.patch = makePatch (name, alg, fb, ops, lfoSpeed, lfoDelay, lfoPitch, lfoAmp, lfoWave, pms);
            lp.category = category;
            lp.source = "Factory";
            add (std::move (lp));
        };

        // --- Bass ---
        factory ("Bass", "BASS 1", ALG_PAIRS, 0,
                 { OpSpec { 1.0, 78, ENV_PLUCK }, OpSpec { 1.0, 99, ENV_PLUCK }, {}, {}, {}, {} });
        factory ("Bass", "SYNTH BASS", ALG_PAIRS, 6,
                 { OpSpec { 1.0, 85, ENV_PLUCK }, OpSpec { 1.0, 99, ENV_PLUCK },
                   OpSpec { 0.5, 60, ENV_PLUCK }, OpSpec { 0.5, 90, ENV_PLUCK }, {}, {} });
        factory ("Bass", "ACID BASS", ALG_PAIRS, 7,
                 { OpSpec { 2.0, 88, ENV_SHORT, 7, 0, 0, 0, 0, 1 }, OpSpec { 1.0, 99, ENV_SHORT }, {}, {}, {}, {} });

        // --- Keys ---
        factory ("Keys", "E.PIANO", ALG_PAIRS, 0,
                 { OpSpec { 1.0, 74, ENV_PERC }, OpSpec { 1.0, 99, ENV_PERC, 7, 2 },
                   OpSpec { 14.0, 58, ENV_PERC }, OpSpec { 1.0, 96, ENV_PERC }, {}, {} });
        factory ("Keys", "RHODES", ALG_PAIRS, 0,
                 { OpSpec { 1.0, 70, ENV_PERC, 5 }, OpSpec { 1.0, 99, ENV_PERC, 5, 2 },
                   OpSpec { 21.0, 50, ENV_PERC, 9 }, OpSpec { 1.0, 95, ENV_PERC, 9 }, {}, {} });
        factory ("Keys", "CLAV", ALG_PAIRS, 2,
                 { OpSpec { 1.0, 92, ENV_SHORT, 7, 7 }, OpSpec { 1.0, 99, ENV_SHORT, 7, 7 }, {}, {}, {}, {} });
        factory ("Keys", "ORGAN", ALG_ADD, 0,
                 { OpSpec { 1.0, 99, ENV_SUSTAIN }, OpSpec { 2.0, 72, ENV_SUSTAIN },
                   OpSpec { 4.0, 52, ENV_SUSTAIN }, OpSpec { 8.0, 34, ENV_SUSTAIN },
                   OpSpec { 3.0, 40, ENV_SUSTAIN }, OpSpec { 6.0, 28, ENV_SUSTAIN } });

        // --- Brass ---
        factory ("Brass", "BRASS", ALG_PAIRS, 0,
                 { OpSpec { 1.0, 72, ENV_SUSTAIN, 7, 2 }, OpSpec { 1.0, 99, ENV_SUSTAIN },
                   OpSpec { 1.0, 66, ENV_SUSTAIN, 5 }, OpSpec { 1.0, 96, ENV_SUSTAIN, 9 }, {}, {} });
        factory ("Brass", "SYNTHBRASS", ALG_PAIRS, 0,
                 { OpSpec { 2.0, 78, ENV_SUSTAIN }, OpSpec { 1.0, 99, ENV_SUSTAIN },
                   OpSpec { 1.0, 60, ENV_SUSTAIN, 5 }, OpSpec { 1.0, 92, ENV_SUSTAIN, 9 }, {}, {} });

        // --- Pads ---
        factory ("Pads", "STRINGS", ALG_ADD, 0,
                 { OpSpec { 1.0, 99, ENV_SLOW }, OpSpec { 2.0, 80, ENV_SLOW },
                   OpSpec { 3.0, 66, ENV_SLOW }, OpSpec { 4.0, 54, ENV_SLOW },
                   OpSpec { 1.0, 70, ENV_SLOW, 5 }, OpSpec { 2.0, 52, ENV_SLOW, 9 } });
        factory ("Pads", "WARM PAD", ALG_PAIRS, 0,
                 { OpSpec { 1.0, 55, ENV_SLOW }, OpSpec { 1.0, 99, ENV_SLOW, 5 },
                   OpSpec { 1.0, 50, ENV_SLOW, 9 }, OpSpec { 1.0, 90, ENV_SLOW, 9 }, {}, {} });
        factory ("Pads", "CHOIR", ALG_ADD, 0,
                 { OpSpec { 1.0, 99, ENV_SLOW }, OpSpec { 3.0, 70, ENV_SLOW },
                   OpSpec { 5.0, 60, ENV_SLOW, 5 }, OpSpec { 7.0, 45, ENV_SLOW, 9 },
                   OpSpec { 9.0, 30, ENV_SLOW }, OpSpec { 11.0, 25, ENV_SLOW } });

        // --- Leads ---
        factory ("Leads", "SYN LEAD", ALG_PAIRS, 6,
                 { OpSpec { 2.0, 86, ENV_SUSTAIN, 7, 2 }, OpSpec { 1.0, 99, ENV_SUSTAIN },
                   OpSpec { 3.0, 70, ENV_SUSTAIN }, OpSpec { 1.0, 95, ENV_SUSTAIN }, {}, {} });
        factory ("Leads", "SOLO LEAD", ALG_PAIRS, 4,
                 { OpSpec { 3.0, 80, ENV_SUSTAIN, 7, 3 }, OpSpec { 1.0, 99, ENV_SUSTAIN }, {}, {}, {}, {} });

        // --- Bells ---
        factory ("Bells", "BELL", ALG_PAIRS, 0,
                 { OpSpec { 3.5, 82, ENV_BELL }, OpSpec { 1.0, 99, ENV_BELL },
                   OpSpec { 7.0, 60, ENV_BELL }, OpSpec { 1.0, 90, ENV_BELL }, {}, {} });
        factory ("Bells", "MARIMBA", ALG_PAIRS, 0,
                 { OpSpec { 4.0, 60, ENV_SHORT }, OpSpec { 1.0, 99, ENV_SHORT }, {}, {}, {}, {} });
        factory ("Bells", "TUBULAR", ALG_PAIRS, 0,
                 { OpSpec { 7.0, 72, ENV_BELL }, OpSpec { 1.0, 99, ENV_BELL }, {}, {}, {}, {} });

        // --- Plucks ---
        factory ("Plucks", "KOTO", ALG_PAIRS, 0,
                 { OpSpec { 1.5, 68, ENV_SHORT, 7, 3, 0, 0, 0, 1 }, OpSpec { 1.0, 99, ENV_SHORT }, {}, {}, {}, {} });
        factory ("Plucks", "HARP", ALG_PAIRS, 0,
                 { OpSpec { 2.0, 58, ENV_PLUCK }, OpSpec { 1.0, 99, ENV_PLUCK }, {}, {}, {}, {} });

        // --- FX ---
        factory ("FX", "SPACE", ALG_PAIRS, 7,
                 { OpSpec { 1.0, 50, ENV_SLOW }, OpSpec { 3.0, 90, ENV_SLOW }, {}, {}, {}, {} },
                 30, 0, 0, 20, 0, 5);
        factory ("FX", "WIND", ALG_ADD, 0,
                 { OpSpec { 1.0, 80, ENV_SLOW }, OpSpec { 7.0, 60, ENV_SLOW },
                   OpSpec { 13.0, 45, ENV_SLOW }, OpSpec { 19.0, 35, ENV_SLOW }, {}, {} },
                 20, 40, 30, 40, 0);

        // --- Analog chip (Juno / Moog) ---
        auto analog = [this] (const char* category, const char* name, AnalogPatch a)
        {
            LibraryPatch lp;
            lp.patch = makeAnalog (name, a);
            lp.category = category;
            lp.source = "Factory";
            add (std::move (lp));
        };

        {
            AnalogPatch a; // JUNO PAD: detuned saws, slow filter, chorus
            a.model = 0;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 80; a.osc2Detune = 58;
            a.subLevel = 30;
            a.cutoff = 82; a.resonance = 18; a.filterEnvAmount = 108; a.filterKeyTrack = 45;
            a.fAttack = 45; a.fDecay = 82; a.fSustain = 55; a.fRelease = 80;
            a.aAttack = 82; a.aDecay = 85; a.aSustain = 85; a.aRelease = 85;
            a.lfoRate = 18; a.lfoFilter = 8; a.pwmDepth = 20; a.chorus = 65; a.volume = 78;
            analog ("Pads", "JUNO PAD", a);
        }

        {
            AnalogPatch a; // MOOG BASS: saw+saw+sub, ladder, punchy
            a.model = 1;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 70; a.osc2Detune = 46;
            a.osc3Wave = 0; a.osc3Level = 60; a.osc3Detune = 50;
            a.cutoff = 52; a.resonance = 34; a.filterEnvAmount = 150; a.filterKeyTrack = 30;
            a.fAttack = 0; a.fDecay = 64; a.fSustain = 10; a.fRelease = 58;
            a.aAttack = 0; a.aDecay = 67; a.aSustain = 70; a.aRelease = 60;
            a.drive = 30; a.chorus = 0; a.volume = 82;
            analog ("Bass", "MOOG BASS", a);
        }

        {
            AnalogPatch a; // JUNO LEAD: pulse with PWM
            a.model = 0;
            a.osc1Wave = 2; a.osc2Wave = 2; a.osc2Level = 60; a.osc2Detune = 54;
            a.pulseWidth = 40; a.pwmDepth = 45;
            a.cutoff = 92; a.resonance = 26; a.filterEnvAmount = 120; a.filterKeyTrack = 55;
            a.fAttack = 2; a.fDecay = 67; a.fSustain = 40; a.fRelease = 67;
            a.aAttack = 2; a.aDecay = 70; a.aSustain = 90; a.aRelease = 67;
            a.lfoRate = 24; a.lfoFilter = 10; a.chorus = 45; a.glide = 12; a.volume = 80;
            analog ("Leads", "JUNO LEAD", a);
        }

        {
            AnalogPatch a; // MOOG LEAD: three oscillators, glide
            a.model = 1;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 65; a.osc2Detune = 56;
            a.osc3Wave = 1; a.osc3Level = 55; a.osc3Detune = 44;
            a.cutoff = 78; a.resonance = 30; a.filterEnvAmount = 135; a.filterKeyTrack = 45;
            a.fAttack = 2; a.fDecay = 70; a.fSustain = 45; a.fRelease = 70;
            a.aAttack = 2; a.aDecay = 72; a.aSustain = 88; a.aRelease = 70;
            a.drive = 22; a.glide = 20; a.chorus = 20; a.volume = 80;
            analog ("Leads", "MOOG LEAD", a);
        }

        {
            AnalogPatch a; // JUNO STRINGS: wide saws + strong chorus
            a.model = 0;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 85; a.osc2Detune = 62;
            a.subLevel = 40;
            a.cutoff = 88; a.resonance = 12; a.filterEnvAmount = 104; a.filterKeyTrack = 40;
            a.fAttack = 79; a.fDecay = 88; a.fSustain = 65; a.fRelease = 88;
            a.aAttack = 85; a.aDecay = 89; a.aSustain = 90; a.aRelease = 89;
            a.lfoRate = 14; a.pwmDepth = 25; a.chorus = 80; a.volume = 76;
            analog ("Pads", "JUNO STRINGS", a);
        }

        // Loudness trims (patch.volume, 0.4 dB per step around 80). Measured,
        // not by ear: the loudest 30 ms RMS of C4 at velocity 0.8 brought to
        // about -22 dBFS, capped at +7.6 dB and so a 4-note chord stays below
        // 0.8 peak (M13). The pluck/short-envelope patches (ACID BASS, CLAV,
        // MARIMBA, KOTO) hit the cap and stay 8-15 dB under: their envelopes
        // die in tens of milliseconds, which is a sound-design fix, not a trim.
        static const std::pair<const char*, int> kTrims[] = {
            { "BASS 1", 92 },
            { "SYNTH BASS", 87 },
            { "ACID BASS", 99 },
            { "E.PIANO", 99 },
            { "RHODES", 99 },
            { "CLAV", 99 },
            { "ORGAN", 79 },
            { "BRASS", 77 },
            { "SYNTHBRASS", 81 },
            { "STRINGS", 71 },
            { "WARM PAD", 93 },
            { "CHOIR", 79 },
            { "SYN LEAD", 78 },
            { "SOLO LEAD", 84 },
            { "BELL", 83 },
            { "MARIMBA", 99 },
            { "TUBULAR", 92 },
            { "KOTO", 99 },
            { "HARP", 99 },
            { "SPACE", 99 },
            { "WIND", 88 },
            { "JUNO PAD", 99 },
            { "MOOG BASS", 92 },
            { "JUNO LEAD", 99 },
            { "MOOG LEAD", 86 },
            { "JUNO STRIN", 99 },
        };

        for (auto& item : items)
            for (const auto& [name, volume] : kTrims)
                if (item.patch.getName() == name)
                    item.patch.volume = volume;

        // Factory voices recovered from the Yamaha DX7 VoiceROM cartridge
        // EPROMs.  The records are stored verbatim in Dx7FactoryPatches.cpp and
        // decoded with the documented 128-byte DX7 layout; every operator
        // parameter is exact.  The CS-6 engine has 16 topologies against the
        // DX7's 32, so the algorithm index is mapped to the nearest CS-6
        // routing (see docs/ROM_PRESETS.md).
        std::vector<dx7factory::FactoryVoice> romVoices;
        dx7factory::appendFactoryVoices (romVoices);

        for (auto& voice : romVoices)
        {
            LibraryPatch lp;
            lp.patch = std::move (voice.patch);
            lp.category = voice.sourceName;
            lp.source = "DX7 VoiceROM";
            add (std::move (lp));
        }
    }

    const LibraryPatch* PatchLibrary::at (int index) const
    {
        if (index < 0 || index >= (int) items.size())
            return nullptr;

        return &items[(size_t) index];
    }

    std::vector<PatchLibrary::Category> PatchLibrary::categories() const
    {
        std::vector<Category> result;

        for (const auto& item : items)
        {
            auto it = std::find_if (result.begin(), result.end(),
                                    [&] (const Category& c) { return c.name == item.category; });

            if (it == result.end())
                result.push_back ({ item.category, 1 });
            else
                it->count += 1;
        }

        return result;
    }

    void PatchLibrary::scanDirectory (const std::string& root)
    {
        namespace fs = std::filesystem;

        items.erase (std::remove_if (items.begin(), items.end(),
                                     [] (const LibraryPatch& p) { return p.source != "Factory"; }),
                     items.end());

        std::error_code ec;

        if (! fs::is_directory (root, ec))
            return;

        const fs::path rootPath (root);
        std::vector<fs::path> files;

        for (fs::recursive_directory_iterator it (rootPath, ec), end; it != end; it.increment (ec))
        {
            if (ec)
                break;

            if (! it->is_regular_file (ec))
                continue;

            auto ext = it->path().extension().string();
            std::transform (ext.begin(), ext.end(), ext.begin(),
                            [] (unsigned char c) { return (char) std::tolower (c); });

            if (ext == ".cspatch")
                files.push_back (it->path());
        }

        std::sort (files.begin(), files.end());

        for (const auto& path : files)
        {
            std::error_code sizeEc;
            const auto fileSize = fs::file_size (path, sizeEc);

            if (sizeEc || fileSize == 0 || fileSize > 64 * 1024)
                continue;

            std::ifstream in (path, std::ios::binary);

            if (! in)
                continue;

            const std::string text ((std::istreambuf_iterator<char> (in)),
                                    std::istreambuf_iterator<char>());

            FMPatch patch;

            if (! FMPatch::deserialize (text, patch))
                continue;

            const auto parent = path.parent_path();
            std::string folderCategory;

            if (parent != rootPath && ! parent.filename().empty())
                folderCategory = parent.filename().string();

            LibraryPatch lp;
            lp.patch = patch;
            lp.category = folderCategory.empty() ? categorizeByName (patch.getName()) : folderCategory;
            lp.source = path.filename().string();
            add (std::move (lp));
        }
    }
}
