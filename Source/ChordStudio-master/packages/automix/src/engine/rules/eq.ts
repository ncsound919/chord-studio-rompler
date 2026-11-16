// Rules 2-3: HPF from measured LF extent, subtractive resonance cuts (+ capped
// profile boosts). Masking lives in analysis/masking.ts (Masking 2.0).
import type { Decision, EqBand, Stage, TrackRole } from "../../plan/schema.js";
import type { TrackFeatures } from "../../analysis/features.js";
import type { StyleProfile } from "../../profiles/types.js";
import { clamp, db, decision, hz, provFor } from "./common.js";

export function hpfCutoff(
  f: TrackFeatures,
  role: TrackRole,
  profile: StyleProfile,
  sampleRate: number,
): number {
  const bounds = profile.hpfBoundsHz[role];
  return Math.min(clamp(0.7 * f.lfExtentHz, bounds.min, bounds.max), sampleRate * 0.45);
}

export function hpfStage(
  f: TrackFeatures,
  role: TrackRole,
  profile: StyleProfile,
  sampleRate: number,
): { stage: Stage; decisions: Decision[] } {
  const cutoff = hpfCutoff(f, role, profile, sampleRate);
  const bounds = profile.hpfBoundsHz[role];
  return {
    stage: {
      type: "filter",
      mode: "highpass",
      freq: hz(cutoff, {
        kind: "measured",
        detail: `0.7 x LF extent ${f.lfExtentHz} Hz clamped to [${bounds.min}, ${bounds.max}]`,
      }),
      slope: 12,
    },
    decisions: [
      decision(
        "hpf",
        `cutoff ${cutoff.toFixed(1)} Hz from LF extent ${f.lfExtentHz} Hz`,
        f.trackId,
      ),
    ],
  };
}

/**
 * Dynamic resonance taming: each detected resonance becomes a narrow dynamic
 * band (Q 2.5) that cuts only when the band envelope exceeds its measured
 * p90 plus a 3 dB crest allowance (the renderer detects block peaks, which
 * sit above RMS). Depth follows the old static mapping (2..4 dB from
 * excess), now as a ceiling rather than a permanent cut — body is preserved
 * when the resonance is not ringing. At most 3 bands per track.
 */
export function dynamicResonanceStages(
  f: TrackFeatures,
  trackId: string,
  sampleRate: number,
): { stages: Stage[]; decisions: Decision[] } {
  const stages: Stage[] = [];
  const decisions: Decision[] = [];
  for (const r of f.resonances.slice(0, 3)) {
    if (r.freq >= sampleRate * 0.45) {
      decisions.push(
        decision("dynamic-resonance", `${r.freq} Hz skipped (above Nyquist at ${sampleRate} Hz)`, trackId),
      );
      continue;
    }
    const range = clamp(2 + ((r.excessDb - 6) / 6) * 2, 2, 4);
    const threshold = r.bandP90Db + 3;
    const conf = clamp(0.6 + (r.excessDb - 6) / 40, 0.6, 0.95);
    stages.push({
      type: "dyneq",
      freq: hz(r.freq, { kind: "measured", detail: `resonance +${r.excessDb.toFixed(1)} dB` }),
      q: { value: 2.5, prov: { kind: "rule", rule: "dynamic resonance Q" } },
      thresholdDb: db(threshold, {
        kind: "measured",
        detail: `band p90 ${r.bandP90Db.toFixed(1)} dBFS + 3 dB crest allowance`,
      }),
      rangeDb: db(range, { kind: "rule", rule: "dynamic resonance depth 2..4 dB, max 3 bands" }),
    });
    decisions.push(
      decision(
        "dynamic-resonance",
        `${r.freq} Hz dynamic cut up to -${range.toFixed(1)} dB above ${threshold.toFixed(1)} dBFS`,
        trackId,
        conf,
        -range,
      ),
    );
  }
  return { stages, decisions };
}

export function vocalBoostBands(
  role: TrackRole,
  profile: StyleProfile,
  trackId: string,
  sampleRate: number,
): { bands: EqBand[]; decisions: Decision[] } {
  if (role !== "leadVocal" && role !== "rapVocal") return { bands: [], decisions: [] };
  const bands: EqBand[] = [];
  const decisions: Decision[] = [];
  for (const b of profile.vocalBoosts) {
    // A boost above Nyquist would alias into an unstable biquad: skip it.
    if (b.freq >= sampleRate * 0.45) {
      decisions.push(decision("presence-boost", `${b.freq} Hz skipped (above Nyquist at ${sampleRate} Hz)`, trackId));
      continue;
    }
    const gain = Math.min(3, b.gainDb);
    bands.push({
      type: "peak",
      // Profiles cite the bands they list ("eq.3k", "eq.top") and the amounts ("eq.amounts").
      freq: hz(b.freq, provFor(profile, [b.freq >= 7000 ? "eq.top" : `eq.${Math.round(b.freq / 1000)}k`, "boost.freq"], { kind: "handtuned" as const, note: "presence/air" })),
      gainDb: db(gain, provFor(profile, ["eq.amounts"], { kind: "rule", rule: "profile-listed bands only, gains capped at +3 dB" })),
      q: { value: b.q, prov: { kind: "handtuned" as const, note: "presence/air Q" } },
    });
    decisions.push(decision("presence-boost", `${b.freq} Hz +${gain} dB`, trackId));
  }
  return { bands, decisions };
}
