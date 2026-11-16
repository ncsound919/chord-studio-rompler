# @chordstudio/automix

Deterministic automix engine (v1). Analyzes tracks, classifies roles, applies a
style profile, renders the plan offline, measures, and corrects faders + limiter
drive until targets are hit. Outputs a plugin-neutral **MixPlan**
(`automix.plan/v1`); adapters map it onto real ChordStudio plugins after the
plugin audit. Engine only — no UI.

## Layout (`src`)

| Module | Responsibility |
|---|---|
| `dsp/fft.ts` | radix-2 FFT, Hann window, STFT iterator |
| `dsp/biquad.ts` | RBJ biquads + exact BS.1770 K-weighting stages |
| `dsp/loudness.ts` | BS.1770-4 integrated/momentary/short-term, LRA (3342), 4x polyphase true peak |
| `dsp/envelope.ts` | RMS/peak followers, percentiles, crest |
| `analysis/features.ts` | TrackFeatures extraction (one mono STFT pass) |
| `analysis/classify.ts` | name hint wins, feature fallback, always with confidence |
| `profiles/*.ts` | `guru`, `jaycen`, `ali`, `pensado`, `maserati`, `brathwaite`, `forty`, `nichols`, `swedien` — technique traits as data, every value provenance-tagged |
| `engine/rules/*` | gain staging, HPF/EQ, de-ess/comp/duck, buses/sends/master/automation |
| `analysis/masking.ts` | Masking 2.0: Bark excitation + spreading, layers, impact, damped rounds |
| `render/*` | offline chain renderer + delay/reverb returns + limiter |
| `engine/automix.ts` | orchestration + closed loop (≤4 fader iters, limiter-drive correction) |
| `plan/schema.ts` | MixPlan types, validation, JSON (de)serialisation |
| `plan/quests.ts` | Quest projection: read-only assistive view over plan + report |
| `adapters/adapter.ts` | `PluginAdapter` interface + reference adapter |
| `adapters/overlay/*` | Overlay FX adapter: plan → real ChordStudio host + Overlay FX params, thresholds calibrated on ported plugin twins |
| `io/wav.ts`, `cli.ts` | WAV I/O + CLI (`automix stems/*.wav --bpm 140 --profile guru`) |

## Provenance

Every parameter carries `prov`: `measured` (this audio), `sourced` (cited
interview), `handtuned` (default, no citation), `rule` (derived). The decision
log in the report is the audit trail.

## Correctness notes

- K-weighting uses the exact Zolzer-shelf formulation (as libebur128/FFmpeg),
  not the RBJ shelf (which is ~0.2 dB off): EBU 3341 case 1 (stereo 1 kHz at
  −23 dBFS peak) reads −23.0 ±0.1 LUFS — locked by test.
- Loudness analysis is a single K-filtered pass (`analyzeLoudness`); the
  separate entry points are thin wrappers over it (equivalence locked by test).
- Renderer guards: EQ/filter/de-ess bands outside (0, Nyquist) are clamped or
  skipped so low sample rates can never produce NaN; `transient`/`lofi`/`width`
  are v1 passthroughs kept in the plan for adapters.
- Pan is a constant-power balance law, identical for mono and dual-mono.
- Inputs are validated up front: equal sample rates and frame counts across
  stems, no duplicate ids, no empty channel lists, no non-finite samples.
- Reverb predelay is rendered; decay shaping is adapter-side (the reference
  tail is fixed). Stereo width is measured and reported but has no stage yet.

## CLI

```
npm run build
node dist/cli.js stems/*.wav --bpm 140 --profile guru --target -9 --out automix-out
# writes mix.wav, plan.json, report.json
```

## Masking 2.0

Cross-track unmasking runs as **negotiation, not a single pass**: tracks sit in
Lead / Support / Background layers (a higher layer is never cut for a lower
one), each round measures Bark-scale excitation patterns with asymmetric
upward spreading (Schroeder) instead of rectangular band overlap, and cuts are
scaled by the profile's **Group Impact** (0–1.5, 0 disables) with per-round
**damping 1 → 0.5 → 0.25** so tracks can't fight into oscillation (max 3
rounds, 2 new cuts per track per round, 4 total; rounds stop early when nothing
new is found). Pairs on different buses negotiate at **half weight**
(`crossBus` on the score). Round 1 measures pre-chain spectra; later rounds
re-render through the current chains and re-measure. Every cut lands in
`report.maskingScores` (pair, band, overlap, depth, round, cross-bus) — the
auditable masking-meter data. Fixed rounds + fixed pair order keep it
deterministic.

## Dynamic resonances

Detected resonances become narrow **dynamic bands** (`dyneq`, Q 2.5) instead of
permanent cuts: each cuts only above its measured band-envelope p90 (+3 dB
crest allowance), capped at 2–4 dB from excess. Body is preserved when the
resonance isn't ringing; the renderer shares the de-esser's band-split
machinery (5 ms / 100 ms detector).

## Quests + autonomy tiers

Every `Decision` carries a `confidence` (0..1; rule defaults, measured values
where evidence exists: masking overlap, resonance excess, classifier score)
and an optional `deltaDb`. `questsFromResult(result, tier)` projects a
read-only quest list for assistive UI: actionable moves (masking, resonances,
de-ess, compression, ducking, sends), verify-role cards for classifications
below 0.7, check-source cards for fader corrections ≥ 3 dB, and every warning
as info. Tiers gate `autoApply`: manual never applies, copilot needs ≥ 0.85,
autopilot ≥ 0.6. Applying a quest means re-invoking `automix()` with an
accept-list — the engine stays the single writer.

## Performance (measured)

`src/test/perf.test.ts` runs the spec-shaped workload and prints the figure.

| | 10 tracks × 10 s | extrapolated 10 × 3 min |
|---|---|---|
| before | 30–50 s | ~550–900 s |
| after | **~12 s** (isolated), ~20 s under a loaded suite | **~220 s** |

The original spec target of "~10 s" was a guess; the honest budget is now
**"10 stereo tracks × 3 min in ~4 minutes" (roughly realtime)**, locked by a
regression guard at 60 s for the 10 s workload.

What the pass changed (all behaviour-preserving, verified by the suite):
- **Closed-form faders.** The fader is applied after the chain and loudness is
  additive in dB, so one base render yields every track's post-chain level and
  the fader follows directly. The old loop re-rendered the whole mix up to four
  times to converge on the same answer.
- **Limiter drive iterates on the premaster.** The limiter is only in the master
  chain, so the drive loop no longer re-renders the tracks.
- **Analytic masking re-measure.** The cuts are LTI EQ, so the next round's
  spectrum is the previous one times the band response — no per-round re-render.
- **One-pass chain render.** Solved chains are cached between the base and final
  mixes, and the dynamics solver's own renders are reused.
- **Analytic compressor solve.** The detector is threshold-independent, so the
  p95 gain reduction is evaluated in closed form instead of bisecting with up to
  30 full-track renders per compressor.
- **Fewer allocations / gated true peak.** Biquad scratch is reused across
  stages; true peak is skipped when no channel can reach the warning threshold.

Remaining hotspots, in order: per-track feature analysis (STFT + envelopes), and
the stage-by-stage dynamics solve. Both are the next tier if the budget ever
needs to be realtime-multiple rather than roughly realtime.

## Test

```
npm test        # 60 tests: 3341 accuracy, masking model, dynamics, quests, overlay adapter, perf guard, classifier, renderer, e2e + determinism
npm run typecheck
```

## Overlay FX adapter (`mapToOverlay`)

Maps a plan onto the real host + `plugins/overlay-fx` (audited 2026-09-25) and returns an
`OverlaySession`: per-track host gain/pan/output submix and insert list (plugin, param ids from each
plugin's `Ids.h`, plain values, choice indices, `chainOrder`/`irPath` state), bus submixes, master
chain, IR files, and two honest lists — `approximations` (with measured error) and `gaps`
(reason + fix + workaround). Every plan stage is either in some insert's `fromStages` or in `gaps`
(locked by test).

- **Thresholds are calibrated, not copied.** The plugins detect differently from the reference
  renderer (per-sample peak vs 256-sample block peak; RMS for opto/vari-mu; FET ratio ×1.5, knee
  ×0.12, attack ×0.5 …). `adapters/overlay/twin.ts` ports `fx::Compressor` and `fx::DynamicEqBand`'s
  gain computers; each threshold is solved so the plugin's mean gain reduction on the exact signal it
  will see matches the reference render (≤ 0.05 dB on the test material). Ratio/knee/attack/release
  are divided by the per-type scalings so effective values equal the plan's. Stages that barely act
  on the material are calibrated at a +6..+30 dB probe (detectors are gain-covariant).
- **EQ slot allocation**: plan bands (static + de-ess + dyn-EQ) are assigned to low/LMF/HMF/high by
  brute force on magnitude-response error; overflow goes to extra strips placed first.
- **Reverb**: Overlay Reverb is convolution-only and ships no IRs, so the adapter emits the reference
  reverb's own impulse response (`referenceReverbIr`, exact — the reference reverb is LTI).
- **Sends**: the host has no track sends → each send becomes an insert with
  `mix = s/(1+s)`, `output = −20·log10(1−mix)` (exact for one linear return per track).
- **Master**: Overlay Master has no input drive → a Channel Strip before it carries the drive;
  maximizer ≠ reference limiter, so bounce in the host, measure with `Loudness.cpp`, and call
  `correctDrive(session, measured, target)`.
- Known gaps it reports: kick→808 ducking (no sidechain in host or strip), transient shaping,
  host sends, master drive, Channel Strip HPF max 350 Hz (hats/fx want up to ~800 Hz).

CLI: `node dist/cli.js stems/*.wav --bpm 140 --profile guru --overlay` also writes
`overlay-session.json` and `ir/*.wav`.

## 2026-09-25 engine fixes

- Compressor thresholds were computed once from the raw, untrimmed 10 ms-RMS envelope while the
  renderer detects block peaks after trim/HPF/EQ; actual GR missed the profile target (hats ~8.5 dB
  mean GR for a 2 dB target, kick 0.95 dB p95 for 2). `solveChainDynamics` now solves each threshold
  on the assembled chain's real signal with the renderer's detector (p95 GR within 0.1 dB, test
  `dynamics-solve.test.ts`, which fails on the previous engine).
- De-ess / dyn-EQ thresholds re-measured with the renderer's own band detector on the chain signal
  (the raw-feature thresholds made the de-esser cut ~5.5 dB almost continuously).
- The reference delay return summed the undelayed input at 0.6 (a dry copy of every sent track);
  it is now 100% wet.

Still open (not changed): `premasterLufs` and `snareVerbDecayMs` profile fields are not used by the
engine (snare sends go to the shared plate), and the reference master (tanh limiter) can land ~1 LU
under target / slightly over the −1 dBTP ceiling — the Overlay path replaces it with the real
maximizer + `correctDrive`.
