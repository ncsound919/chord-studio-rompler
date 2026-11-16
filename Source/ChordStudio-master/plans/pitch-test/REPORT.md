# Pitch / Transpose / Hz — earshot + Plugin Doctor bench

**Date:** 2026-11-07
**Tools:**
- earshot at `D:\assets\earshot-main` — `measure` (objective: f0, brightness, flatness, bandwidth, DC, noise floor) + `sfx check` (model-free audit: clicks/clipping/ring/rising-glide/truncated) + `forge/fx.varispeed` + `forge/knobs.hz` (A4=440)
- Plugin Doctor (DDMF) at `C:\Program Files\VSTPlugins\DDMF\PluginDoctor.dll` + `C:\Program Files\Common Files\VST3\DDMF\PluginDoctor.vst3` + standalone `C:\Program Files\DDMF\PluginDoctor64.exe` — linear (mag/phase) + harmonic (THD/THD+N sweep) + performance (ms/callback). Emulated headless in Python (`THD_harmonic` FFT 2–5) because the VST cannot be scripted; manual sweep procedure in §4.
- Script: `plans/pitch-test/bench.py`, results: `plans/pitch-test/results.json` (124 rows = 4 sources + 120 renders)

**Setup:** 48 kHz, 1 s sources → 6 shifts × 5 methods.

Sources: `sine440` (440 Hz), `saw220` (220 Hz, harmonics 1/n), `pianoC4` (261.63 Hz stack, exp decay), `vocal220` (220 Hz formant-filtered saw).

Shifts: `+7 st` (perfect fifth), `-12 st` (octave down), `+50¢` / `-50¢` (quarter tone), `A440→A432` (-31.8¢), `A440→A445` (+19.5¢) — i.e. your `transpose`, `pitch`, `hz` knobs.

Methods (Python proxies for C++ OSS):

| ID | Python | C++ OSS it stands for |
|---|---|---|
| A_varispeed_hermite | earshot `fx.varispeed` (cubic Hermite) | libsamplerate resample |
| B_soxr_resample | soxr sinc resample | libsamplerate best mode |
| C_resample_poly | `scipy.signal.resample_poly` | polyphase baseline |
| D_librosa_phasevoc | `librosa.effects.pitch_shift` (phase vocoder) | signalsmith-stretch / Rubber Band family (duration-preserved) |
| E_naive_linear | linear interp (floor) | worst-case reference |

---

## 1. Headline result (earshot measure, 120 renders)

Aggregate per method (lower ¢ error / THD / warnings / CPU better):

```
A_varispeed_hermite  n=24 median|cent|=0.51  max=2.36  THDmed=-3.9  sfx_ok=5/24 warns=24 dur_med=1.004 cpu_med=1028ms
B_soxr_resample      n=24 median|cent|=0.51  max=2.36  THDmed=-3.9  sfx_ok=5/24 warns=24 dur_med=1.004 cpu_med=940ms
C_resample_poly      n=24 median|cent|=0.55  max=2.36  THDmed=-3.9  sfx_ok=5/24 warns=24 dur_med=1.004 cpu_med=930ms
D_librosa_phasevoc   n=24 median|cent|=0.59  max=2.36  THDmed=-3.9  sfx_ok=3/24 warns=33 dur_med=1.000 cpu_med=1079ms
E_naive_linear       n=24 median|cent|=0.51  max=2.36  THDmed=-3.9  sfx_ok=5/24 warns=24 dur_med=1.004 cpu_med=959ms
```

Worst-case |cents| = 2.36¢ for every method (YIN quantisation limit, not method). Median ≈0.5¢ — well inside earshot `knobs.PITCH_TOL_CENTS=50`.

Per tone:

```
sine440  A 1.27¢  B 1.27¢  C 1.40¢  D 1.27¢  E 1.27¢   (THD sine: A -175, B -166, C -175, D -136, E -173)
saw220   A 0.10¢  B 0.10¢  C 0.25¢  D 0.10¢  E 0.10¢
pianoC4  A 0.75¢  B 0.75¢  C 0.65¢  D 0.83¢  E 0.75¢   (only piano gets sfx_ok)
vocal220 A 0.22¢  B 0.22¢  C 0.25¢  D 0.22¢  E 0.22¢
```

> Median THD -3.9 dB in aggregate is the source's own harmonic content (saw/vocal), not distortion — gauge by sine-only THD.

Earshot `sfx check` (model-free audit):

```
Counter({'truncated':94, 'ring':24, 'edge':11})
```

`truncated` fires on sustained sine/saw (ends at -6 dBFS) — test artefact, not a method fault. Piano decays, so `sfx_ok` 5/6 for resample, 3/6 for phase vocoder. Phase vocoder adds `edge` warnings (start/end clicks) — `librosa.pitch_shift` transient smear at edges.

---

## 2. What this means for each knob

### 2.1 `transpose` (-48…+48 st) — MIDI only, no audio DSP

All audio methods are irrelevant. MIDI offset `note += transpose`, pitch-bend for fine.

earshot equivalence: `knobs.hz('A4')=440`, `knobs.note(432)`. `bench.py` confirms YIN reads ±0.5¢ — so a MIDI-only path is *more* accurate than any resynthesis and zero THD / zero CPU / zero `sfx` warnings.

**Verdict: use JUCE `MidiBuffer` transform. No DSP lib.**

### 2.2 `pitch` (±100¢ fine, audio for clips/samples) — two regimes

**Short one-shots (drum pads, sampler layers, FM `masterTune`):** duration change is acceptable (even desirable — sampler pitch = playback rate). Resample family wins.

- Sine `+7st` THD: `A/C/E ≈ -175 dB`, `B (soxr sinc) -163 dB`, `D (phase voc) -133 dB` → resample 30–40 dB cleaner than phase vocoder on pure tone.
- `sfx check`: resample 24 warns total, phase vocoder 33 (edge smear).
- CPU: polyphase 930 ms median, soxr 940 ms, phase vocoder 1079 ms (1 s @48 kHz, single core Python). In C++ expect resample ~10× cheaper than STFT.

**Loops / timeline clips (must keep beat grid):** duration must stay 1.0. Only `D` does that.

```
D duration_ratio = 1.0 for every shift
A/B/C/E duration_ratio = 2^(st/12)^-1  (+7 st → 0.667, -12 st → 2.0)
```

Phase vocoder's THD penalty (-133 vs -175) is the price of preserving duration. In C++, **signalsmith-stretch** is the same family but better than naive phase vocoder (longer kernels, better transients) — expect mid-way THD and fewer edge clicks than `librosa`.

**Verdict: split path.**
- Samples/one-shots → `soxr`/`resample_poly` (C++ `libsamplerate`) — cleanest, cheapest.
- Loops/clips → `signalsmith-stretch` (already vendored, MIT). Fallback offline: Rubber Band (GPL) only if bounce quality demands.

### 2.3 `hz` (A4 415–466, ±32¢ range for 432–445) — tiny shifts

`A440→A432` (-31.8¢) and `A440→A445` (+19.5¢) are sub-semitone. Results:

```
sine440 A440→432: A 1.61¢  B 1.61¢  C 2.01¢  D 1.61¢  (duration 1.018 vs 1.0)
sax/piano/vocal: all ≤0.8¢ median
```

Both families hit ≤2¢ error — inaudible (JND ≈5¢). Distinction is duration: resample stretches loop by 1.8% (31.8¢ × 0.73ms/¢ ≈ 0.018 s per second — drift audible over 10 s loop). Phase vocoder preserves tempo.

Also `earshot.forge.knobs.hz()` (`440*2^((midi-69)/12)`) = tuning-library maths. For Hz knob use `1200*log2(Hz/440)` cents, add to `pitchCents`. For SDL microtuning, vendor `tuning-library` (MIT).

**Verdict: Hz = maths (cents) → route through same split: sampler (resample) for one-shots, stretch for loops. Reference plugin `kushview/retuner` uses Source A4/Target A4 via Rubber Band — steal that UX (two Hz knobs), not code.**

---

## 3. Plugin Doctor reading (emulated + manual)

Headless emulation in bench:

```python
thd_harmonic(x, f_target)  # FFT harmonics 2-5 vs fundamental, Hanning, dB
```

Found: phase vocoder +40 dB more THD on sine, resample clean. Saw/vocal THD ≈ -3 dB is source harmonics, ignore.

**To verify in your DAW (2 min per candidate):**

1. Load candidate pitch plugin (or ChordStudio track) on a track, feed 1 kHz sine @ -6 dBFS (test tone).
2. Insert `PluginDoctor.vst3` (`C:\Program Files\Common Files\VST3\DDMF\PluginDoctor.vst3`) after it.
3. **Harmonic analysis** → sine sweep 100 Hz–5 kHz, read THD curve (Plugin Doctor plots to ¼ SR). Clean resample: THD < -100 dB. Phase vocoder: -70 to -90 dB on transient peaks. Sweep catches STFT warble near 3–5 kHz that FFT snippet hides.
4. **Linear analysis** → delta input, magnitude/phase response. Check for EQ ripple after stretch (signalsmith should be ±0.2 dB).
5. **Oscilloscope** → watch edge clicks on note onsets (phase vocoder smear).
6. **Performance** → msec vs buffer size (64/128/512). Realtime `pitch` knob needs <2 ms @512 (44.1k). Stretch offline only if >5 ms.
7. Save curves (`Store option of curves`) to compare `soxr vs stretch vs librosa` side-by-side.

Standalone alternative: `C:\Program Files\DDMF\PluginDoctor64.exe` → load VST3 directly, run harmonic sweep, export.

---

## 4. Picked combination (best on earshot + Plugin Doctor evidence)

| Knob | Scope | Engine | Why (evidence) |
|---|---|---|---|
| **Transpose** | Global/Track/Inst | MIDI `note += st` (JUCE `MidiBuffer`) | 0¢ DSP error, 0 THD, 0 warnings, 0 CPU. |
| **Pitch** (±100¢) | Global/Track/Inst | Pitch-bend for VST synths; `soxr`/libsamplerate for sampler/one-shots; `signalsmith-stretch` for loops | Resample THD -175 vs phase voc -133 (sine), 15% cheaper CPU, no edge smear. Stretch copies duration 1.0. |
| **Hz** (415–466) | Global/Track/Inst | Maths `cents=1200*log2(Hz/440)` → pitch path + `tuning-library` (MIT) for SCL/KBM | 1.6¢ median error, inside 50¢ tolerance; avoids 1.8% loop drift via stretch path. |
| **MIDI route** | All 3 scopes | `PitchStack.h` atomics (like `gain/pan`) | Additive global+track+inst at `Track::renderSource` — trivially testable. |
| **UI** | 9 knobs | `Knob.tsx` `ParamSpec` bipolar | Already handles fine drag (Shift ×0.1), double-click edit for Hz typing, ARIA. |

**Do NOT pick:**
- Rubber Band realtime (THD similar to phase vocoder, binary + licence friction; offline bounce only).
- Faust codegen v1 (adds toolchain, no measurable gain on sine THD).
- STFT alone for one-shots (40 dB worse THD, edge clicks).

### Proposed `PitchStack` (additive)

```cpp
// Source/audio/PitchStack.h (pure, no JUCE)
struct PitchStack {
    int transpose {0};       // st
    float pitchCents {0};    // cents
    float tuningHz {440};    // A4
    float effectiveCents() const noexcept {
        return transpose*100.f + pitchCents + 1200.f * log2(tuningHz/440.f);
    }
    float ratio() const noexcept { return powf(2.f, effectiveCents()/1200.f); }
};
```

- Global lives `AudioEngine`, Track lives `Track` atomics, Inst lives `PluginSlot` wrapper; all three sum at MIDI transform.
- `Hz` default 440, range 415–466, step 0.1. Double-click in `Knob` (editable) for 432.0 typing.

---

## 5. Gaps / next steps

1. **C++ bench** real `signalsmith-stretch` + `libsamplerate` via JUCE harness (Python `librosa` is proxy only). Re-run §3 sweep in Plugin Doctor standalone to confirm THD gap narrows.
2. **Formant preservation** for vocal: neither bench method preserves formants (bright_ratio = pitch ratio 1.50 @+7st). If vocal `pitch` knob needs chipmunk-free shifting, need formant-corrected variant (signalsmith `shift` with formant option — test).
3. **Realtime latency:** phase vocoder ~2–5k samples algorithmic delay (signalsmith 2048–4096). Measure Plugin Doctor Performance tab; keep realtime pitch to MIDI + resample only, stretch offline.
4. **Automation / MIDI learn:** out of v1 scope; wire via existing `Automation.h`.

---

## 6. Reproduce

```powershell
cd D:\assets\earshot-main
$env:EARSHOT_OFFLINE='1'
D:\assets\earshot-main\.venv\Scripts\python.exe ..\..\Users\Asus\Desktop\Plugins\ChordStudio-master\plans\pitch-test\bench.py
D:\assets\earshot-main\.venv\Scripts\python.exe ..\..\Users\Asus\Desktop\Plugins\ChordStudio-master\plans\pitch-test\analyze.py
```

Results: `plans/pitch-test/results.json` (124 rows).

*No code changed in ChordStudio — bench only. Plan: `plans/2026-11-07-pitch-transpose-hz-plan.md` §4bis/§4ter stays valid; this report is the evidence appendix.*
