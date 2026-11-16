import type { ParamDef } from "../types";
import { GAIN_SHAPES, freqToX, gainToY, xToFreq, yToGain, type Band, type BandKind } from "./curve";
import { paramValue } from "./params";

export { paramByRegex as by } from "./params";
export const T = paramValue;

export const BAND_LABEL: Record<string, string> = { hpf: "HP", low: "L", lm: "LM", hm: "HM", high: "H", lpf: "LP" };

const GAIN_LIMIT = 18;

// Shape-choice index -> band kind. Mirrors the native EqShape ordering.
const SHAPE_KINDS: BandKind[] = ["peak", "lowShelf", "highShelf", "notch", "bandPass", "allPass"];

function shapeKind(params: ParamDef[], id: string | undefined, fallback: BandKind): BandKind {
  if (!id) return fallback;
  const idx = Math.round(T(params, id, -1));
  return idx >= 0 && idx < SHAPE_KINDS.length ? SHAPE_KINDS[idx] : fallback;
}

// Param ids are only wired into a band when they actually exist in the current
// plugin's param list, so a host that has not shipped `lpf*` / `hpfOn` yet
// simply renders no band or no on/off toggle for it.
function maybeId(params: ParamDef[], id: string): string | undefined {
  return params.some((p) => p.id === id) ? id : undefined;
}

function orderOf(params: ParamDef[], slopeId: string | undefined): number {
  if (!slopeId) return 1;
  return 1 + Math.max(0, Math.min(3, Math.round(T(params, slopeId, 0))));
}

function dynamicFields(params: ParamDef[], prefix: string) {
  const on = maybeId(params, `${prefix}DynOn`);
  return {
    dynOnId: on,
    dynThreshId: maybeId(params, `${prefix}DynThresh`),
    dynRangeId: maybeId(params, `${prefix}DynRange`),
    dynOn: on ? T(params, on) > 0.5 : undefined,
    dynThresh: T(params, `${prefix}DynThresh`, -20),
    dynRange: T(params, `${prefix}DynRange`, 0),
  };
}

export function channelStripBands(params: ParamDef[]): Band[] {
  const on = T(params, "eqOn") > 0.5;
  const eqOnId = maybeId(params, "eqOn");
  const bands: Band[] = [
    {
      id: "hpf", kind: "highPass", freqId: "hpfFreq", onId: maybeId(params, "hpfOn"),
      // The DSP runs HP/LP from hpfOn/lpfOn alone; eqOn doesn't gate them.
      freq: T(params, "hpfFreq", 80), gain: 0, q: 0.707, on: T(params, "hpfOn") > 0.5,
      order: orderOf(params, maybeId(params, "hpfSlope")), slopeId: maybeId(params, "hpfSlope"),
    },
    {
      id: "low", kind: shapeKind(params, maybeId(params, "lowShape"), "lowShelf"),
      freqId: "lowFreq", gainId: "lowGain", onId: eqOnId,
      freq: T(params, "lowFreq", 120), gain: T(params, "lowGain"), q: 0.707, on,
      order: orderOf(params, maybeId(params, "lowSlope")), slopeId: maybeId(params, "lowSlope"),
      shapeId: maybeId(params, "lowShape"), shapeIndex: Math.round(T(params, "lowShape", 1)),
      ...dynamicFields(params, "low"),
    },
    {
      id: "lm", kind: shapeKind(params, maybeId(params, "lmfShape"), "peak"),
      freqId: "lmfFreq", gainId: "lmfGain", qId: "lmfQ", onId: eqOnId,
      freq: T(params, "lmfFreq", 700), gain: T(params, "lmfGain"), q: T(params, "lmfQ", 1), on,
      order: orderOf(params, maybeId(params, "lmfSlope")), slopeId: maybeId(params, "lmfSlope"),
      shapeId: maybeId(params, "lmfShape"), shapeIndex: Math.round(T(params, "lmfShape", 0)),
      ...dynamicFields(params, "lmf"),
    },
    {
      id: "hm", kind: shapeKind(params, maybeId(params, "hmfShape"), "peak"),
      freqId: "hmfFreq", gainId: "hmfGain", qId: "hmfQ", onId: eqOnId,
      freq: T(params, "hmfFreq", 3000), gain: T(params, "hmfGain"), q: T(params, "hmfQ", 1), on,
      order: orderOf(params, maybeId(params, "hmfSlope")), slopeId: maybeId(params, "hmfSlope"),
      shapeId: maybeId(params, "hmfShape"), shapeIndex: Math.round(T(params, "hmfShape", 0)),
      ...dynamicFields(params, "hmf"),
    },
    {
      id: "high", kind: shapeKind(params, maybeId(params, "highShape"), "highShelf"),
      freqId: "highFreq", gainId: "highGain", onId: eqOnId,
      freq: T(params, "highFreq", 10000), gain: T(params, "highGain"), q: 0.707, on,
      order: orderOf(params, maybeId(params, "highSlope")), slopeId: maybeId(params, "highSlope"),
      shapeId: maybeId(params, "highShape"), shapeIndex: Math.round(T(params, "highShape", 2)),
      ...dynamicFields(params, "high"),
    },
  ];
  // LP only exists once the DSP stream ships `lpfFreq`. Defensive so the UI
  // works against hosts that have not been updated yet.
  if (maybeId(params, "lpfFreq")) {
    bands.push({
      id: "lpf", kind: "lowPass", freqId: "lpfFreq", onId: maybeId(params, "lpfOn"),
      freq: T(params, "lpfFreq", 12000), gain: 0, q: 0.707,
      on: T(params, "lpfOn", 1) > 0.5,
      order: orderOf(params, maybeId(params, "lpfSlope")), slopeId: maybeId(params, "lpfSlope"),
    });
  }
  return bands.map(gainPolicy);
}

/** Notch / band-pass / all-pass ignore gain in the DSP: draw them at 0 dB and
 *  don't expose a gain param, so a drag can't write a value that does nothing. */
function gainPolicy(b: Band): Band {
  return GAIN_SHAPES.has(b.kind) || b.kind === "highPass" || b.kind === "lowPass"
    ? b
    : { ...b, gain: 0, gainId: undefined };
}

export function masterBands(params: ParamDef[]): Band[] {
  const on = T(params, "eqOn") > 0.5;
  const eqOnId = maybeId(params, "eqOn");
  return [
    { id: "low", kind: "lowShelf", freqId: "eqLowF", gainId: "eqLowG", onId: eqOnId, freq: T(params, "eqLowF", 80), gain: T(params, "eqLowG"), q: 0.707, on },
    { id: "lm", kind: "peak", freqId: "eqLMF", gainId: "eqLMG", onId: eqOnId, freq: T(params, "eqLMF", 300), gain: T(params, "eqLMG"), q: 1.0, on },
    { id: "hm", kind: "peak", freqId: "eqHMF", gainId: "eqHMG", onId: eqOnId, freq: T(params, "eqHMF", 4000), gain: T(params, "eqHMG"), q: 1.0, on },
    { id: "high", kind: "highShelf", freqId: "eqHighF", gainId: "eqHighG", onId: eqOnId, freq: T(params, "eqHighF", 10000), gain: T(params, "eqHighG"), q: 0.707, on },
  ];
}

export interface NearestBand {
  best: Band | null;
  d: number;
}

export function nearestBand(
  bands: Band[], px: number, py: number, w: number, h: number, range: number,
): NearestBand {
  let best: Band | null = null;
  let d = Infinity;
  for (const b of bands) {
    const dist = Math.hypot(freqToX(b.freq, w) - px, gainToY(b.gain, h, range) - py);
    if (dist < d) {
      d = dist;
      best = b;
    }
  }
  return { best, d };
}

export interface GrabbedBand {
  band: Band;
  freq: number;
  gain: number;
}

export function grabBand(
  bands: Band[], px: number, py: number, w: number, h: number, range: number,
): GrabbedBand | null {
  const freq = Math.round(xToFreq(px, w));
  let best: Band | null = null;
  let d = Infinity;
  for (const b of bands) {
    const dist = Math.abs(Math.log(freqToX(b.freq, w) + 1) - Math.log(px + 1));
    if (dist < d) {
      d = dist;
      best = b;
    }
  }
  if (!best) return null;
  const gain = Math.max(-GAIN_LIMIT, Math.min(GAIN_LIMIT, yToGain(py, h, range)));
  return { band: best, freq, gain };
}
