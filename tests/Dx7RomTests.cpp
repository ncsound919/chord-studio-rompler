// Headless tests for the DX7 factory-ROM decoder and its patch-library wiring.
//
// Deliberately JUCE-free: FMPatch, AlgorithmInfo, PatchLibrary and the
// generated Dx7FactoryPatches data source are plain C++, so this builds and
// runs without a JUCE checkout (see CMakeLists.txt, target RomDx7Tests).
#include "Dx7FactoryPatches.h"
#include "PatchLibrary.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    int checks = 0;
    int failures = 0;

    void check (bool condition, const char* label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("FAIL: %s\n", label);
        }
    }

    // Independent encoder.  Mirrors tools/rom_extract_dx7.py's encode_voice;
    // if either the decoder or this encoder has a field wrong, the byte
    // comparison against the ROM fails.
    std::vector<unsigned char> encodeVoice (const cs::fm::FMPatch& patch)
    {
        std::vector<unsigned char> rec (128, 0);

        for (int opNumber = 1; opNumber <= 6; ++opNumber)
        {
            const auto& o = patch.op[(size_t) (opNumber - 1)];
            const int base = (6 - opNumber) * 17;

            rec[(size_t) base + 0] = (unsigned char) o.rate1;
            rec[(size_t) base + 1] = (unsigned char) o.rate2;
            rec[(size_t) base + 2] = (unsigned char) o.rate3;
            rec[(size_t) base + 3] = (unsigned char) o.rate4;
            rec[(size_t) base + 4] = (unsigned char) o.level1;
            rec[(size_t) base + 5] = (unsigned char) o.level2;
            rec[(size_t) base + 6] = (unsigned char) o.level3;
            rec[(size_t) base + 7] = (unsigned char) o.level4;
            rec[(size_t) base + 8] = (unsigned char) o.breakPoint;
            rec[(size_t) base + 9] = (unsigned char) o.leftDepth;
            rec[(size_t) base + 10] = (unsigned char) o.rightDepth;
            rec[(size_t) base + 11] = (unsigned char) ((o.leftCurve & 3) | ((o.rightCurve & 3) << 2));
            rec[(size_t) base + 12] = (unsigned char) ((o.rateScale & 7) | ((o.detune & 15) << 3));
            rec[(size_t) base + 13] = (unsigned char) ((o.ampModSens & 3) | ((o.keyVelSens & 7) << 2));
            rec[(size_t) base + 14] = (unsigned char) o.outputLevel;
            rec[(size_t) base + 15] = (unsigned char) ((o.oscMode & 1) | ((o.coarse & 31) << 1));
            rec[(size_t) base + 16] = (unsigned char) o.fine;
        }

        for (int i = 0; i < 4; ++i)
        {
            rec[(size_t) 102 + (size_t) i] = (unsigned char) patch.pitchRate[(size_t) i];
            rec[(size_t) 106 + (size_t) i] = (unsigned char) patch.pitchLevel[(size_t) i];
        }

        rec[110] = 0;   // algorithm: recovered from the panel number below
        rec[111] = (unsigned char) ((patch.feedback & 7) | ((patch.oscKeySync & 1) << 3));
        rec[112] = (unsigned char) patch.lfoSpeed;
        rec[113] = (unsigned char) patch.lfoDelay;
        rec[114] = (unsigned char) patch.lfoPitchDepth;
        rec[115] = (unsigned char) patch.lfoAmpDepth;
        rec[116] = (unsigned char) ((patch.lfoSync & 1) | ((patch.lfoWave & 7) << 1)
                                    | ((patch.pitchModSens & 7) << 4));
        rec[117] = (unsigned char) patch.transpose;

        const std::string name = patch.getName();
        for (size_t i = 0; i < 10; ++i)
            rec[118 + i] = (unsigned char) (i < name.size() ? name[i] : ' ');

        return rec;
    }
}

int main()
{
    // 1. The embedded bank decodes to the documented voice count.
    check (cs::fm::dx7factory::voiceCount() == 128, "dx7: 128 factory voices in the ROM");
    check (cs::fm::dx7factory::kRomSize == 16384, "dx7: ROM is 4 banks x 4096 bytes");
    check (cs::fm::dx7factory::kNumBanks == 4, "dx7: four 32-voice banks");

    std::vector<cs::fm::dx7factory::FactoryVoice> voices;
    cs::fm::dx7factory::appendFactoryVoices (voices);

    check (voices.size() == 128, "dx7: decoder yields one patch per voice");
    std::printf ("  dx7: decoded %d voices\n", (int) voices.size());

    // 2. Checksums: the same values the Python extractor reports.
    std::printf ("  dx7: rom fnv1a32 0x%08X, decoded fnv1a32 0x%08X\n",
                 cs::fm::dx7factory::romFnv1a(), cs::fm::dx7factory::decodedFnv1a());

    check (cs::fm::dx7factory::romFnv1a() == 0x94A57F70u,
           "dx7: ROM FNV-1a matches the extractor's checksum");
    check (cs::fm::dx7factory::decodedFnv1a() == 0x012837DEu,
           "dx7: decoded FNV-1a matches the extractor's checksum");

    // 3. Every voice is structurally sane.
    {
        bool sane = true;
        bool banksCovered[4] = { false, false, false, false };

        for (const auto& v : voices)
        {
            sane = sane && ! v.patch.getName().empty()
                   && v.patch.algorithmIndex >= 0
                   && v.patch.algorithmIndex < cs::fm::kNumAlgorithms
                   && v.dx7Algorithm >= 1 && v.dx7Algorithm <= 32
                   && v.patch.feedback >= 0 && v.patch.feedback <= 7
                   && v.bank >= 0 && v.bank < 4
                   && v.bankVoice >= 0 && v.bankVoice < 32;

            if (v.bank >= 0 && v.bank < 4)
                banksCovered[v.bank] = true;
        }

        check (sane, "dx7: every patch has a name, a valid algorithm and feedback");
        check (banksCovered[0] && banksCovered[1] && banksCovered[2] && banksCovered[3],
               "dx7: all four banks contribute voices");
    }

    // 4. Known factory voices decode to the documented values.
    {
        struct Expected
        {
            int index;
            const char* name;
            int dx7Algorithm;
            int cs6Algorithm;
            int feedback;
        };

        const Expected expected[] = {
            { 0,  "BRASS   1", 22, 6, 7 },   // VoiceROM 1 Bank A #1
            { 10, "E.PIANO 1",  5, 5, 6 },   // VoiceROM 1 Bank A #11
            { 32, "PIANO   4", 18, 0, 5 },   // VoiceROM 1 Bank B #1
            { 64, "PICCOLO",    5, 5, 0 },   // VoiceROM 2 Bank A #1
            { 96, "SYN-LEAD 2", 22, 6, 7 },  // VoiceROM 2 Bank B #1
            { 127, "EXPLOSION", 16, 0, 3 },  // VoiceROM 2 Bank B #32
        };

        bool ok = true;

        for (const auto& e : expected)
        {
            const auto& v = voices[(size_t) e.index];
            const bool match = v.patch.getName() == e.name
                               && v.dx7Algorithm == e.dx7Algorithm
                               && v.patch.algorithmIndex == e.cs6Algorithm
                               && v.patch.feedback == e.feedback;

            if (! match)
                std::printf ("  dx7 mismatch at %d: '%s' dx7alg %d cs6 %d fb %d\n",
                             e.index, v.patch.getName().c_str(), v.dx7Algorithm,
                             v.patch.algorithmIndex, v.patch.feedback);

            ok = ok && match;
        }

        check (ok, "dx7: known factory voices decode to their documented values");
    }

    // 5. Round-trip: the decoded fields re-encode to the original ROM bytes.
    {
        bool exact = true;
        int firstBad = -1;

        for (int i = 0; i < (int) voices.size(); ++i)
        {
            auto rec = encodeVoice (voices[(size_t) i].patch);
            rec[110] = (unsigned char) (voices[(size_t) i].dx7Algorithm - 1);

            if (std::memcmp (rec.data(), cs::fm::dx7factory::kRom + (size_t) i * 128, 128) != 0)
            {
                exact = false;

                if (firstBad < 0)
                    firstBad = i;
            }
        }

        if (firstBad >= 0)
            std::printf ("  dx7 round-trip first mismatch at voice %d\n", firstBad);

        check (exact, "dx7: decode -> encode round-trips byte-for-byte for all 128 voices");
    }

    // 6. Corrupt records are rejected, never repaired.
    {
        unsigned char bad[128];
        std::memset (bad, 0x00, sizeof (bad));

        // Fill a valid-looking name so the name check is not what rejects it.
        for (int i = 118; i < 128; ++i)
            bad[i] = (unsigned char) ' ';

        bad[110] = 200;   // algorithm out of range
        cs::fm::FMPatch patch;
        int alg = 0;
        check (! cs::fm::dx7factory::decodeVoice (bad, patch, alg),
               "dx7: an out-of-range algorithm is rejected");

        std::memset (bad, 0x00, sizeof (bad));
        bad[110] = 0;
        check (! cs::fm::dx7factory::decodeVoice (bad, patch, alg),
               "dx7: a non-printable voice name is rejected");
    }

    // 7. The patch library actually serves the ROM voices.
    {
        cs::fm::PatchLibrary library;
        library.loadFactory();

        int romEntries = 0;
        bool foundBrass1 = false;

        for (const auto& item : library.patches())
        {
            if (item.source == "DX7 VoiceROM")
            {
                ++romEntries;

                if (item.patch.getName() == "BRASS   1")
                    foundBrass1 = true;
            }
        }

        std::printf ("  dx7: patch library has %d entries (%d from the ROM)\n",
                     (int) library.patches().size(), romEntries);

        check (romEntries == 128, "dx7: PatchLibrary exposes all 128 ROM voices");
        check (foundBrass1, "dx7: PatchLibrary contains BRASS 1 from the ROM");

        const auto categories = library.categories();
        bool bankCategory = false;

        for (const auto& c : categories)
            bankCategory = bankCategory || (c.name == "VoiceROM 1 Bank A" && c.count == 32);

        check (bankCategory, "dx7: ROM voices are grouped by source bank");
    }

    std::printf ("\nDx7RomTests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
