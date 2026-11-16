# MPC reverse-engineering: insights for ChordStudio

Method: recourse's Ghidra reverse-engineering sidecar
(`python/ghidra_service`, `:8510`), plus a hardened, decompile-limited copy
(`:8511`), the sidecar `/ghidra/entropy` helper, recourse's real learning sink
(`POST /api/recourse/ghidra/learn` on `:3050`), and static string extraction.
Target: `C:\Program Files\AKAI Professional\MPC` (MPC 2.x desktop).

Honest scope notes:

- `MPC.exe` (51 MB) exceeds the sidecar's per-file analysis budget: a full
  Ghidra pass was killed at its 42-minute cap. Its results here come from a
  short-capped Ghidra pass (sections + partial functions) plus raw string
  extraction. `PluginScanner64.exe` (3.6 MB) completed a **full** Ghidra
  analysis. `Hybrid.dll` (14 MB) did not complete.
- Findings are deterministic observations over real artifacts, not a security
  verdict.

---

## 1. `.progression` format (highest-impact)

Real schema (MPC writes pretty JSON; 42 factory files inspected):

```json
{ "progression": {
    "name": "Classic-Classic Major",
    "rootNote": "C", "scale": "Major", "recordingOctave": 4,
    "chords": [ { "name": "Cmaj7", "role": "Normal", "notes": [60,64,67,71] } ] } }
```

Corpus stats across the 42 factory files (530 chords, 206 unique chord names):

- **Scales**: Natural Minor ×19, Major ×15, Chromatic ×6, Pentatonic Minor ×2.
- **Roots**: sharps only (C ×19, A# ×5, D ×5, F ×4, A ×3, E ×3, B ×2, D# ×1).
- **`role`**: `Root` ×40, `Normal` ×487, `BelowRoot` ×2, `AboveRoot` ×1.
- **Chords per file**: 16 ×23, **8 ×18**, 18 ×1.
- **Notes per chord**: 2–9 (2-note dyads occur; 9-note voicings occur).
- **Note range**: MIDI 28–98; chord widths up to 46 semitones.
- **`name` is a free-text label**, not parsed: it mixes `f` for flat
  (`Ef7`, `BfM7`, `C7f13`), case (`M7`/`Maj9`/`min7`/`mi7`), and odd labels
  (`F2`). `notes` is the authoritative data.

### ChordStudio issues found

1. **Three MPC factory files are rejected today.** `GuitarJazz1`,
   `GuitarPop3` and `RhodesBallad` use the misspelled top-level key
   `"progession"`. `parseProgression` reads only `"progression"`
   (`Source/music/ProgressionIo.cpp:12`) and returns
   `"Not a valid .progression file"`. MPC's own UI even has the typo string
   `"Convert To Proegression (Generic)"`. **Fix:** accept
   `progression` ?? `progession` (and fail only when neither exists).
2. **`scale` cannot be resolved.** MPC stores a *display name*
   (`"Natural Minor"`, `"Pentatonic Minor"`, `"Chromatic"`); ChordStudio's
   `findScale` matches an **id** (`Source/chords/Scale.h`), e.g. `minor`,
   `minorPentatonic`. Imported `scale`/`rootNote` are stored and re-exported
   but never applied (`ProgressionLibraryController.cpp:161-163`;
   pad-perform uses `composition->settings()`, `HardwareInputController.cpp:151,157`).
   **Fix:** an MPC-name → scale-id alias map, and 6/42 files use `"Chromatic"`,
   which ChordStudio has no scale for at all.
3. **`role` is not interpreted.** The MPC manual (p49) defines
   `Root` / `Normal` / `AboveRoot` / `BelowRoot` as the chord's octave
   placement relative to its root; ChordStudio documents only Root/Normal
   (`Progression.h:12`) and ignores it. **Fix:** treat role as voicing/octave
   metadata on import.
4. **Don't assume 16 chords.** 18 of 42 files carry 8.
5. **Root spelling:** files use sharps; MPC's UI uses flats
   (`Ab-Maj`, `Bb-Maj`, `Db-Maj`, `Eb-Maj`, `Gb-Maj`). Accept both and map
   enharmonically.

## 2. Pad Perform — feature model to borrow

MPC persists Pad Perform in `Pad Perform Settings.xml` with keys:
`PadPerform.{Type, ScaleType, BaseNote, ScaleBasedChord, ChromaticChord,
BankBehaviour, StartOctave, ProgressionIndex, ProgressionName, Velocity}`.
Binary symbols confirm the model:
`Scale::{Type,BaseNote,ScaleTypes}`, `ChordFromScale::{ScaleBasedType,
ChromaticType}`, `PadPerformance::ScaleProvider`; UI strings include
`"Notes - Chord"`, `"Notes - Progression"`, `"Constrain notes to scale"`.

ChordStudio's pad-perform (`Source/app/ProgressionLibraryController.h:74`,
`HardwareInputController.cpp:149-177`) has mode (0 progressions / 1 chords /
2 notes), a 3-step chord type and an octave shift. Gaps vs MPC:

- no **Scale-based vs Chromatic** chord distinction (MPC's `ChordFromScale`);
- no `BaseNote` / `ScaleType` / `StartOctave` (ChordStudio ties pad output to
  `settings().keyPc` and `settings().scale`);
- no `BankBehaviour`, `Velocity`, or `ProgressionName`.

## 3. Scale vocabulary

MPC scale names seen in the binary and their ChordStudio id (`Scale.cpp`):

| MPC name | ChordStudio id |
|---|---|
| Major | `major` |
| Natural Minor | `minor` (Aeolian) |
| Harmonic Minor | `harmonicMinor` |
| Melodic (Minor) | `melodicMinor` |
| Pentatonic Minor | `minorPentatonic` |
| Pentatonic Major | `majorPentatonic` |
| Dorian / Phrygian / Lydian / Mixolydian / Locrian | same ids |
| Blues | `minorBlues` |
| Major Bebop | `bebopMajor` |
| Whole Tone / Diminished / Augmented | `wholeTone` / `dim*` / `augmented` |
| **Chromatic** | *(none)* |
| **Rock/Blues** | *(none)* |

## 4. Plugin scanner interop (`PluginScanner64.exe`)

Full Ghidra analysis: PE x64, 6657 functions, 9 sections, **no RWX section**
(DEP/NX-compliant), MD5 `97b040b1…`. It is a **JUCE** app
(`PluginScannerApplication@juce`, `AudioPluginFormat@juce`,
`AudioProcessorParameter@juce`) — same framework as ChordStudio.

Observed out-of-process scan protocol (matches ChordStudio's Roadmap Track 3
design and offers concrete details):

- Parent launches the scanner via `ShellExecuteW` (separate process).
- Parent/child IPC over a **named pipe** (`\\.\pipe\…`,
  `CreateNamedPipeW` / `ConnectNamedPipe` / `DisconnectNamedPipe`), with
  `"broken pipe"`, `"stream timeout"`, `"no child process"` handling and
  `"!! killing thread by force !!"` on hang.
- Result is written to **`MpcPluginScanResult.xml`** (`ScanResult`,
  `"Running scanner "`, `"*** Scan fail:"`, `"Crashed"`).
- **VST2 as well as VST3**, including VST2 **shell** plugins
  (`VSTPluginMain`, `isShell`, `supportShell`, `shellCategory`, `VSTXML`).
  VST2 search paths: `HKLM\Software\VST\VSTPluginsPath`,
  `\Steinberg\VstPlugins`, `\VstPlugins`.
- UI-thread DPI helpers (`SetProcessDpiAwareness*`) — the scanner is
  DPI-aware so plugin editors render correctly.

Suggested takeaways for `ChordStudioScanner.exe`: adopt a named-pipe IPC plus a
scan-result file (durable, inspectable), model explicit `Crashed`/timeout
states, and consider VST2/shell support and DPI awareness.

## 5. Arpeggiator — a missing subsystem

MPC ships a global arpeggiator (`ArpeggiatorOpener`, properties for
enabled/latched/`ArpIndex` mode/velocity/octave-span/sustain-latch) and **80
arp patterns** in `Arp Patterns/` (standard MIDI type-1, 480 ppq, 1–4 bars,
note range ~36–84; pattern names include `Major Pattern`, `Minor Pattern`,
`Major7 Pattern`, `Minor7 Pattern`). ChordStudio has a drum step sequencer but
no arpeggiator / pattern bank over its progressions — a natural extension.

## 6. Legacy Akai formats MPC still reads (converter parity)

MPC's open-dialog filter (from the binary):

```
*.50s;*.50k;*.50v;*.akp;*.aps;*.prg;*.pgm;*.set;*.s1p;*.s3p;*.xpm;
*.xpl;*.fxp;*.xfx
```

i.e. MPC5000 (`.50s/.50k/.50v`), MPC4000 (`.s1p/.s3p`), MPC3000 (`.prg/.pgm`),
plus `.akp`, `.xpm`, `.xpl`, VST `.fxp/.xfx`. Candidate import targets if
ChordStudio wants to position as a converter.

## 7. Recourse workflow and one bug to fix

What worked:

```powershell
$env:GHIDRA_HOME = 'C:\ghidra_12.1.3_PUBLIC'
cd python\ghidra_service
uvicorn main:app --host 127.0.0.1 --port 8510
# POST base64 to /ghidra/analyze ; /ghidra/entropy ; and
# POST /api/recourse/ghidra/learn (X-Api-Secret) to fold into the learner.
```

Real `/learn` output for `PluginScanner64.exe`: `reward=0.2`, one `anomaly`
signal (`risk 100/100`), one repair row, and a remediation plan. The risk
heuristics are noisy on a legitimate JUCE/C++ binary — substring matches on
imports (`gets`, `system`, `isdebuggerpresent`) and a packer hint
(`"unknown compression method"` → `mpress`). Treat the score as an indicator,
and consider tightening `SUSPICIOUS_IMPORTS`/`PACKER_STRINGS` to exact symbol
matches to cut false positives.

**Bug:** on analysis timeout, `run_analysis` calls `subprocess.run(cmd,
capture_output=True, timeout=…)` on `analyzeHeadless.bat`. When the timeout
fires, only the batch wrapper is killed; the orphaned `java` child keeps the
inherited stdout/stderr pipes open, so `subprocess.run` **never returns** — the
`/ghidra/analyze` request hangs forever and the JVM leaks (blocks further
analyses). Reproduced with both `MPC.exe` and `Hybrid.dll`.

**Fix (used locally, worth upstreaming):** run with `Popen`, stream
stdout/stderr to a file (not a pipe), and on timeout kill the tree with
`taskkill /F /T /PID <pid>`. Also, for very large binaries, lower
`MAX_DECOMPILE` in `ExportAnalysis.java` and/or pass a short
`analysis_timeout_sec`; sections and defined strings still export, which is
where the music/format vocabulary lives.

## 8. Binary facts recorded

| Artifact | Format | Sections | Notes |
|---|---|---|---|
| `MPC.exe` | PE x64 | .text 23.2 MB (rx), .rdata 25.1 MB (r), .data 2.3 MB (rw), no RWX | entropy 6.86 (not packed); 40k+ functions; short-capped analysis |
| `PluginScanner64.exe` | PE x64 | 9 sections, no RWX | 6657 functions; JUCE; named-pipe VST2/VST3 scan |
| `Hybrid.dll` | PE x64 | — | entropy 6.52 (not packed); analysis incomplete |

`MPC.exe` MD5 `886d68abe447b32061de2e42616a6531`;
`PluginScanner64.exe` MD5 `97b040b10ef3878df6a8b0b5b51001a5`.
