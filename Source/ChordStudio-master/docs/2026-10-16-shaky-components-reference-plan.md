# ChordStudio — shaky components: reference-driven plan

- **Date:** 2026-10-16
- **Why this exists:** the previous passes produced green checks that did not
  correspond to working software. This plan replaces guesswork with **named
  references** (real tools installed on this machine, and real source), and with
  a verification rule: no item is "done" until its check has been **seen to
  fail**.
- **Rule:** every claim below is tagged `[measured]`, `[blocked]`, `[known]` or
  `[unmeasured]`. Nothing is asserted as working because a test passed.

---

## 0. What is actually verified right now

| Item | State |
|---|---|
| Mixer (J6/J18/J19/J20) | `[measured]` fixed and green. Offline renders now re-arm track/submix/master gain ramps (`AudioEngine.cpp:1138`). Full `chord_journeys` 169 checks / 0 failures, up from 6 failures. Two root causes: engine ramp bug + a full-scale kick fixture measuring the safety limiter. |
| Mixing-profile names (right of publicity) | `[measured]` nine profiles renamed to function names, retired ids behind `PROFILE_ALIASES`; old sessions still load. |
| Layout starvation | `[measured]` Compose workspace 24px → 217px, unreachable controls 2 → 0, locked by `e2e/layout.spec.ts`. |
| **Voice stealing** | `[measured]` fixed **and verified** — the check now bites. See §1. |
| **Latency** | `[unmeasured]` never measured. |
| **Synth patch distinguishment** | `[measured]` fixed: closest pair now `ORGAN/STRINGS d=0.02550`, **0** patches under 0.02 (was 4). See §3. |
| Chop workflow | `[known]` gap listed against the MPC manual; not built. |
| Progression musicality | `[unmeasured]` |
| Professional UI | `[known]` plan exists (`docs/2026-10-15-ui-ux-refinement-plan.md`); measured cause is 11px type ×79 and 880 inline styles vs 26 classnames. |

**Tooling built this pass:** `Source/tools/FmMeasure.cpp` → CMake target
`ChordFmMeasure` (`build-beatready/Release/ChordFmMeasure.exe`). It renders the
factory bank headlessly and prints numbers. That is the instrument for §1 and §3.

---

## 1. Voices — "chord voices cut off at weird points"

### Root cause `[measured]` — confirmed against the reference

The reference is **JUCE's own `Synthesiser`**, which is the framework this app is
built on: `C:\Users\User\Documents\JUCE\modules\juce_audio_basics\synthesisers\juce_Synthesiser.cpp:525`.

JUCE's `findVoiceToSteal` priority:
1. a free voice;
2. **the oldest voice already playing the target pitch** (a re-strike takes its
   own voice, so no other note is disturbed);
3. the oldest **released** voice;
4. the oldest **unprotected** voice — **the lowest and highest sounding notes are
   protected**, because they anchor a chord;
5. everything protected → highest note, then the bass.

ChordStudio's `FMSynth::findVoiceForNoteOn` was: free → released → **oldest,
period**. Consequences, straight from the difference:
- re-striking a held chord note stole an **unrelated** voice;
- because the lowest note is struck first, it is the oldest, so **the bass died
  first** — the most audible version of the symptom.

### Fix — verified

JUCE's algorithm is implemented in `Source/audio/fm/FMSynth.cpp:335`
(`findVoiceForNoteOn`). A test seam keeps the pre-fix allocator reachable in the
**same binary** via `CS_FM_OLD_STEAL=1`, so no edit/restore cycle is needed
(which is how a stale build gets compared to a fresh one).

### Verified `[measured]` — the check bites

`ChordFmMeasure` saturates the pool (32 held notes, 40..71), then strikes pitch
**79** — a pitch NOT already held — and counts voices still carrying the bass
(40):

- **old rule** (`CS_FM_OLD_STEAL=1`): bass `1 -> 0` — stolen. **RED**
- **new rule** (default): bass `1 -> 1` — intact. **GREEN**

The first version of this check re-struck a *held* note and was decoration: it
read `1 -> 1` on **both** rules, because `FMSynth::noteOn` frees any voice
already playing the struck pitch *before* asking the allocator
(`FMSynth.cpp:524`), so the steal path is never reached. Striking an **unheld**
pitch forces a real steal, and with that the check discriminates.

---

## 2. Latency `[unmeasured]`

Not yet measured, so not yet planned in detail. What will be measured, in order:

1. **Reported graph latency** — `AudioEngine::masterLatencySamples()` and what the
   device selector/preamble advertises, by buffer size.
2. **Buffer size and sample rate at runtime** — read from the running app's audio
   device, not from a default in source.
3. **True round-trip** — the only honest number: play an impulse out and record it
   back, or measure the offline render's leading silence against a known event.
4. **Plugin delay compensation** — whether an insert's reported latency is
   compensated in the graph and in the bounce (the mixer already has a `graphLat`
   skip; this checks it equals the sum of insert latencies).

Reference for what "good" is: FL Studio is installed (`C:\Program Files\Image-Line`)
and is the reference DAW for low-latency Windows behaviour; its per-plugin
"latency" and the audio settings panel are the comparison, not a guess.

---

## 3. Synth quality and patch distinguishment `[partially measured]`

### Measured

`ChordFmMeasure` over the 26-patch factory bank:
- **peak 0.2554, no NaN** — headroom is conservative and nothing clips `[measured]`;
- **15 pairs are within d < 0.05 of each other, 4 within d < 0.02** `[measured]`;
- worst: **`STRINGS` / `WIND` d = 0.00052** — a Pads patch and an FX patch that
  are effectively the same sound.

The clustering is a **family**, not random: `STRINGS`, `CHOIR`, `WIND`,
`JUNO PAD`, `WARM PAD`, `SPACE` are all slow-attack sustained patches, and
`ORGAN` sits within 0.05 of four of them.

**Metric caveat, recorded:** the first version of the harness fingerprinted the
*note tail*. `ENV_SHORT`/`ENV_PERC` have sustain level 0, so their tails are
silence and the metric reported 9/26 duplicates — a false positive from a fixture
that could not distinguish them. It now fingerprints the **loudest window** and
returns a distinct "silent" sentinel. The corrected number is 4/26 under 0.02.

### Fixed `[measured]` — the pad/FX family differentiated

The duplicates were all `ALG_ADD` harmonic stacks sharing ratios 1/2/3/4, so they
were spectrally the same sound. Four factory patches were given distinct
spectra in `Source/audio/fm/PatchLibrary.cpp`:

- `WIND` — `ALG_ADD` 1/2/3/4 → `ALG_PAIRS` fb 5, ratios **1/7/13/19** (inharmonic).
- `CHOIR` — 1/2/3/4/6/5 → odd-harmonic **1/3/5/7/9/11** (vocal formant).
- `SPACE` — 1/1 → **1/3/9/17** with mod.
- `RHODES` — separated from `E.PIANO` (fb 4, partial ratio 21).

**Before → after** (`ChordFmMeasure`): closest pair `STRINGS/WIND` `d=0.00052` →
`ORGAN/STRINGS` `d=0.02550`; patches within 0.02 of another **4 → 0**;
near-duplicate pairs (`d<0.05`) **16 → 8**. Peak `0.2554`, no NaN (unchanged).

### References to use before changing anything `[known]`

The CS-6 is a **DX7-modelled 6-operator FM** engine (operators, algorithms,
key-velocity sensitivity, coarse/fine ratios — DX7 vocabulary). The right
references are therefore:

- **`Dexed`** — open-source DX7 emulator (the canonical OSS reference for
  6-op FM: envelope curves, algorithm tables, anti-aliased operators);
- **`Surge XT`** — open-source synth with a correct oversampling/anti-alias
  strategy to compare against the 2× + 96-tap decimator here;
- **the DX7 algorithm chart** — to check `AlgorithmInfo.cpp`'s 32 graphs against
  the real routing rather than trusting the table in the tree.

### Cymatics plugins — for inspiration `[blocked]`

Installed: `Halo`, `Pandora`, `Origin`, `Deja Vu`, `Ripple`, `Space Cadet`,
`MIDI Shredder` under `C:\Program Files\Common Files\VST3`.

- **REA can open them** (`[measured]` — Halo opens, PE x86_64, sha256
  `5162ef55…`, and it is JUCE-based) **but cannot analyse them**: the analysis
  provider is Ghidra and it reports `GHIDRA_INSTALL_DIR is not set`. The variable
  is now set at user scope (`C:\ghidra_12.1.3_PUBLIC`), but the MCP server reads
  its environment **at launch**, so **REA needs an opencode restart** before it
  can decompile anything.
- Raw string extraction was **low yield** (`[measured]` — mostly PE noise, zlib
  error strings, VST3 host metadata). For a JUCE plugin the useful surface is the
  **parameter list**, which is real architecture: it names the oscillators,
  filter, envelopes, LFOs and FX and their ranges. That is the extraction to run,
  not strings.

**Plan for the Cymatics pass, once REA is live:** for each of the four synths,
enumerate parameters (name, default, range, discrete steps) and map the module
list. That is the "how it works" that is actually informative, and it is
measurable without decompiling. Only decompile where the parameter list leaves a
real question.

---

## 4. Chop workflow `[known]` — the gap is written, not built

Reference: the installed **MPC 2.10 manual**, `docs/MpcSoftwareManual.pdf`,
Chop Mode pp. 153–161 (already extracted to text). The engine already implements
all four chop modes (`Source/audio/SampleChopper.h:24`); the missing surface is
workflow:

`+Slice` at the playhead during playback · tap an unlit pad to drop a marker
while the sample plays · split / combine-with-previous / remove-all · `Link
Slices` · the Convert-To matrix (today only "Chop → pads") · `Create Events` ·
`Crop Samples` · `Patched phrase` · `Pad Audition` One Shot/Note On · cue
playhead + `>Play` · per-sample `Detect BPM` / `Detect Key`.

Verification: the engine's chop is pure C++ and already unit-tested in
`DrumTests`; each new verb gets a test that fails without it. MPC's own output
files are the reference artefacts.

---

## 5. Method — the rule this plan enforces

For **every** item, in this order:

1. **Name the reference.** The real implementation to compare against — JUCE
   source on disk, the MPC manual, Dexed/Surge XT, FL Studio, or the installed
   plugin's parameter surface. No item proceeds on intuition.
2. **Build the measurement.** A number the instrument reports (`ChordFmMeasure`
   is the first one). If it cannot be measured, say so and stop.
3. **Prove the measurement bites.** Break the thing under test and watch the
   check go red. An un-falsified check is decoration. *(The voice check failed
   this step this pass — that is why §1 is blocked, not done.)*
4. **Fix.**
5. **Re-run and report the number, before and after.**

## 6. Sequence

1. **Unblock REA** (restart opencode) → Cymatics parameter pass → informs §3.
2. **Voices** — build the saturating test, prove it bites, re-verify the fix (§1).
3. **Latency** — measure the four numbers in §2.
4. **Patch distinguishment** — differentiate the pad/FX family using the Dexed
   and DX7 references, re-measure `ChordFmMeasure` until the closest pair is
   above the duplicate threshold.
5. **Chop workflow** (§4).
6. **UI pass** (`docs/2026-10-15-ui-ux-refinement-plan.md`).
7. Progression musicality — still needs a reference chosen before it can start.

## 7. Honest blockers

- **REA cannot decompile until opencode restarts** — `GHIDRA_INSTALL_DIR` is set
  but the MCP reads env at launch.
- A full Ghidra pass on a 49 MB binary (MPC.exe) does not fit in ~2.6 GB free RAM;
  the Cymatics plugins (12–29 MB) are the tractable targets.
- **The voice fix is unverified** and is not to be reported as done.
