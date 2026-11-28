#!/usr/bin/env python3
"""Extract Yamaha DX7 factory voices from EPROM dumps.

Format
------
The DX7 voice-ROM cartridge EPROMs (and the 32-voice bulk-dump layout) store
one voice per **128-byte unpacked record**, 32 voices per 4 KiB bank.  The
layout is the documented Yamaha DX7 voice layout:

    offset  size  field
    0..101  102   6 operators x 17 bytes, stored OP6 first (OP6..OP1)
    102..105   4  pitch EG rates 1..4
    106..109   4  pitch EG levels 1..4
    110        1  algorithm (0..31; the panel shows 1..32)
    111        1  bit0-2 feedback, bit3 oscillator key sync
    112        1  LFO speed
    113        1  LFO delay
    114        1  LFO pitch mod depth
    115        1  LFO amp mod depth
    116        1  bit0 LFO sync, bits1-3 LFO wave, bits4-6 pitch mod sens
    117        1  transpose (0..48, 24 = centre)
    118..127  10  voice name (ASCII, space padded)

    operator (17 bytes, at record offset (6 - op_number) * 17):
    0..3   4  EG rates 1..4          (0..99)
    4..7   4  EG levels 1..4         (0..99)
    8      1  break point            (0..99)
    9      1  left depth             (0..99)
    10     1  right depth            (0..99)
    11     1  bit0-1 left curve, bit2-3 right curve (0..3)
    12     1  bit0-2 rate scaling (0..7), bit3-6 detune (0..14, 7 = centre)
    13     1  bit0-1 amp mod sens (0..3), bit2-4 key velocity sens (0..7)
    14     1  output level           (0..99)
    15     1  bit0 osc mode, bit1-5 frequency coarse (0..31)
    16     1  frequency fine         (0..99)

Everything is decoded verbatim: no value is estimated, interpolated or
invented.  A record that fails the range checks is reported, never patched up.

Usage
-----
    python tools/rom_extract_dx7.py             # decode + write generated files
    python tools/rom_extract_dx7.py --check     # verify generated files are current
    python tools/rom_extract_dx7.py --scan DIR  # also report undecodable ROMs
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys

# ---------------------------------------------------------------------------
# Archive locations.  These are the four DX7 factory VoiceROM cartridge banks
# ("MASTER GROUP", "KEYBOARD & PLUCKED GROUP", "ORCHESTRAL & PERCUSSIVE GROUP",
# "SYNTH, COMPLEX & EFFECTS GROUP").  Each file is 4096 bytes = 32 voices.
# ---------------------------------------------------------------------------
DEFAULT_ARCHIVE = r"C:\Users\Asus\Downloads\sounds"
VOICE_ROM_DIR = "yamaha_dx7_voicerom_cartridges"

BANKS = [
    # (bank label, category group, relative path)
    ("VoiceROM 1 Bank A", "Master", "yamaha_dx7_voicerom1_bank-a.bin"),
    ("VoiceROM 1 Bank B", "Keyboard & Plucked", "yamaha_dx7_voicerom1_bank-b.bin"),
    ("VoiceROM 2 Bank A", "Orchestral & Percussive", "yamaha_dx7_voicerom2_bank-a.bin"),
    ("VoiceROM 2 Bank B", "Synth, Complex & Effects", "yamaha_dx7_voicerom2_bank-b.bin"),
]

VOICE_SIZE = 128
VOICES_PER_BANK = 32
BANK_SIZE = VOICE_SIZE * VOICES_PER_BANK  # 4096

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
JSON_OUT = os.path.join(PROJECT_ROOT, "assets", "rom", "dx7_factory_voices.json")
CPP_DIR = os.path.join(PROJECT_ROOT, "Source", "ChordStudio-master", "Source", "audio", "fm")
CPP_H = os.path.join(CPP_DIR, "Dx7FactoryPatches.h")
CPP_CPP = os.path.join(CPP_DIR, "Dx7FactoryPatches.cpp")

# DX7 algorithm (1..32) -> CS-6 algorithm index (0..15).
#
# The DX7 routing graph for all 32 algorithms was decoded from the Dexed/msfa
# engine's own routing table (Source/msfa/fm_core.cc, `FmCore::algorithms`:
# per-operator out-bus/in-bus/add/feedback flags, ops[0] = OP6, ops[5] = OP1).
# Cross-checked against the DX7 chart table published in the Dexed-py project
# and the q library docs; all three agree once the bus flags are decoded.
#
# The CS-6 engine has 16 topologies against the DX7's 32, so each DX7
# algorithm is mapped to the CS-6 entry with the closest carrier set,
# modulation edges and stack depth (score = 3*shared carriers + 2*shared
# edges - 2*carrier differences - edge differences, ties to the lower CS-6
# index). Exact topology matches: DX7 1,2 -> CS-6 9; 3,4 -> 3; 5,6 -> 6;
# 32 -> 16. The rest keep every operator parameter exactly; only the routing
# differs. Frozen here so a decoded patch never changes meaning between builds.
DX7_TO_CS6 = [
    8, 8, 2, 2, 5, 5, 8, 8, 8, 2, 2, 8, 8, 8, 8, 0,
    0, 0, 4, 3, 3, 6, 3, 6, 6, 3, 3, 11, 6, 7, 6, 15,
]

OP_FIRST = 102
COMMON_LEN = 26


class DecodeError(ValueError):
    pass


def _u8(data: bytes, offset: int) -> int:
    return data[offset]


def decode_operator(rec: bytes, op_number: int) -> dict:
    """op_number is 1..6 as printed on the DX7 panel."""
    base = (6 - op_number) * 17
    b = rec[base:base + 17]
    return {
        "op": op_number,
        "rate1": b[0], "rate2": b[1], "rate3": b[2], "rate4": b[3],
        "level1": b[4], "level2": b[5], "level3": b[6], "level4": b[7],
        "breakPoint": b[8],
        "leftDepth": b[9], "rightDepth": b[10],
        "leftCurve": b[11] & 0x03, "rightCurve": (b[11] >> 2) & 0x03,
        "rateScale": b[12] & 0x07, "detune": (b[12] >> 3) & 0x0F,
        "ampModSens": b[13] & 0x03, "keyVelSens": (b[13] >> 2) & 0x07,
        "outputLevel": b[14],
        "oscMode": b[15] & 0x01, "coarse": (b[15] >> 1) & 0x1F,
        "fine": b[16],
        "wave": 0,
    }


def encode_operator(op: dict) -> bytes:
    b = bytearray(17)
    b[0], b[1], b[2], b[3] = op["rate1"], op["rate2"], op["rate3"], op["rate4"]
    b[4], b[5], b[6], b[7] = op["level1"], op["level2"], op["level3"], op["level4"]
    b[8] = op["breakPoint"]
    b[9] = op["leftDepth"]
    b[10] = op["rightDepth"]
    b[11] = (op["leftCurve"] & 0x03) | ((op["rightCurve"] & 0x03) << 2)
    b[12] = (op["rateScale"] & 0x07) | ((op["detune"] & 0x0F) << 3)
    b[13] = (op["ampModSens"] & 0x03) | ((op["keyVelSens"] & 0x07) << 2)
    b[14] = op["outputLevel"]
    b[15] = (op["oscMode"] & 0x01) | ((op["coarse"] & 0x1F) << 1)
    b[16] = op["fine"]
    return bytes(b)


def decode_voice(rec: bytes, index: int, bank_label: str, bank_voice: int) -> dict:
    if len(rec) != VOICE_SIZE:
        raise DecodeError(f"voice {index}: expected {VOICE_SIZE} bytes, got {len(rec)}")

    ops = [decode_operator(rec, n) for n in range(1, 7)]

    # Pitch EG + common parameters.
    pitch_rate = list(rec[102:106])
    pitch_level = list(rec[106:110])
    algorithm_dx7 = rec[110] + 1
    if not 1 <= algorithm_dx7 <= 32:
        raise DecodeError(f"algorithm out of range: {algorithm_dx7}")
    feedback = rec[111] & 0x07
    key_sync = (rec[111] >> 3) & 0x01
    lfo_speed = rec[112]
    lfo_delay = rec[113]
    lfo_pitch = rec[114]
    lfo_amp = rec[115]
    lfo_sync = rec[116] & 0x01
    lfo_wave = (rec[116] >> 1) & 0x07
    pitch_mod_sens = (rec[116] >> 4) & 0x07
    transpose = rec[117]
    raw_name = rec[118:128]
    name = raw_name.decode("ascii", errors="replace")

    voice = {
        "index": index,
        "bank": bank_label,
        "bankVoice": bank_voice,
        "name": name.rstrip(),
        "rawName": name,
        "algorithm": algorithm_dx7,
        "algorithmIndex": DX7_TO_CS6[algorithm_dx7 - 1],
        "feedback": feedback,
        "oscKeySync": key_sync,
        "transpose": transpose,
        "pitchModSens": pitch_mod_sens,
        "lfoSpeed": lfo_speed,
        "lfoDelay": lfo_delay,
        "lfoPitchDepth": lfo_pitch,
        "lfoAmpDepth": lfo_amp,
        "lfoSync": lfo_sync,
        "lfoWave": lfo_wave,
        "pitchRate": pitch_rate,
        "pitchLevel": pitch_level,
        "operators": ops,
    }

    validate_voice(voice, raw_name)
    return voice


def _need(cond: bool, msg: str) -> None:
    if not cond:
        raise DecodeError(msg)


def validate_voice(v: dict, raw_name: bytes) -> None:
    _need(1 <= v["algorithm"] <= 32, f"algorithm out of range: {v['algorithm']}")
    _need(0 <= v["feedback"] <= 7, f"feedback out of range: {v['feedback']}")
    _need(v["oscKeySync"] in (0, 1), "osc key sync out of range")
    _need(0 <= v["transpose"] <= 48, f"transpose out of range: {v['transpose']}")
    _need(0 <= v["pitchModSens"] <= 7, "pitch mod sens out of range")
    _need(0 <= v["lfoSpeed"] <= 99, "LFO speed out of range")
    _need(0 <= v["lfoDelay"] <= 99, "LFO delay out of range")
    _need(0 <= v["lfoPitchDepth"] <= 99, "LFO pitch depth out of range")
    _need(0 <= v["lfoAmpDepth"] <= 99, "LFO amp depth out of range")
    _need(v["lfoSync"] in (0, 1), "LFO sync out of range")
    _need(0 <= v["lfoWave"] <= 5, f"LFO wave out of range: {v['lfoWave']}")
    _need(all(0 <= x <= 99 for x in v["pitchRate"]), "pitch EG rate out of range")
    _need(all(0 <= x <= 99 for x in v["pitchLevel"]), "pitch EG level out of range")
    _need(all(0x20 <= c < 0x7F for c in raw_name),
          f"voice name is not printable ASCII: {raw_name!r}")

    for op in v["operators"]:
        n = op["op"]
        for key in ("rate1", "rate2", "rate3", "rate4",
                    "level1", "level2", "level3", "level4"):
            _need(0 <= op[key] <= 99, f"OP{n} {key} out of range: {op[key]}")
        _need(0 <= op["breakPoint"] <= 99, f"OP{n} break point out of range")
        _need(0 <= op["leftDepth"] <= 99, f"OP{n} left depth out of range")
        _need(0 <= op["rightDepth"] <= 99, f"OP{n} right depth out of range")
        _need(0 <= op["leftCurve"] <= 3, f"OP{n} left curve out of range")
        _need(0 <= op["rightCurve"] <= 3, f"OP{n} right curve out of range")
        _need(0 <= op["rateScale"] <= 7, f"OP{n} rate scaling out of range")
        _need(0 <= op["detune"] <= 14, f"OP{n} detune out of range")
        _need(0 <= op["ampModSens"] <= 3, f"OP{n} amp mod sens out of range")
        _need(0 <= op["keyVelSens"] <= 7, f"OP{n} key velocity sens out of range")
        _need(0 <= op["outputLevel"] <= 99, f"OP{n} output level out of range")
        _need(op["oscMode"] in (0, 1), f"OP{n} oscillator mode out of range")
        _need(0 <= op["coarse"] <= 31, f"OP{n} frequency coarse out of range")
        _need(0 <= op["fine"] <= 99, f"OP{n} frequency fine out of range")


def encode_voice(v: dict) -> bytes:
    rec = bytearray(VOICE_SIZE)
    for op in v["operators"]:
        base = (6 - op["op"]) * 17
        rec[base:base + 17] = encode_operator(op)
    rec[102:106] = bytes(v["pitchRate"])
    rec[106:110] = bytes(v["pitchLevel"])
    rec[110] = v["algorithm"] - 1
    # Preserve key-sync in bit 3 (encoded from the decoded fields, not copied).
    rec[111] = (v["feedback"] & 0x07) | ((v["oscKeySync"] & 0x01) << 3)
    rec[112] = v["lfoSpeed"]
    rec[113] = v["lfoDelay"]
    rec[114] = v["lfoPitchDepth"]
    rec[115] = v["lfoAmpDepth"]
    rec[116] = ((v["lfoSync"] & 0x01)
                | ((v["lfoWave"] & 0x07) << 1)
                | ((v["pitchModSens"] & 0x07) << 4))
    rec[117] = v["transpose"]
    name = v["rawName"].encode("ascii")
    rec[118:128] = name
    return bytes(rec)


# ---------------------------------------------------------------------------
# Checksums.  Both are reproduced bit-for-bit by the generated C++ decoder.
# ---------------------------------------------------------------------------
def fnv1a32(data: bytes) -> int:
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def sanitize_name(raw: str) -> str:
    """Mirror of FMPatch's sanitizeName, so both decoders hash the same name."""
    out = []
    for ch in raw:
        u = ord(ch)
        if u < 32 or ch in '|\\/:*?"<>':
            continue
        out.append(ch)
        if len(out) >= 10:
            break
    while out and out[-1] == ' ':
        out.pop()
    return "".join(out) if out else "UNTITLED"


def decoded_digest(voices: list[dict]) -> int:
    """FNV-1a over every decoded logical field, as little-endian int32s.

    This is the cross-check between the Python decoder and the C++ one: the
    same voice bank must hash to the same value in both.
    """
    chunks = bytearray()

    def put(x: int) -> None:
        chunks.extend(struct.pack("<i", int(x)))

    for v in voices:
        for op in v["operators"]:
            for key in ("rate1", "rate2", "rate3", "rate4",
                        "level1", "level2", "level3", "level4",
                        "breakPoint", "leftDepth", "rightDepth",
                        "leftCurve", "rightCurve", "rateScale", "detune",
                        "ampModSens", "keyVelSens", "outputLevel",
                        "oscMode", "coarse", "fine"):
                put(op[key])
        for x in v["pitchRate"]:
            put(x)
        for x in v["pitchLevel"]:
            put(x)
        for key in ("algorithmIndex", "feedback", "oscKeySync", "transpose",
                    "pitchModSens", "lfoSpeed", "lfoDelay", "lfoPitchDepth",
                    "lfoAmpDepth", "lfoSync", "lfoWave"):
            put(v[key])
        chunks.extend(sanitize_name(v["rawName"]).encode("ascii").ljust(10, b" "))

    return fnv1a32(bytes(chunks))


# ---------------------------------------------------------------------------
# Bank reading
# ---------------------------------------------------------------------------
def read_bank(path: str):
    with open(path, "rb") as f:
        data = f.read()

    if len(data) % VOICE_SIZE != 0:
        raise DecodeError(f"{os.path.basename(path)}: length {len(data)} is not a "
                          f"multiple of {VOICE_SIZE}")

    records = []
    for v in range(len(data) // VOICE_SIZE):
        records.append(data[v * VOICE_SIZE:(v + 1) * VOICE_SIZE])
    return data, records


def decode_bank_file(path: str, bank_label: str) -> tuple[dict, list[dict]]:
    data, records = read_bank(path)
    if len(records) != VOICES_PER_BANK:
        raise DecodeError(f"{os.path.basename(path)}: expected {VOICES_PER_BANK} "
                          f"voices, found {len(records)}")

    voices = []
    for v, rec in enumerate(records):
        voice = decode_voice(rec, len(voices), bank_label, v)
        # Round-trip: re-encode and require byte-identical output.  This is the
        # strongest available proof that the field extraction is right; any
        # mis-mapped bit fails here instead of silently producing a wrong patch.
        if encode_voice(voice) != rec:
            raise DecodeError(f"{os.path.basename(path)} voice {v} "
                              f"({voice['name']}): round-trip mismatch")
        voices.append(voice)

    info = {
        "file": os.path.basename(path),
        "bytes": len(data),
        "voices": len(records),
        "sha256": hashlib.sha256(data).hexdigest(),
        "fnv1a32": f"0x{fnv1a32(data):08X}",
    }
    return info, voices


def extract(archive: str) -> dict:
    root = os.path.join(archive, VOICE_ROM_DIR)
    all_voices: list[dict] = []
    banks: list[dict] = []
    rom_bytes = bytearray()

    for label, category, relative in BANKS:
        path = os.path.join(root, relative)
        if not os.path.exists(path):
            raise FileNotFoundError(path)

        info, voices = decode_bank_file(path, label)
        info["bank"] = label
        info["category"] = category
        banks.append(info)
        all_voices.extend(voices)
        with open(path, "rb") as f:
            rom_bytes.extend(f.read())

    # Consistency: the 8 KiB dumps published next to the 4 KiB halves must be
    # exactly the concatenation of those halves.  If they are not, the two
    # copies of the archive disagree and the extraction is not trustworthy.
    consistency = []
    for combined, a, b in (("yamaha_dx7_voicerom1.bin", BANKS[0][2], BANKS[1][2]),
                           ("yamaha_dx7_voicerom2.bin", BANKS[2][2], BANKS[3][2])):
        combined_path = os.path.join(root, combined)
        if not os.path.exists(combined_path):
            consistency.append({"file": combined, "status": "not present"})
            continue

        with open(combined_path, "rb") as f:
            whole = f.read()
        with open(os.path.join(root, a), "rb") as f:
            first = f.read()
        with open(os.path.join(root, b), "rb") as f:
            second = f.read()

        if whole == first + second:
            order = "bank A then bank B"
        elif whole == second + first:
            # The 2764 dumps in this archive place Bank B in the low half and
            # Bank A in the high half; verify that instead of failing.
            order = "bank B then bank A"
        else:
            raise DecodeError(f"{combined} is not the concatenation of {a} and {b}")

        consistency.append({"file": combined, "status": "matches its two banks",
                            "order": order,
                            "sha256": hashlib.sha256(whole).hexdigest()})

    return {
        "source": "Yamaha DX7 VoiceROM cartridge EPROM dumps (32 voices / 4 KiB bank)",
        "format": "DX7 128-byte unpacked voice",
        "voiceCount": len(all_voices),
        "checksums": {
            "romFnv1a32": f"0x{fnv1a32(bytes(rom_bytes)):08X}",
            "decodedFnv1a32": f"0x{decoded_digest(all_voices):08X}",
            "romsha256": hashlib.sha256(bytes(rom_bytes)).hexdigest(),
        },
        "banks": banks,
        "combinedRomConsistency": consistency,
        "dx7ToCs6Algorithm": DX7_TO_CS6,
        "voices": all_voices,
    }


# ---------------------------------------------------------------------------
# Generated C++ data source
# ---------------------------------------------------------------------------
HEADER_TEMPLATE = """\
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
{{
    inline constexpr int kNumBanks = {num_banks};
    inline constexpr int kVoicesPerBank = {voices_per_bank};
    inline constexpr int kNumVoices = {num_voices};
    inline constexpr int kRomSize = {rom_size};

    extern const unsigned char kRom[kRomSize];
    extern const unsigned char kAlgorithmMap[32];
    extern const char* const kBankNames[kNumBanks];

    // Total number of decoded voices (128).
    int voiceCount();

    // Decodes one 128-byte record.  Returns false if any field is out of the
    // documented range (a corrupt record is never "repaired").
    bool decodeVoice (const unsigned char* record, FMPatch& out, int& dx7Algorithm);

    struct FactoryVoice
    {{
        FMPatch patch;
        int bank = 0;
        int bankVoice = 0;
        int dx7Algorithm = 1;   // 1..32, as printed on the DX7
        std::string sourceName;
    }};

    // Decodes every voice in kRom.  `dx7` is the panel algorithm number.
    void appendFactoryVoices (std::vector<FactoryVoice>& out);

    // FNV-1a over the concatenated ROM banks, and over the decoded fields.
    // The decoded digest is produced by tools/rom_extract_dx7.py as well, so
    // equality proves both decoders agree.
    unsigned romFnv1a();
    unsigned decodedFnv1a();
}}
"""

CPP_TEMPLATE = """\
// GENERATED FILE - do not edit by hand.
// Regenerate with: python tools/rom_extract_dx7.py
#include "Dx7FactoryPatches.h"

#include <array>
#include <cstdint>

namespace cs::fm::dx7factory
{{
    const unsigned char kRom[kRomSize] = {{
{rom_table}
    }};

    // DX7 algorithm 1..32 -> CS-6 algorithm index 0..15.  See docs/ROM_PRESETS.md.
    const unsigned char kAlgorithmMap[32] = {{
{algorithm_table}
    }};

    const char* const kBankNames[kNumBanks] = {{
{bank_names}
    }};

    namespace
    {{
        constexpr int kRecordSize = 128;

        bool inRange (int v, int lo, int hi) {{ return v >= lo && v <= hi; }}

        std::string readName (const unsigned char* rec)
        {{
            std::string s;

            for (int i = 118; i < 128; ++i)
            {{
                const char c = static_cast<char> (rec[i]);
                s.push_back (c);
            }}

            while (! s.empty() && (s.back() == ' ' || s.back() == '\\0'))
                s.pop_back();

            return s;
        }}

        bool nameIsPrintable (const unsigned char* rec)
        {{
            for (int i = 118; i < 128; ++i)
                if (rec[i] < 0x20 || rec[i] >= 0x7F)
                    return false;

            return true;
        }}

        int operatorOffset (int opNumber) {{ return (6 - opNumber) * 17; }}
    }}

    int voiceCount() {{ return kNumVoices; }}

    bool decodeVoice (const unsigned char* rec, FMPatch& out, int& dx7Algorithm)
    {{
        if (rec == nullptr || ! nameIsPrintable (rec))
            return false;

        FMPatch patch;
        patch.engine = FMPatch::kEngineCS6;

        for (int opNumber = 1; opNumber <= 6; ++opNumber)
        {{
            const unsigned char* o = rec + operatorOffset (opNumber);
            auto& dst = patch.op[(size_t) (opNumber - 1)];

            dst.rate1 = o[0];  dst.rate2 = o[1];  dst.rate3 = o[2];  dst.rate4 = o[3];
            dst.level1 = o[4]; dst.level2 = o[5]; dst.level3 = o[6]; dst.level4 = o[7];
            dst.breakPoint = o[8];
            dst.leftDepth = o[9];
            dst.rightDepth = o[10];
            dst.leftCurve = o[11] & 0x03;
            dst.rightCurve = (o[11] >> 2) & 0x03;
            dst.rateScale = o[12] & 0x07;
            dst.detune = (o[12] >> 3) & 0x0F;
            dst.ampModSens = o[13] & 0x03;
            dst.keyVelSens = (o[13] >> 2) & 0x07;
            dst.outputLevel = o[14];
            dst.oscMode = o[15] & 0x01;
            dst.coarse = (o[15] >> 1) & 0x1F;
            dst.fine = o[16];
            dst.wave = 0;

            const bool ok = inRange (dst.rate1, 0, 99) && inRange (dst.rate2, 0, 99)
                         && inRange (dst.rate3, 0, 99) && inRange (dst.rate4, 0, 99)
                         && inRange (dst.level1, 0, 99) && inRange (dst.level2, 0, 99)
                         && inRange (dst.level3, 0, 99) && inRange (dst.level4, 0, 99)
                         && inRange (dst.breakPoint, 0, 99)
                         && inRange (dst.leftDepth, 0, 99)
                         && inRange (dst.rightDepth, 0, 99)
                         && inRange (dst.rateScale, 0, 7)
                         && inRange (dst.detune, 0, 14)
                         && inRange (dst.ampModSens, 0, 3)
                         && inRange (dst.keyVelSens, 0, 7)
                         && inRange (dst.outputLevel, 0, 99)
                         && inRange (dst.coarse, 0, 31)
                         && inRange (dst.fine, 0, 99);

            if (! ok)
                return false;
        }}

        if (! inRange (rec[110], 0, 31))
            return false;

        dx7Algorithm = rec[110] + 1;
        patch.algorithmIndex = kAlgorithmMap[rec[110]];
        patch.feedback = rec[111] & 0x07;
        patch.oscKeySync = (rec[111] >> 3) & 0x01;

        for (int i = 0; i < 4; ++i)
        {{
            patch.pitchRate[(size_t) i] = rec[102 + i];
            patch.pitchLevel[(size_t) i] = rec[106 + i];

            if (! inRange (patch.pitchRate[(size_t) i], 0, 99)
                || ! inRange (patch.pitchLevel[(size_t) i], 0, 99))
                return false;
        }}

        patch.transpose = rec[117];
        patch.pitchModSens = (rec[116] >> 4) & 0x07;
        patch.lfoSpeed = rec[112];
        patch.lfoDelay = rec[113];
        patch.lfoPitchDepth = rec[114];
        patch.lfoAmpDepth = rec[115];
        patch.lfoSync = rec[116] & 0x01;
        patch.lfoWave = (rec[116] >> 1) & 0x07;

        if (! inRange (patch.transpose, 0, 48)
            || ! inRange (patch.pitchModSens, 0, 7)
            || ! inRange (patch.lfoSpeed, 0, 99)
            || ! inRange (patch.lfoDelay, 0, 99)
            || ! inRange (patch.lfoPitchDepth, 0, 99)
            || ! inRange (patch.lfoAmpDepth, 0, 99)
            || ! inRange (patch.lfoWave, 0, 5))
            return false;

        patch.setName (readName (rec));
        patch.sanitize();
        out = std::move (patch);
        return true;
    }}

    void appendFactoryVoices (std::vector<FactoryVoice>& out)
    {{
        out.reserve (out.size() + (size_t) kNumVoices);

        for (int bank = 0; bank < kNumBanks; ++bank)
        {{
            for (int v = 0; v < kVoicesPerBank; ++v)
            {{
                const int index = bank * kVoicesPerBank + v;
                FactoryVoice voice;
                int alg = 1;

                if (! decodeVoice (kRom + (size_t) index * kRecordSize, voice.patch, alg))
                    continue;

                voice.bank = bank;
                voice.bankVoice = v;
                voice.dx7Algorithm = alg;
                voice.sourceName = kBankNames[bank];
                out.push_back (std::move (voice));
            }}
        }}
    }}

    namespace
    {{
        std::uint32_t fnvStep (std::uint32_t h, unsigned char b)
        {{
            h ^= (std::uint32_t) b;
            return h * 0x01000193u;
        }}

        void putInt (std::uint32_t& h, int v)  // little-endian int32
        {{
            const std::uint32_t u = (std::uint32_t) v;

            for (int i = 0; i < 4; ++i)
                h = fnvStep (h, (unsigned char) ((u >> (8 * i)) & 0xFFu));
        }}
    }}

    unsigned romFnv1a()
    {{
        std::uint32_t h = 0x811C9DC5u;

        for (int i = 0; i < kRomSize; ++i)
            h = fnvStep (h, kRom[i]);

        return (unsigned) h;
    }}

    unsigned decodedFnv1a()
    {{
        std::uint32_t h = 0x811C9DC5u;
        std::vector<FactoryVoice> voices;
        appendFactoryVoices (voices);

        for (const auto& v : voices)
        {{
            for (int op = 0; op < kNumOperators; ++op)
            {{
                const auto& o = v.patch.op[(size_t) op];

                for (int x : {{ o.rate1, o.rate2, o.rate3, o.rate4,
                               o.level1, o.level2, o.level3, o.level4,
                               o.breakPoint, o.leftDepth, o.rightDepth,
                               o.leftCurve, o.rightCurve, o.rateScale, o.detune,
                               o.ampModSens, o.keyVelSens, o.outputLevel,
                               o.oscMode, o.coarse, o.fine }})
                    putInt (h, x);
            }}

            for (int i = 0; i < 4; ++i)
                putInt (h, v.patch.pitchRate[(size_t) i]);

            for (int i = 0; i < 4; ++i)
                putInt (h, v.patch.pitchLevel[(size_t) i]);

            for (int x : {{ v.patch.algorithmIndex, v.patch.feedback, v.patch.oscKeySync,
                           v.patch.transpose, v.patch.pitchModSens, v.patch.lfoSpeed,
                           v.patch.lfoDelay, v.patch.lfoPitchDepth, v.patch.lfoAmpDepth,
                           v.patch.lfoSync, v.patch.lfoWave }})
                putInt (h, x);

            const std::string name = v.patch.getName();
            std::string padded = name;

            while (padded.size() < 10)
                padded.push_back (' ');

            for (char c : padded)
                h = fnvStep (h, (unsigned char) c);
        }}

        return (unsigned) h;
    }}
}}
"""


def _format_bytes(data: bytes, per_line: int = 16) -> str:
    lines = []
    for i in range(0, len(data), per_line):
        chunk = data[i:i + per_line]
        lines.append("        " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    return "\n".join(lines)


def _format_ints(values, per_line: int = 16) -> str:
    lines = []
    for i in range(0, len(values), per_line):
        chunk = values[i:i + per_line]
        lines.append("        " + ", ".join(str(v) for v in chunk) + ",")
    return "\n".join(lines)


def render_cpp(result: dict, rom_bytes: bytes) -> tuple[str, str]:
    header = HEADER_TEMPLATE.format(
        num_banks=len(BANKS),
        voices_per_bank=VOICES_PER_BANK,
        num_voices=result["voiceCount"],
        rom_size=len(rom_bytes),
    )

    bank_names = "\n".join(f'        "{b[0]}",' for b in BANKS)

    source = CPP_TEMPLATE.format(
        rom_table=_format_bytes(rom_bytes),
        algorithm_table=_format_ints(result["dx7ToCs6Algorithm"], 16),
        bank_names=bank_names,
    )
    return header, source


# ---------------------------------------------------------------------------
# Unsupported-file audit
# ---------------------------------------------------------------------------
def _candidate_roms(archive: str) -> list[str]:
    """Every ROM file in the archive that is a plausible voice/preset image.

    Only the DX7-named files and folders are audited: the archive holds
    hundreds of other instruments' firmware, and claiming a verdict on each of
    them would be noise.  Everything audited is reported, decodable or not.
    """
    exts = (".bin", ".rom", ".obj", ".hex")
    candidates = []

    for name in sorted(os.listdir(archive)):
        path = os.path.join(archive, name)

        if os.path.isdir(path):
            if "dx7" not in name.lower():
                continue

            for sub in sorted(os.listdir(path)):
                sub_path = os.path.join(path, sub)
                if os.path.isfile(sub_path) and sub.lower().endswith(exts):
                    candidates.append(sub_path)
            continue

        low = name.lower()
        if not low.endswith(exts):
            continue

        if ("dx7" in low or low.startswith(("exp-", "ser7"))
                or low in ("_dx7iiv18_48aa.obj", "factory.bin")):
            candidates.append(path)

    return candidates


def scan_unsupported(archive: str) -> list[dict]:
    """Reports ROM candidates that do not contain a decodable DX7 voice bank.

    A file is accepted only if it is a multiple of 128 bytes AND every 128-byte
    record in it passes the full documented field validation.  That is a strict
    test: firmware ROMs fail on the first non-voice record.
    """
    candidates = _candidate_roms(archive)

    report = []
    for path in candidates:
        name = os.path.basename(path)
        size = os.path.getsize(path)
        if size == 0 or size % VOICE_SIZE != 0:
            report.append({"file": name, "bytes": size,
                           "status": "unsupported",
                           "reason": f"length {size} is not a multiple of {VOICE_SIZE}"})
            continue

        with open(path, "rb") as f:
            data = f.read()

        good = 0
        total = len(data) // VOICE_SIZE
        first_error = None

        for v in range(total):
            rec = data[v * VOICE_SIZE:(v + 1) * VOICE_SIZE]
            try:
                voice = decode_voice(rec, v, "scan", v)
                if encode_voice(voice) != rec:
                    raise DecodeError("round-trip mismatch")
                good += 1
            except DecodeError as exc:
                if first_error is None:
                    first_error = f"record {v}: {exc}"

        if good == total:
            status = "decodable"
            reason = f"{total} DX7 voice records ({total // VOICES_PER_BANK} bank(s))"
        elif good > 0:
            status = "partial"
            reason = (f"{good}/{total} records pass validation; "
                      f"first failure {first_error}")
        else:
            status = "unsupported"
            reason = ("no 128-byte record passes the documented DX7 voice layout "
                      f"({first_error})")

        report.append({"file": name, "bytes": size, "status": status, "reason": reason})

    return report


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--archive", default=DEFAULT_ARCHIVE,
                        help="root of the EPROM archive")
    parser.add_argument("--check", action="store_true",
                        help="verify generated files are up to date, write nothing")
    parser.add_argument("--scan", action="store_true",
                        help="audit every .bin/.rom/.obj in the archive root")
    parser.add_argument("--json", default=JSON_OUT, help="decoded voice list output")
    args = parser.parse_args(argv)

    try:
        result = extract(args.archive)
    except (DecodeError, FileNotFoundError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    rom_bytes = bytearray()
    root = os.path.join(args.archive, VOICE_ROM_DIR)
    for _label, _cat, relative in BANKS:
        with open(os.path.join(root, relative), "rb") as f:
            rom_bytes.extend(f.read())

    print(f"decoded {result['voiceCount']} DX7 voices from {len(BANKS)} banks")
    for bank in result["banks"]:
        print(f"  {bank['bank']:20s} {bank['file']:40s} "
              f"{bank['voices']:3d} voices  sha256={bank['sha256']}")

    c = result["checksums"]
    print(f"  ROM     fnv1a32 {c['romFnv1a32']}  sha256 {c['romsha256']}")
    print(f"  decoded fnv1a32 {c['decodedFnv1a32']}")
    for check in result["combinedRomConsistency"]:
        print(f"  combined {check['file']}: {check['status']}")

    header, source = render_cpp(result, bytes(rom_bytes))

    if args.check:
        ok = True
        for path, text in ((CPP_H, header), (CPP_CPP, source)):
            if not os.path.exists(path):
                print(f"MISSING {path}")
                ok = False
            else:
                with open(path, "r", encoding="utf-8", newline="") as f:
                    if f.read() != text:
                        print(f"STALE {path}")
                        ok = False
        print("generated files are current" if ok else "generated files are stale")
        return 0 if ok else 2

    os.makedirs(os.path.dirname(args.json), exist_ok=True)
    with open(args.json, "w", encoding="utf-8") as f:
        json.dump(result, f, indent=1)
    print(f"wrote {args.json}")

    os.makedirs(CPP_DIR, exist_ok=True)
    with open(CPP_H, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    with open(CPP_CPP, "w", encoding="utf-8", newline="\n") as f:
        f.write(source)
    print(f"wrote {CPP_H}")
    print(f"wrote {CPP_CPP}")

    if args.scan:
        print("\narchive audit:")
        for entry in scan_unsupported(args.archive):
            print(f"  {entry['status']:11s} {entry['file']}: {entry['reason']}")

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
