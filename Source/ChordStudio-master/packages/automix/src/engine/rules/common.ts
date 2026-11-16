// Shared rule helpers: tempo math, provenance lookup, param constructors.
import type { Decision, Param, Provenance } from "../../plan/schema.js";
import type { StyleProfile } from "../../profiles/types.js";

export const NORMALIZE_LUFS = -23;

/**
 * The profile's citation for a parameter. `keys` run most specific first
 * ("comp.leadVocal.ratio", "comp.leadVocal", "comp.ratio", "comp.*"); the first
 * one the profile defines wins, else `fallback` (honestly hand-tuned).
 * Keys must be the ones profiles actually write: a lookup on a key no profile
 * defines silently labels a cited value hand-tuned.
 */
export function provFor(profile: StyleProfile, keys: string | string[], fallback: Provenance): Provenance {
  for (const k of Array.isArray(keys) ? keys : [keys]) {
    const hit = profile.provenance[k];
    if (hit) return hit;
  }
  return fallback;
}

/** Candidate keys for compressor parameter `param` on `role`. */
export function compKeys(role: string, ...params: string[]): string[] {
  return [...params.map((p) => `comp.${role}.${p}`), `comp.${role}`, ...params.map((p) => `comp.${p}`), "comp.*"];
}

export function db(
  value: number,
  prov: Provenance,
  unit = "dB",
): Param {
  return { value, unit, prov };
}

export function hz(value: number, prov: Provenance): Param {
  return { value, unit: "Hz", prov };
}

export function ms(value: number, prov: Provenance): Param {
  return { value, unit: "ms", prov };
}

/** 1/32 note = 0.125 beats, 1/16 = 0.25, 1/8 = 0.5. */
export function noteToMs(note: "1/32" | "1/16" | "1/8", bpm: number): number {
  const beats = note === "1/32" ? 0.125 : note === "1/16" ? 0.25 : 0.5;
  return (beats * 60 * 1000) / bpm;
}

export function beatsToSec(beats: number, bpm: number): number {
  return (beats * 60) / bpm;
}

export function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

/** Default confidence per rule; sites with real evidence pass their own. */
const RULE_CONFIDENCE: Record<string, number> = {
  normalize: 1,
  classify: 0.8,
  hpf: 0.85,
  "dynamic-resonance": 0.75,
  "presence-boost": 0.7,
  masking: 0.75,
  "de-ess": 0.8,
  compression: 0.8,
  sidechain: 0.7,
  sends: 0.75,
  buses: 0.8,
  master: 0.85,
  levels: 0.9,
  automation: 0.7,
};

export function decision(
  rule: string,
  detail: string,
  trackId?: string,
  confidence?: number,
  deltaDb?: number,
): Decision {
  const conf = clamp(confidence ?? RULE_CONFIDENCE[rule] ?? 0.7, 0, 1);
  const d: Decision = trackId === undefined ? { rule, detail, confidence: conf } : { rule, trackId, detail, confidence: conf };
  if (deltaDb !== undefined) d.deltaDb = deltaDb;
  return d;
}
