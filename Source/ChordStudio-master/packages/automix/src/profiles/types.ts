// Style profile schema: technique traits as data, every key value carrying
// a provenance tag. Nothing is labelled as an engineer's setting unless a
// source says so — see `sources` + `provenance`.
//
// Profiles are named by FUNCTION, never after a person: a preset presented as a
// named engineer's sound is a false-endorsement / right-of-publicity exposure.
// See `PROFILE_ALIASES` in ./index.ts for the retired person-derived ids.
import type { BusName, Provenance, SourceId, TrackRole } from "../plan/schema.js";

export type CompCharacter = "clean" | "fet" | "opto" | "vca" | "vari-mu";

export interface CompSpec {
  character: CompCharacter;
  ratio: number;
  targetGrDb: number;
  attackMs: number;
  /** Tempo-synced release note value, e.g. "1/32", "1/16" or "1/8". */
  releaseNote: "1/32" | "1/16" | "1/8";
  kneeDb: number;
  mix: number;
}

export interface StyleProfile {
  id: string;
  name: string;
  description: string;
  /** Bibliography: source id -> citation. */
  sources: Record<SourceId, string>;
  /** Relative level vs lead vocal in LU. */
  roleLevelLu: Record<TrackRole, number>;
  hpfBoundsHz: Record<TrackRole, { min: number; max: number }>;
  /** Presence/air boosts allowed (capped at +3 dB by the rule). */
  vocalBoosts: { freq: number; gainDb: number; q: number }[];
  compByRole: Partial<Record<TrackRole, CompSpec>>;
  defaultComp: CompSpec;
  /** Second post-comp de-esser on vocals (the "rap-vocal-chain" trait). */
  secondDeesser: boolean;
  deessRangeDb: number;
  /** Duck depth range for 808/bass keyed from kick. */
  duckDepthDb: number;
  /** Delay send time in beats (0 = none). HPF on the return. */
  delayBeats: number;
  delayReturnHpfHz: number;
  /** Reverb pre-delay note; per-role decay/pre-delay overrides. */
  verbPredelayNote: "1/16" | "1/32";
  verbReturnHpfHz: number;
  verbReturnLpfHz: number;
  rapGetsReverb: boolean;
  eightOhEightDry: boolean;
  snareVerbDecayMs: number;
  snareVerbPredelayMs: number;
  drumParallelMix: number;
  busComp: null | { thresholdDb: number; ratio: number; attackMs: number; releaseMs: number };
  premasterLufs: number;
  /**
   * Group Impact: global scaling on masking cut depths, 0..1.5.
   * 0 disables cross-track masking cuts; 1 is the calibrated default.
   */
  maskImpact: number;
  /** Provenance for every key value above, keyed by dotted path. */
  provenance: Record<string, Provenance>;
}

const ALL_ROLES: TrackRole[] = [
  "leadVocal", "rapVocal", "bgVocal", "adlib", "kick", "snare", "hats",
  "perc", "808", "bass", "keys", "pad", "sample", "guitar", "fx", "other",
];

export function levels(
  overrides: Partial<Record<TrackRole, number>>,
  prov: Provenance,
): { values: Record<TrackRole, number>; prov: Record<TrackRole, Provenance> } {
  const base: Record<TrackRole, number> = {
    leadVocal: 0, rapVocal: 0, bgVocal: -7, adlib: -6, kick: -1, snare: -3,
    hats: -12, perc: -11, "808": -2, bass: -4, keys: -6, pad: -6,
    sample: -6, guitar: -6, fx: -12, other: -6,
  };
  const values = { ...base, ...overrides };
  const out = {} as Record<TrackRole, Provenance>;
  for (const r of ALL_ROLES) out[r] = prov;
  return { values, prov: out };
}

export const DEFAULT_HPF: Record<TrackRole, { min: number; max: number }> = {
  leadVocal: { min: 60, max: 120 },
  rapVocal: { min: 60, max: 120 },
  bgVocal: { min: 80, max: 200 },
  adlib: { min: 80, max: 200 },
  kick: { min: 25, max: 50 },
  snare: { min: 60, max: 120 },
  hats: { min: 300, max: 800 },
  perc: { min: 80, max: 250 },
  "808": { min: 25, max: 45 },
  bass: { min: 25, max: 60 },
  keys: { min: 40, max: 120 },
  pad: { min: 40, max: 120 },
  sample: { min: 30, max: 150 },
  guitar: { min: 60, max: 150 },
  fx: { min: 40, max: 300 },
  other: { min: 30, max: 150 },
};

export function roleBus(role: TrackRole): BusName {
  switch (role) {
    case "kick":
    case "snare":
    case "hats":
    case "perc":
      return "drums";
    case "808":
    case "bass":
    case "keys":
    case "pad":
    case "sample":
    case "guitar":
    case "other":
      return "music";
    case "leadVocal":
    case "rapVocal":
    case "bgVocal":
    case "adlib":
      return "vocals";
    case "fx":
      return "fx";
  }
}

/** Masking hierarchy layers (sonible-style L1/L2/L3): the higher layer is
 * never cut for a lower one. Intra-layer order falls back to MASK_PRIORITY. */
export type MaskLayer = "lead" | "support" | "background";

export const ROLE_LAYER: Record<TrackRole, MaskLayer> = {
  leadVocal: "lead",
  rapVocal: "lead",
  kick: "lead",
  "808": "lead",
  bass: "lead",
  snare: "lead",
  bgVocal: "support",
  adlib: "support",
  keys: "support",
  sample: "support",
  pad: "support",
  guitar: "support",
  hats: "background",
  perc: "background",
  fx: "background",
  other: "background",
};

const LAYER_RANK: Record<MaskLayer, number> = { lead: 0, support: 1, background: 2 };

export function layerRank(role: TrackRole): number {
  return LAYER_RANK[ROLE_LAYER[role]];
}

/** Masking priority, highest first (cut the lower-priority track). */
export const MASK_PRIORITY: TrackRole[] = [
  "leadVocal", "rapVocal", "kick", "808", "bass", "snare",
  "bgVocal", "adlib", "keys", "sample", "pad", "guitar",
  "hats", "perc", "fx", "other",
];

/**
 * Pairwise masking order: H masks L iff H is in a higher layer, or in the
 * same layer but earlier in MASK_PRIORITY. Leads never take cuts for anyone.
 */
export function masksHigher(h: TrackRole, l: TrackRole): boolean {
  const lh = layerRank(h);
  const ll = layerRank(l);
  if (lh !== ll) return lh < ll;
  return MASK_PRIORITY.indexOf(h) < MASK_PRIORITY.indexOf(l);
}
