# ROM-derived presets — provenance and decode report

Two content sets were recovered from the EPROM archive at
`C:\Users\Asus\Downloads\sounds`:

| Set | Source | Extracted | Decoder |
|---|---|---|---|
| Yamaha DX7 factory voices | VoiceROM cartridge EPROM dumps | **128 voices** (4 banks × 32) | `tools/rom_extract_dx7.py` |
| SCI Drumtraks one-shots | `preview/*.wav` rips of the sound EPROMs | **19 samples** (0 rejected) | `tools/rom_extract_drums.py` |

Everything below is decoded from bytes that are in the archive. No patch
value, sample rate, bit depth or length is estimated. Files that cannot be
decoded are listed as unsupported with the reason, in
[Unsupported files](#3-unsupported-files).

Regenerating and verifying:

```sh
python tools/rom_extract_dx7.py            # decode + rewrite generated data
python tools/rom_extract_dx7.py --check    # fail if generated data is stale
python tools/rom_extract_drums.py          # convert + rewrite kit.json
python tools/rom_extract_drums.py --check
```

---

## 1. Yamaha DX7 factory voices

### 1.1 Source files

Four 4 KiB EPROM images, one per factory cartridge bank. These are the
`27C128`-class VoiceROM cartridge dumps (`yamaha_dx7_voicerom*_bank-*.bin`).

> **Why not `yamaha_dx7_(original_maskrom)`?** That folder's
> `yamaha_dx7_ya2138.bin` is the DX7's **program/OS mask ROM**, not voice data
> (it is 6809 code with diagnostics strings; see §3). The factory voices in
> this archive live in the sibling `yamaha_dx7_voicerom_cartridges/` folder,
> which is what is decoded here. The DX7II/S and E! firmware images were
> checked too and are also not voice banks.

| Bank | File | Bytes | Voices | SHA-256 |
|---|---|---:|---:|---|
| VoiceROM 1 Bank A | `yamaha_dx7_voicerom1_bank-a.bin` | 4096 | 32 | `687fb1153304ef7333420ba69fea6379cb064a6fc02c274c91c1023e3af80981` |
| VoiceROM 1 Bank B | `yamaha_dx7_voicerom1_bank-b.bin` | 4096 | 32 | `436f450cd137455a2efb6e6be25f54709499e18cae281cfe269a22f5c4110dc8` |
| VoiceROM 2 Bank A | `yamaha_dx7_voicerom2_bank-a.bin` | 4096 | 32 | `f54e7813ae56ca31b71c635851063614d0f37d66a99ce5770302b1aab3fba60d` |
| VoiceROM 2 Bank B | `yamaha_dx7_voicerom2_bank-b.bin` | 4096 | 32 | `d58ec65822e593ee86cffbc432df89515c3c6eb3ccc1690fec1429ae76db8b29` |

Concatenated ROM (the four banks in the order above, 16384 bytes):

* total FNV-1a 32: `0x94A57F70`
* total SHA-256: `45de6ef6f7e5044af18fd94da2f0de01d9847aae1d5bdeebc5055ee43f719cca`
* decoded-parameter FNV-1a 32: `0x012837DE` (see §1.5)

**Combined-dump cross-check.** The archive also contains 8 KiB dumps
(`yamaha_dx7_voicerom1.bin`, `yamaha_dx7_voicerom2.bin`). Both are byte-exact
copies of the two 4 KiB banks, but in the *opposite* half order: the 8 KiB
image is **Bank B then Bank A**. The extractor verifies this instead of
assuming an order, and fails loudly if the halves ever disagree. This is why the
two representations can be trusted as one source.

### 1.2 Record layout

Each voice is a **128-byte unpacked DX7 voice**, 32 per 4096-byte bank.
Offsets are relative to the start of the record.

| Offset | Size | Field |
|---:|---:|---|
| 0 | 102 | 6 operators × 17 bytes, stored **OP6 first** (OP6, OP5, …, OP1) |
| 102 | 4 | pitch EG rate 1..4 (0–99) |
| 106 | 4 | pitch EG level 1..4 (0–99) |
| 110 | 1 | algorithm, 0–31 (panel shows 1–32) |
| 111 | 1 | bits 0–2 feedback, bit 3 oscillator key sync |
| 112 | 1 | LFO speed (0–99) |
| 113 | 1 | LFO delay (0–99) |
| 114 | 1 | LFO pitch mod depth (0–99) |
| 115 | 1 | LFO amp mod depth (0–99) |
| 116 | 1 | bit 0 LFO sync, bits 1–3 LFO wave (0–5), bits 4–6 pitch mod sens (0–7) |
| 117 | 1 | transpose (0–48; 24 = centre) |
| 118 | 10 | voice name, ASCII, space padded |

Operator record at `(6 − op_number) × 17`:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | EG rates 1..4 (0–99) |
| 4 | 4 | EG levels 1..4 (0–99) |
| 8 | 1 | break point (0–99) |
| 9 | 1 | left depth (0–99) |
| 10 | 1 | right depth (0–99) |
| 11 | 1 | bits 0–1 left curve, bits 2–3 right curve (0–3) |
| 12 | 1 | bits 0–2 rate scaling (0–7), bits 3–6 detune (0–14) |
| 13 | 1 | bits 0–1 amp mod sens (0–3), bits 2–4 key velocity sens (0–7) |
| 14 | 1 | output level (0–99) |
| 15 | 1 | bit 0 oscillator mode, bits 1–5 frequency coarse (0–31) |
| 16 | 1 | frequency fine (0–99) |

### 1.3 Validation, not guesswork

Every record must satisfy all of:

* algorithm 0–31, feedback 0–7, key sync 0–1, transpose 0–48;
* every operator field inside its documented range;
* the 10 name bytes printable ASCII;
* **round-trip:** re-encode the decoded fields and require byte-identical
  output to the source record.

Any record that fails is reported with the failing field and offset, never
"repaired". All 128 records pass. The generated C++ decoder applies the same
range checks and rejects a corrupt record (`decodeVoice` returns `false`).

### 1.4 Factory voice list

Each entry is `NN. NAME (DX7 algorithm)`.

#### VoiceROM 1 Bank A — "Master Group"

```
01. BRASS   1 (22)  02. BRASS   2 (22)  03. BRASS   3 (18)  04. STRINGS 1 ( 2)
05. STRINGS 2 ( 2)  06. STRINGS 3 (15)  07. ORCHESTRA ( 2)  08. PIANO   1 (19)
09. PIANO   2 (18)  10. PIANO   3 ( 3)  11. E.PIANO 1 ( 5)  12. GUITAR  1 ( 8)
13. GUITAR  2 (16)  14. SYN-LEAD 1(18)  15. BASS    1 (16)  16. BASS    2 (17)
17. E.ORGAN 1 (32)  18. PIPES   1 (19)  19. HARPSICH 1( 5)  20. CLAV    1 ( 3)
21. VIBE    1 (23)  22. MARIMBA   ( 7)  23. KOTO      ( 2)  24. FLUTE   1 (16)
25. ORCH-CHIME( 5)  26. TUB BELLS ( 5)  27. STEEL DRUM(15)  28. TIMPANI   (16)
29. REFS WHISL(18)  30. VOICE   1 ( 7)  31. TRAIN     ( 5)  32. TAKE OFF  (10)
```

#### VoiceROM 1 Bank B — "Keyboard & Plucked Group"

```
01. PIANO   4 (18)  02. PIANO   5 ( 3)  03. E.PIANO 2 (12)  04. E.PIANO 3 ( 5)
05. E.PIANO 4 ( 5)  06. PIANO 5THS( 5)  07. CELESTE   (31)  08. TOY PIANO (30)
09. HARPSICH 2( 3)  10. HARPSICH 3( 3)  11. CLAV    2 ( 4)  12. CLAV    3 ( 4)
13. E.ORGAN 2 (29)  14. E.ORGAN 3 (29)  15. E.ORGAN 4 ( 5)  16. E.ORGAN 5 (29)
17. PIPES   2 ( 3)  18. PIPES   3 (25)  19. PIPES   4 ( 6)  20. CALIOPE   (16)
21. ACCORDION ( 3)  22. SITAR     ( 8)  23. GUITAR  3 (14)  24. GUITAR  4 (14)
25. GUITAR  5 (14)  26. GUITAR  6 ( 3)  27. LUTE      (14)  28. BANJO     ( 8)
29. HARP    1 ( 3)  30. HARP    2 ( 3)  31. BASS    3 (17)  32. BASS    4 (17)
```

#### VoiceROM 2 Bank A — "Orchestral & Percussive Group"

```
01. PICCOLO   ( 5)  02. FLUTE   2 (18)  03. OBOE      ( 3)  04. CLARINET  (17)
05. SAX BC    (18)  06. BASSOON   ( 2)  07. STRINGS 4 ( 2)  08. STRINGS 5 ( 2)
09. STRINGS 6 (15)  10. STRINGS 7 ( 2)  11. STRINGS 8 ( 2)  12. BRASS   4 (22)
13. BRASS   5 ( 2)  14. BRASS 6 BC(22)  15. BRASS   7 ( 8)  16. BRASS   8 (22)
17. RECORDER  ( 6)  18. HARMONICA1( 1)  19. HRMNCA2 BC( 1)  20. VOICE   2 ( 7)
21. VOICE   3 ( 5)  22. GLOKENSPL ( 7)  23. VIBE    2 ( 5)  24. XYLOPHONE ( 7)
25. CHIMES    ( 6)  26. GONG    1 (16)  27. GONG    2 (17)  28. BELLS     (27)
29. COW BELL  ( 6)  30. BLOCK     (18)  31. FLEXATONE ( 7)  32. LOG DRUM  (14)
```

#### VoiceROM 2 Bank B — "Synth, Complex & Effects Group"

```
01. SYN-LEAD 2(22)  02. SYN-LEAD 3(22)  03. SYN-LEAD 4(22)  04. SYN-LEAD 5( 1)
05. SYN-CLAV 1(16)  06. SYN-CLAV 2( 7)  07. SYN-CLAV 3( 2)  08. SYN-PIANO ( 5)
09. SYNBRASS 1(22)  10. SYNBRASS 2(22)  11. SYNORGAN 1(22)  12. SYNORGAN 2( 3)
13. SYN-VOX   (25)  14. SYN-ORCH  (25)  15. SYN-BASS 1( 3)  16. SYN-BASS 2( 9)
17. HARP-FLUTE( 3)  18. BELL-FLUTE( 5)  19. E.P-BRS BC( 5)  20. T.BL-EXPA ( 5)
21. CHIME-STRG( 5)  22. B.DRM-SNAR( 3)  23. SHIMMER   ( 5)  24. EVOLUTION ( 1)
25. WATER GDN (32)  26. WASP STING(18)  27. LASER GUN (31)  28. DESCENT   ( 1)
29. OCTAVE WAR( 7)  30. GRAND PRIX(17)  31. ST.HELENS (17)  32. EXPLOSION (16)
```

### 1.5 Mapping into `cs::fm::FMPatch`

`OperatorPatch` in `Source/ChordStudio-master/Source/audio/fm/FMPatch.h` has
exactly the DX7 operator fields, in the same ranges, so the operator mapping is
1:1 and lossless:

| DX7 record field | `OperatorPatch` |
|---|---|
| EG rates 1..4 | `rate1..rate4` |
| EG levels 1..4 | `level1..level4` |
| break point | `breakPoint` |
| left / right depth | `leftDepth` / `rightDepth` |
| left / right curve | `leftCurve` / `rightCurve` |
| rate scaling | `rateScale` |
| detune | `detune` (0–14, 7 = centre) |
| amp mod sens | `ampModSens` |
| key velocity sens | `keyVelSens` |
| output level | `outputLevel` |
| osc mode | `oscMode` |
| frequency coarse / fine | `coarse` / `fine` |
| feedback | `feedback` (global, DX7 range 0–7) |
| osc key sync | `oscKeySync` |
| pitch EG rates / levels | `pitchRate[0..3]` / `pitchLevel[0..3]` |
| transpose | `transpose` |
| LFO speed/delay/pitch/amp/sync/wave | `lfoSpeed`, `lfoDelay`, `lfoPitchDepth`, `lfoAmpDepth`, `lfoSync`, `lfoWave` |
| pitch mod sensitivity | `pitchModSens` |
| voice name | `name` |

DX7 operator *n* maps to `patch.op[n − 1]` (OP1 → `op[0]`), matching the CS-6
routing table where a higher operator index modulates a lower one.

#### Algorithm mapping (the one approximation)

The DX7 has **32** routing topologies; the CS-6 engine has **16**
(`AlgorithmInfo.cpp`). Seven DX7 algorithms have a structurally identical CS-6
topology and map exactly. The rest use the nearest CS-6 topology, chosen by
carrier set, modulation edges and stack depth. The table is frozen in
`kAlgorithmMap` and in the extractor:

| DX7 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| CS-6 | **9** | **9** | **3** | **3** | **6** | **6** | 9 | 9 | 9 | 3 | 3 | 9 | 9 | 9 | 9 | 1 |

| DX7 | 17 | 18 | 19 | 20 | 21 | 22 | 23 | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 | 32 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| CS-6 | 1 | 1 | 5 | 4 | 4 | 7 | 4 | 7 | 7 | 4 | 4 | 12 | 7 | 8 | 7 | **16** |

Bold = exact topology match (DX7 1,2 → CS-6 9; 3,4 → 3; 5,6 → 6; 32 → 16).
The DX7 routing graph used to derive this was decoded from the **Dexed/msfa
engine's own routing table** (`Source/msfa/fm_core.cc`, `FmCore::algorithms`:
per-operator out-bus / in-bus / add / feedback flags, `ops[0] = OP6` …
`ops[5] = OP1`) and cross-checked against the DX7 chart table published by the
Dexed-py project and the `q` library documentation — all three agree once the
bus flags are decoded.

For the mapped rest, the operator *parameters* are still exact; only the
modulation wiring differs. This is stated so nobody mistakes a decoded patch
for a bit-exact DX7 emulation. `FactoryVoice::dx7Algorithm` keeps the original
1–32 number alongside the CS-6 index, so the UI or a future engine can show
what was really in the ROM.

Two DX7 feedback configurations cannot be represented by CS-6 at all: DX7
algorithms 4 and 6 have cross-operator feedback, while CS-6 feeds back only one
fixed operator per algorithm. Those voices keep their exact feedback amount
and use the CS-6 algorithm's own feedback path.

#### Decoded-parameter checksum

`decodedFnv1a()` hashes every decoded logical field as little-endian int32 in a
fixed order (6 operators × 21 fields, pitch EG, globals, 10-byte name), so the
Python and C++ decoders must agree bit-for-bit:

```
decoded fnv1a32 = 0x012837DE
```

`tests/Dx7RomTests.cpp` asserts this value and also re-encodes all 128 patches
back to 128-byte records and requires byte equality with the ROM. Two
independent implementations (Python and C++) therefore agree on every field.

### 1.6 Where it lives in the project

* `tools/rom_extract_dx7.py` — decoder, validator, JSON + C++ generator.
* `assets/rom/dx7_factory_voices.json` — full decoded patch list with provenance.
* `Source/ChordStudio-master/Source/audio/fm/Dx7FactoryPatches.{h,cpp}` —
  generated data source: the 16384 ROM bytes verbatim, the algorithm map, the
  validator/decoder, and the FNV checksums.
* `PatchLibrary::loadFactory()` appends all 128 voices, categorised by source
  bank ("VoiceROM 1 Bank A", …), `source == "DX7 VoiceROM"`.
* `tests/Dx7RomTests.cpp` + `RomDx7Tests` CMake target (JUCE-free).

---

## 2. SCI Drumtraks one-shots

### 2.1 Validation

`tools/rom_extract_drums.py` parses RIFF/WAVE directly and rejects a file when:

* the RIFF/WAVE magic or declared RIFF size is wrong;
* a chunk overruns the file;
* there is no `fmt ` or `data` chunk;
* the format is not PCM (1) or IEEE float (3), or the bit depth is not
  8/16/24/32;
* `blockAlign != channels × bits / 8`;
* the data chunk is empty or not a whole number of frames;
* the sample rate is implausible (< 1 kHz).

### 2.2 Result

**19 accepted, 0 rejected.** All are 16-bit PCM mono at **24 000 Hz**, which
is the Drumtraks EPROM rate, not 44.1 kHz. The drum sampler reads the rate from
the file (`Sampler::srRatio = sourceRate / outputRate`), so the native rate is
kept rather than resampled.

Conversion writes **32-bit IEEE float mono WAV** (with a `fact` chunk, as the
WAVE spec requires for non-PCM) at the same rate — the project's internal drum
format (`cs::Sample::buffer` is `float`). Dividing the 16-bit words by 32768 is
lossless, and nothing is normalised, trimmed, faded or DC-corrected. The tool
reads every written file back and requires sample-for-sample equality with the
decoded source before it reports success.

| Pad | Note | Role | Source | Frames | Rate | Bits | Peak | DC offset | Source SHA-256 |
|---:|---:|---|---|---:|---:|---:|---:|---:|---|
| 0 | 36 | Bass Drum | `SCI_BASS.wav` | 4096 | 24000 | 16 | 0.9803 | +1.46e-03 | `e2c3105217b3d33c56c9924a4427459c465d08313568bb314ef17146af67af7b` |
| 1 | 37 | Side Stick | `SCI_RIM.wav` | 4096 | 24000 | 16 | 0.9178 | +5.90e-03 | `11107ef45df8b078d53f6353d1941e788fc0329aec04100aa565b903ac776c4a` |
| 2 | 38 | Snare | `SCI_SNARE.wav` | 4096 | 24000 | 16 | 0.9491 | -3.09e-03 | `a3071c8d501c9ba857718ffedae5241edb50d4aa9a4e85e22e26dbd6aa5dd363` |
| 3 | 39 | Hand Clap | `CONGSLAP.wav` | 4096 | 24000 | 16 | 0.9803 | -1.83e-04 | `6eb4e5800cc483fe417ca54a828526c178c36284366835870347c5b4c1170d87` |
| 4 | 41 | Low Floor Tom | `SCI_TOM.wav` | 8192 | 24000 | 16 | 0.9803 | -3.01e-03 | `2a8e3568464bad8280a77fb2c354bf7774549f07717a3076a4cb40cd87bb673a` |
| 5 | 42 | Closed Hi-Hat | `SCI_HAT.wav` | 8192 | 24000 | 16 | 0.9491 | -1.35e-03 | `ed960c7b7b8c15f899468129f5c7e169086d6a36eb638b32755c73266cd56748` |
| 6 | 43 | Perc 1A | `SCI_PERC1A.wav` | 4096 | 24000 | 16 | 0.9803 | +5.11e-04 | `515a8bc0e04bb7b487ee23e12e70eb77d0bfc6d3c3a0e78499ec80e914ddf83c` |
| 7 | 44 | Perc 1B | `SCI_PERC1B.wav` | 4096 | 24000 | 16 | 0.7616 | -9.93e-04 | `7439239de6624f4a05697a1a927c986058d9de648930423c7e0ff8fa5c9c34d6` |
| 8 | 45 | Perc 2A | `SCI_PERC2A.wav` | 4096 | 24000 | 16 | 0.9803 | -8.61e-04 | `f715afaf0cc5a67653e26d1fb9afcb5512aa9cc93ebfa7eecbd0704010dac30f` |
| 9 | 46 | Perc 2B | `SCI_PERC2B.wav` | 4096 | 24000 | 16 | 0.8866 | -1.99e-04 | `3a9471d4719abd7ab3d0c3ca061dc3e115d0f8e54f624fce355838339825beb3` |
| 10 | 47 | Timpani | `timpani.wav` | 8192 | 24000 | 16 | 0.9803 | -2.49e-03 | `dd8bdd8be626ede92cc60729cb17482bb76919953328d21ca97e5015651e8d1d` |
| 11 | 49 | Crash | `sci_crash.wav` | 32768 | 24000 | 16 | 0.9803 | +7.52e-03 | `8debe872936cdf4f6912653a1db8561d8643dfb7e2fb8a63a77789087b79c446` |
| 12 | 51 | Ride | `sci_ride.wav` | 32768 | 24000 | 16 | 0.9803 | +2.79e-03 | `eef019acf4f00174ea8473e7927a0cf8849243bb5d96a0cb403c48b0dac24455` |
| 13 | 53 | Bell | `AF_BELL.wav` | 4096 | 24000 | 16 | 0.9803 | -2.96e-04 | `8348fd21fef47f235c7d86fcad448b87339c8d7bde41002abf74b8584d95019b` |
| 14 | 67 | Agogo | `AGOGO.wav` | 4096 | 24000 | 16 | 0.9803 | -3.07e-04 | `edca6488a84e9bf4e78046142f84ef02419634bcd431ab4f1b22b467bf068aba` |
| 15 | 76 | Wood Block | `WOODBLK.wav` | 4096 | 24000 | 16 | 0.9803 | -2.76e-05 | `5bf4de6411565aeafee37298a20a25651f905bad842963c03944b6bf0dd6824d` |
| 16 | 82 | Custom Snap | `SNAPS.wav` | 4096 | 24000 | 16 | 0.9803 | -5.97e-02 | `e2ea89634b507313b8b1fc0191480c20b911925ea6a7499711c5c5791a603559` |
| 17 | 83 | Custom Mouth | `MOUTH.wav` | 4096 | 24000 | 16 | 0.9803 | -2.98e-02 | `4836fa508f394e63e5a2047f2c4cf5ff8e4e8317a1c033c6f6ec04e8d58c585f` |
| 18 | 84 | Custom Talking Drum | `talking_drum.wav` | 8192 | 24000 | 16 | 0.9803 | -1.98e-05 | `375db1e3718ad52aa46e8269651406cc94bb7afa05ba4aa28bd8c735666142ef` |

Total: 151 552 frames (6.31 s) across 19 one-shots.

Notes on the data:

* Peaks reach 0.9803 (−0.17 dBFS), i.e. these rips use nearly the whole 16-bit
  range. No file clips (no sample at ±1.0). Pads default to −6 dB in the drum
  engine (`DrumPad::volume = 0.5`), so nothing clips on load.
* `SNAPS.wav` (−0.0597) and `MOUTH.wav` (−0.0298) carry a real DC offset. It is
  recorded, not removed; the drum channel has no DC blocker today, so a
  processor can decide whether to high-pass them.
* Notes 82–84 are above the GM percussion range on purpose: SNAPS, MOUTH and
  talking_drum have no GM equivalent, so they get custom pad notes rather than
  being mislabelled as a GM instrument.

### 2.3 Output

* `assets/drums/sci_drumtraks/<name>.wav` — 19 float32 mono files.
* `assets/drums/sci_drumtraks/kit.json` — pad / note / role, native format,
  frame count, peak, RMS, DC, source chunk offset and byte length, source and
  converted SHA-256, and the (empty) rejection list. Verify with
  `python tools/rom_extract_drums.py --check`.
* Loading into the engine is `cs::DrumEngine::loadSample(pad, file)` per entry;
  `padNote` lines up with `DrumEngine::padForNote`. A `.csk` kit file is not
  emitted because it also encodes program/pattern/song state, which this data
  does not define.

---

## 3. Unsupported files

These were examined and are **not** decodable as DX7 voice data. "No record
passes" means every aligned 128-byte window failed the range checks above; the
recorded error is from the first window.

| File | Bytes | Reason |
|---|---:|---|
| `yamaha_dx7_ya2138.bin` | 16384 | The original mask ROM is the **DX7 operating system**, not a voice bank: it is 6809 machine code (`SEI`, `LDA`-style opcodes), with UI strings such as `INIT VOICE`, `SUM CHECK OK`, `MIDI RECEIVED`. An exhaustive scan of **every byte offset** finds at most one accidental valid 128-byte record — no bank. |
| `DX7II_ROM_V1.9 2807-88 27C512.bin` | 65536 | DX7II OS firmware. No voice record (record 0: algorithm 230). |
| `DX7IID ROM v1.3.bin` | 65536 | DX7IID OS firmware. No voice record (record 0: algorithm 85). |
| `yamaha_dx7iid_eprom_v1.9.bin` | 65536 | Same DX7IID v1.9 image as above. No voice record (record 0: algorithm 230). |
| `_DX7IIV18_48AA.OBJ` | 65536 | Intel-HEX/OBJ form of the DX7II v1.9 firmware. No voice record (record 0: algorithm 230). |
| `DX7S-V1-3-27C256.bin` | 32768 | DX7S OS firmware. No voice record (record 0: algorithm 207). |
| `DX7 E! Preset EPROM Rev-2.2.bin` | 32768 | Grey Matter E! preset image. Voice names are visible ("REAL THING", "GOOD PIANO") but the records are **not in the documented 128-byte layout**: an exhaustive scan of every byte offset finds **zero** records that pass the field validation, and the names sit at a different offset than 118. Decoding it would require the E! preset format specification, which is not in the archive. Not guessed at. |
| `YAMAHA-E!_DX7IIFD_V120(U1).BIN` | 65536 | E! DX7IIFD firmware (U1). No voice record (record 0: algorithm 223). |
| `YAMAHA-E!_DX7IIFD_V120(U2).BIN` | 65536 | E! DX7IIFD firmware (U2). No voice record (record 0: algorithm 223). |
| `SER7_M27128A.BIN` | 16384 | DX7 Special Edition (SER-7) firmware. No voice record (record 0: algorithm 135). |
| `EXP-1.bin` … `EXP-4.bin` | 32768 each | Not DX7 voice banks: names are not ASCII and no record passes (algorithm / name failures). Their owner is not identified in the archive, so they are left alone. |
| `FACTORY.BIN` | 4096 | Jupiter-6 factory patch image, not a DX7 voice bank (record 0: algorithm 101). |
| `yamaha_dx7_voicerom1.bin` | 8192 | **Decodable** — 64 voices, but the two 4 KiB banks are stored Bank B then Bank A. It is the same data as the two bank files and is used as a cross-check, not as a second source. |
| `yamaha_dx7_voicerom2.bin` | 8192 | **Decodable** — 64 voices, Bank B then Bank A (same cross-check). |

The archive also contains hundreds of other instruments' firmware (Juno,
Jupiter, Korg, E-mu, Prophet, WaveStation, …). They are outside the DX7 voice
scope and were not touched.

---

## 4. Licensing / provenance

* The DX7 voice data is **data extracted from a hardware ROM image supplied in
  the archive**. No Yamaha code, no SysEx implementation and no third-party
  emulator code was copied. `NOTICE.md` in the FM directory documents that the
  CS-6 engine is original ChordStudio code; only the ROM's **parameter values
  and names** are imported, and `Dx7FactoryPatches.h` says so.
* The drum sample set is likewise derived from the Drumtraks sound EPROM rips in
  the archive; the kit definition records the exact source file and checksums.
* These assets are for the workspace's own build; redistribution is a separate
  decision governed by whoever holds the ROM images.
