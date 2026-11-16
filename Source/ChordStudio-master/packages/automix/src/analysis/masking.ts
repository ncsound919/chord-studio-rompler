// Masking 2.0: Bark-scale excitation patterns with asymmetric spreading
// (upward spread exceeds downward, after Schroeder), hierarchical layers,
// Group Impact scaling, and iterative damped negotiation. Deterministic:
// fixed rounds, fixed pair order, no RNG.
//
// The per-pair scores are the auditable equivalent of a masking meter:
// every cut links to the pair, band and overlap that produced it.
import type { BusName, Decision, EqBand, TrackRole } from "../plan/schema.js";
import { masksHigher } from "../profiles/types.js";
import type { StyleProfile } from "../profiles/types.js";
import { clamp, db, decision, hz } from "../engine/rules/common.js";
import type { MaskingScore } from "../plan/schema.js";

/** Zwicker Bark scale. */
export function bark(freqHz: number): number {
  return (
    13 * Math.atan((0.76 * freqHz) / 1000) + 3.5 * Math.atan((freqHz / 7500) ** 2)
  );
}

/**
 * Schroeder spreading function in dB: maskee dz Bark above/below the masker.
 * Asymmetric: +1 Bark above costs ~4.3 dB, -1 Bark below costs ~7.9 dB.
 */
export function spreadingDb(dz: number): number {
  const t = dz + 0.474;
  return 15.81 + 7.5 * t - 17.5 * Math.sqrt(1 + t * t);
}

/**
 * Excitation pattern in dB: each band collects spread energy from every
 * masker band (energiesLinear in linear power, same length as centers).
 */
export function excitationDb(centers: number[], energiesLinear: number[]): number[] {
  const barks = centers.map(bark);
  return centers.map((_, b) => {
    let e = 0;
    for (let m = 0; m < centers.length; m++) {
      const em = Math.max(energiesLinear[m], 1e-18);
      e += em * Math.pow(10, spreadingDb(barks[b] - barks[m]) / 10);
    }
    return 10 * Math.log10(Math.max(e, 1e-18));
  });
}

export interface MaskingInput {
  trackId: string;
  role: TrackRole;
  bus: BusName;
  bandCenters: number[];
  /** Linear-power band energies (post gain-staging measurement). */
  bandEnergies: number[];
  /** Trim applied by gain staging, in dB. */
  trimDb: number;
}

export interface MaskingOptions {
  impact: number;
  /** 0-based round index; cut depths are damped per round. */
  round: number;
  /** Center freqs already cut for each track (no duplicate bands). */
  existing: Map<string, number[]>;
  /** New cuts per track allowed this round. */
  perRoundCap: number;
  /** Total masking bands allowed per track across all rounds. */
  totalCap: number;
}

/** Damping schedule per round: full correction, then halves. */
export const MASK_DAMPING = [1, 0.5, 0.25];
export const MASK_ROUNDS = 3;
/** Cross-bus pairs negotiate at reduced weight (intra-bus first). */
export const CROSS_BUS_FACTOR = 0.5;

export interface MaskingRoundResult {
  perTrack: Map<string, { bands: EqBand[]; decisions: Decision[] }>;
  /** One score per new cut: the masking-meter data. */
  scores: MaskingScore[];
}

/**
 * One masking negotiation round. For each ordered pair (H above L in the
 * hierarchy): where H's excitation exceeds L's band level within 3 dB
 * (overlap > 0) and H is strong there (within 6 dB of its own peak
 * excitation), cut L by min(4.5, overlap+1.5) dB x impact x damping
 * (x 0.5 across buses) at Q 1.4.
 */
export function maskingRound(
  inputs: MaskingInput[],
  profile: StyleProfile,
  opts: MaskingOptions,
): MaskingRoundResult {
  const damping = MASK_DAMPING[Math.min(opts.round, MASK_DAMPING.length - 1)];
  const perTrack = new Map<string, { bands: EqBand[]; decisions: Decision[] }>();
  for (const t of inputs) perTrack.set(t.trackId, { bands: [], decisions: [] });
  const scores: MaskingScore[] = [];
  if (profile.maskImpact <= 0 || opts.impact <= 0) return { perTrack, scores };

  const levelOf = new Map<string, number[]>();
  const exciteOf = new Map<string, number[]>();
  const peakOf = new Map<string, number>();
  for (const t of inputs) {
    const lv = t.bandEnergies.map((e) => 10 * Math.log10(Math.max(e, 1e-18)) + t.trimDb);
    const ex = excitationDb(t.bandCenters, t.bandEnergies).map((v) => v + t.trimDb);
    levelOf.set(t.trackId, lv);
    exciteOf.set(t.trackId, ex);
    peakOf.set(t.trackId, Math.max(...ex));
  }

  const totalSoFar = (id: string) => (opts.existing.get(id) ?? []).length;
  const centers = inputs[0]?.bandCenters ?? [];

  for (const H of inputs) {
    for (const L of inputs) {
      if (H.trackId === L.trackId) continue;
      if (!masksHigher(H.role, L.role)) continue;
      const hEx = exciteOf.get(H.trackId) ?? [];
      const lLv = levelOf.get(L.trackId) ?? [];
      const hPeak = peakOf.get(H.trackId) ?? 0;
      const slot = perTrack.get(L.trackId);
      if (!slot) continue;
      for (let b = 0; b < centers.length; b++) {
        if (centers[b] < 100 || centers[b] > 8000) continue;
        if (slot.bands.length >= opts.perRoundCap) break;
        if (totalSoFar(L.trackId) + slot.bands.length >= opts.totalCap) break;
        if (hPeak - hEx[b] > 6) continue;
        const overlap = 3 - (hEx[b] - lLv[b]);
        if (overlap <= 0) continue;
        const already = (opts.existing.get(L.trackId) ?? []).some(
          (f) => Math.abs(f - centers[b]) < 1,
        );
        if (already || slot.bands.some((x) => Math.abs(x.freq.value - centers[b]) < 1)) continue;
        const crossBus = H.bus !== L.bus;
        const tier = crossBus ? CROSS_BUS_FACTOR : 1;
        const raw = Math.min(4.5, overlap + 1.5) * opts.impact * damping * tier;
        const cut = clamp(-raw, -6, 0);
        if (cut > -0.5) continue;
        const conf = clamp(0.55 + overlap / 10, 0.55, 0.9);
        slot.bands.push({
          type: "peak",
          freq: hz(centers[b], { kind: "measured", detail: `masked by ${H.trackId} (round ${opts.round + 1})` }),
          gainDb: db(cut, {
            kind: "rule",
            rule: `masking: min(4.5, overlap+1.5) dB x impact ${opts.impact} x damping ${damping}, Q 1.4`,
          }),
          q: { value: 1.4, prov: { kind: "rule", rule: "masking Q" } },
        });
        slot.decisions.push(
          decision(
            "masking",
            `${centers[b]} Hz cut ${cut.toFixed(1)} dB (masked by ${H.trackId}${crossBus ? ", cross-bus" : ""}, round ${opts.round + 1})`,
            L.trackId,
            conf,
            cut,
          ),
        );
        scores.push({
          higherTrackId: H.trackId,
          lowerTrackId: L.trackId,
          freq: centers[b],
          overlapDb: overlap,
          cutDb: cut,
          round: opts.round + 1,
          crossBus,
        });
      }
    }
  }
  return { perTrack, scores };
}
