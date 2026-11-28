# Analog voice and output chain

The rompler's sampler voices now run through the shared `AnalogCore`
(`Source/AnalogCore.hpp`, canonical copy in `analog/AnalogCore.hpp`). The JUCE
parameter set, state format and web-UI bridge are unchanged: the new behaviour
is driven by existing controls, not by new parameters.

## Signal path

```
sample reader (mipmapped)
  -> per-voice state-variable filter (existing)
  -> finite slew limiter          analog::AnalogVca path
  -> DC servo (1.6 Hz HP)
  -> 2-pole reconstruction LP     analog::OtaFilter
  -> exponential VCA              analog::AnalogVca
  -> pan / level / supply trim
  -> voice sum
  -> master volume
  -> master DC blocker            (existing)
  -> limiter                      (existing)
  -> output stage                 analog::OutputStage
       coupling cap -> transformer core saturation -> hiss/hum -> rails (±1)
```

## Per-voice component tolerance

`SamplePlayerVoice` owns an `analog::Tolerance` seeded from a deterministic
per-voice counter (`gNextVoiceSeed`), so voice *n* is always the same physical
"unit" and offline renders stay reproducible.

| Field | Applied to |
|---|---|
| `pitchCents` | playback rate (`readRate` / stretch transpose), with the supply trim |
| `levelPct` | static VCA gain trim, folded into the per-voice output gain |
| `panOffset` | per-channel trim (`1 − pan`, `1 + pan`, clamped 0.5..1.5) |
| `cutoffPct` | VCF cutoff and reconstruction-filter corner |
| `resPct` | VCF resonance |
| `envPct` | amp and filter ADSR times at note-on (clamped 0.85..1.15) |

Spread comes from the existing **Drift** control (`grainDrift`):
`spread = 0.30 + 0.70 × drift`. At 0 the board keeps a 30 % spread, so the
instrument is never mathematically perfect; at 1 it matches a real voice
board's ~±8 cents / ±4 % cutoff / ±5 % gain / ±10 % envelope.

## Velocity-dependent brightness

`analog::OtaFilter recon[2]` is set once per 32-sample control block to
`0.45·fs · (0.25 + 0.75·velocity)`, so a soft hit is darker than a hard one,
and the per-voice cutoff trim makes no two voices equally bright. At full
velocity the corner is at 0.45·fs (effectively a reconstruction filter); at low
velocity it closes to 0.11·fs.

## Exponential VCA instead of linear envelope gain

The ADSR is still the same `juce::ADSR`, but it is no longer multiplied into
the sample inside `generateChunk`. Each control chunk writes the envelope into
`envScratch`, and `renderNextBlock` applies `analog::AnalogVca::apply(sample,
cv, -94 dB)` per channel.

`AnalogVca` is dB-linear: `−60·(1−cv)³ dB`, unity at cv = 1, −60 dB at cv = 0,
plus a small CV-feedthrough "thump" and a finite −94 dB off-isolation floor.
Sustain level therefore sounds unchanged, while decays and releases fall away
faster — the characteristic difference from a linear envelope.

One VCA per channel (not one shared) keeps the CV thump identical on both
sides, so it does not collapse the stereo image.

## Shared power supply

`RomplerAudioProcessor` owns one `analog::PowerSupply` for the whole engine. It
is ticked **once per sample** with the summed voice activity
(`Σ env · 0.26`, clamped), and the resulting rail is pushed to every voice:

```cpp
float demand = 0.0f;
for (auto* v : voiceArray)
    if (v->isVoiceActive()) demand += v->getActivityLevel() * 0.26f;

for (int i = 0; i < buffer.getNumSamples(); ++i)
    psu.tick (demand);

for (auto* v : voiceArray) v->setPowerSupply (psu);
```

The voice applies `psu.pitchCents()` to its playback rate, `psu.cutoffScale()`
to its filters and `psu.gainScale()` to its output. 16 voices at full envelope
pull the rail to ≈ 0.945: about −1.2 cents, −5 % cutoff and −3 % gain. That is
the "dense chords breathe" effect, deliberately subtle.

The supply model is defined per sample; ticking once per block would have
stretched its 4 ms attack by the block length, so the loop above is intentional.

## Master output stage

Two `analog::OutputStage` instances (one per channel, noise generators seeded
differently) run after the limiter:

* coupling capacitor (8 Hz high-pass);
* leakage-inductance HF loss — a one-pole at the stage's 18 kHz corner (the
  shared `OutputStage` publishes `hfZ` but leaves applying it to the caller);
* transformer core saturation — flux integrates the signal, so low frequencies
  drive the core hardest;
* hiss at −104 dBFS and 50 Hz hum at −112 dBFS;
* hard clip at the supply rails (±1).

Drive follows the master volume (`0.12 × volume`, 0..1), so pushing the output
pushes the core. The stage's ±1 clip is the last bound on the signal: nothing
downstream can exceed full scale.

## Real-time safety

The audio callback still allocates, locks and reads no files. The additions are
value types only:

* `analog::Tolerance` is recomputed only when the spread value changes;
* `analog::OtaFilter::set` runs once per 32-sample control block;
  `AnalogVca::gain` and `OutputStage::process` are per sample and branch-light;
* the PSU tick is a `sqrt` + lerp per sample;
* no shared_ptr, no `new`, no logging.

## Verification

`tests/RomplerTests.cpp` gained four blocks (all pass, 72 checks total):

| Check | Result |
|---|---|
| Tolerance deterministic for a seed; different across seeds; spread 0 = matched | pass |
| Tolerance stays inside a plausible component spread over 64 seeds | pass |
| PSU sag under load, pitch/cutoff/gain all fall, rail recovers, deterministic | pass |
| VCA monotonic in CV, unity at 1, −60 dB at 0, exponential at 0.5 | pass |
| Output stage finite and bounded to ±1 over 200 000 hot samples | pass |
| Hiss floor present but below −60 dBFS | pass |

Existing behaviour is unchanged: chromatic/granular pitch, crossfade seam,
one-shot declick, velocity-squared law, filter, LFOs and mod matrix all still
pass. In particular the velocity test still measures a 0.25 amplitude ratio at
half velocity, which confirms the VCA did not break the velocity law.
