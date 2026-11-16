import type { ParamDef } from "../types";
import { toNorm, type ParamSpec } from "../console-ui";

/** Console-kit spec for a host parameter: real range, unit and the host's skew,
 *  so knob travel, readouts and resets match what the DSP does. */
export function specOf(def: ParamDef): ParamSpec {
  const range = def.max - def.min || 1;
  const decimals = range > 100 ? 0 : range > 10 ? 1 : 2;
  return {
    min: def.min,
    max: def.max,
    unit: def.unit as ParamSpec["unit"],
    decimals,
    ...(def.skew !== undefined && def.skew > 0 && def.skew !== 1 ? { skew: def.skew } : {}),
  };
}

/** Normalised position of the host default (falls back to 0 clamped into range). */
export function defaultNorm(def: ParamDef, spec = specOf(def)): number {
  const d = def.default ?? Math.min(def.max, Math.max(def.min, 0));
  return toNorm(d, spec);
}

