// GENERATED FILE - do not edit by hand.
// Regenerate with: python tools/rom_extract_dx7.py
//
// Yamaha DX7 factory voice banks recovered from the VoiceROM cartridge EPROM
// dumps.  Data only: the 128-byte voice records are stored verbatim and
// decoded at load time by the documented DX7 layout (see
// docs/ROM_PRESETS.md).  No Yamaha code is used.
#pragma once

#include "FMPatch.h"

#include <cstddef>
#include <string>
#include <vector>

namespace cs::fm::dx7factory
{
    inline constexpr int kNumBanks = 4;
    inline constexpr int kVoicesPerBank = 32;
    inline constexpr int kNumVoices = 128;
    inline constexpr int kRomSize = 16384;

    extern const unsigned char kRom[kRomSize];
    extern const unsigned char kAlgorithmMap[32];
    extern const char* const kBankNames[kNumBanks];

    // Total number of decoded voices (128).
    int voiceCount();

    // Decodes one 128-byte record.  Returns false if any field is out of the
    // documented range (a corrupt record is never "repaired").
    bool decodeVoice (const unsigned char* record, FMPatch& out, int& dx7Algorithm);

    struct FactoryVoice
    {
        FMPatch patch;
        int bank = 0;
        int bankVoice = 0;
        int dx7Algorithm = 1;   // 1..32, as printed on the DX7
        std::string sourceName;
    };

    // Decodes every voice in kRom.  `dx7` is the panel algorithm number.
    void appendFactoryVoices (std::vector<FactoryVoice>& out);

    // FNV-1a over the concatenated ROM banks, and over the decoded fields.
    // The decoded digest is produced by tools/rom_extract_dx7.py as well, so
    // equality proves both decoders agree.
    unsigned romFnv1a();
    unsigned decodedFnv1a();
}
