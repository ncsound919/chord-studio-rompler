// Adapter between the native plugin state (WebEditorBase -> PluginState) and the
// Console B panels (schema keys + normalised 0..1 store).
//
// Rules this file exists to enforce:
//  - Ranges, skews, choices and defaults come from the host ParamDef, never from
//    the panel's own guesses (a wrong skew puts readouts, resets and travel in
//    the wrong place and can write wrong values back to the host).
//  - A panel key with no entry in `panelMap` (or whose param id is unknown) is
//    not bound, so the panel hides it: no placebo controls.
//  - Writes go to the host in REAL units, exactly like the generic UI does.
import type { ParamDef, PluginState, VizState } from "../types";
import type { Gesture } from "../console-ui/Knob";
import { clamp01, type ParamSpec, type Unit } from "../console-ui/param";
import { createStateStore, type StateStore } from "../console-ui/store";
import type { CtlDef } from "../console-ui/panels/controls";

const UNITS: ReadonlySet<string> = new Set(["Hz", "dB", "dBTP", "ms", "%", "st", "ct", "ratio", "pan", "x", "rate", "deg", "bpm", "s", "note"]);

/** Host value -> normalised 0..1, with the host's own skew. */
export function hostNorm(p: ParamDef, value: number): number {
  if (p.type === "bool") return value >= 0.5 ? 1 : 0;
  if (p.type === "choice") {
    const n = p.choices?.length ?? 0;
    return n < 2 ? 0 : clamp01(value / (n - 1));
  }
  const span = p.max - p.min;
  if (span === 0) return 0;
  const lin = clamp01((value - p.min) / span);
  return p.skew && p.skew > 0 && p.skew !== 1 ? Math.pow(lin, p.skew) : lin;
}

/** Normalised 0..1 -> host value (the inverse of hostNorm). */
export function hostValue(p: ParamDef, norm: number): number {
  const v = clamp01(norm);
  if (p.type === "bool") return v >= 0.5 ? 1 : 0;
  if (p.type === "choice") {
    const n = p.choices?.length ?? 0;
    return n < 2 ? 0 : Math.round(v * (n - 1));
  }
  const lin = p.skew && p.skew > 0 && p.skew !== 1 ? (v > 0 ? Math.exp(Math.log(v) / p.skew) : 0) : v;
  return p.min + (p.max - p.min) * lin;
}

/** Display spec for a host param. Unit-less 0..1 floats read as percent. */
export function specOf(p: ParamDef): ParamSpec | undefined {
  if (p.type === "bool") return undefined;
  if (p.type === "choice") return { options: p.choices ?? [] };
  const skew = p.skew && p.skew > 0 && p.skew !== 1 ? p.skew : undefined;
  const unit = p.unit ?? "";
  // curve:"lin" is explicit so a panel's own log curve can never leak through when
  // the host range is linear.
  if (!unit && p.min === 0 && p.max === 1) return { min: 0, max: 100, unit: "%", skew, curve: "lin" };
  return { min: p.min, max: p.max, skew, curve: "lin", unit: UNITS.has(unit) ? (unit as Unit) : undefined };
}

/** Per-key host truth for mergeSchema: real range/options and the host default. */
export function specsFor(state: PluginState): Record<string, Partial<CtlDef>> {
  const byId = new Map(state.params.map((p) => [p.id, p]));
  const out: Record<string, Partial<CtlDef>> = {};
  for (const [key, id] of Object.entries(state.panelMap ?? {})) {
    const p = byId.get(id);
    if (!p) continue;
    out[key] = { def: hostNorm(p, p.default ?? p.value), spec: specOf(p) };
  }
  return out;
}

export interface NativeSource {
  byId: ReadonlyMap<string, ParamDef>;
  actions: readonly string[];
  onChange: (id: string, value: number) => void;
  gesture: (id: string, phase: Gesture) => void;
  runAction: (name: string) => void;
}

export function createNativeStore(): StateStore<NativeSource> {
  return createStateStore<NativeSource>({
    read: (src, id) => {
      const p = src.byId.get(id);
      return p ? hostNorm(p, p.value) : undefined;
    },
    write: (id, norm, src) => {
      const p = src.byId.get(id);
      if (p) src.onChange(id, hostValue(p, norm));
    },
    gesture: (id, phase, src) => src.gesture(id, phase),
    actions: (src) => src.actions,
    action: (name, src) => src.runAction(name),
  });
}

/** Spectrum for Console B displays: the host sends linear FFT bins in dB
 *  (0..Nyquist); eqRenderer expects log-spaced 20 Hz..20 kHz values in 0..1.
 *  No bins = zeros (honest silence), never undefined, because the renderer
 *  animates a synthetic preview when a frame has no spectrum. */
export const PANEL_SPECTRUM_POINTS = 84;
export function panelSpectrum(db: readonly number[] | undefined, nyquist = 24000, points = PANEL_SPECTRUM_POINTS, floorDb = -90): Float32Array {
  const out = new Float32Array(points);
  if (!db || db.length === 0) return out;
  const binOf = (hz: number) => Math.min(db.length - 1, Math.max(0, Math.floor((hz / nyquist) * db.length)));
  for (let i = 0; i < points; i++) {
    // Each display point covers [f_i, f_i+1): take the loudest bin in it so a
    // narrow tone can't fall between sample points and vanish.
    const a = binOf(20 * Math.pow(1000, i / points)), b = Math.max(a, binOf(20 * Math.pow(1000, (i + 1) / points)) - 1);
    let v = -Infinity;
    for (let k = a; k <= b; k++) if (Number.isFinite(db[k]) && db[k] > v) v = db[k];
    out[i] = Number.isFinite(v) ? Math.max(0, Math.min(1, (v - floorDb) / -floorDb)) : 0;
  }
  return out;
}

/** Everything a Console B display may read from the host in one frame. Keys
 *  a display doesn't use are ignored by it. */
export interface PanelFrame {
  spectrum: Float32Array;
  left?: { ms: number; level: number }[];
  right?: { ms: number; level: number }[];
  duck?: number;
  // Modulator shapers (see types.ts VizState).
  shaperPhase?: number[];
  shaperValue?: number[];
  shaperLevel?: number[];
  shaperLevelBins?: number;
  // Master (see types.ts VizState).
  lufs?: VizState["lufs"];
  truePeakDb?: number;
  meters?: VizState["meters"];
  dynGr?: number[];
  deqGain?: number[];
  correlation?: number;
  scopeL?: number[];
  scopeR?: number[];
  tonal?: number[];
  compareMatchDb?: number;
  latency?: number;
}
const pairs = (flat: readonly number[] | undefined) => {
  if (!flat) return undefined;
  const out: { ms: number; level: number }[] = [];
  for (let i = 0; i + 1 < flat.length; i += 2) out.push({ ms: flat[i], level: flat[i + 1] });
  return out;
};
export function panelFrame(viz: VizState | undefined): PanelFrame {
  return {
    spectrum: panelSpectrum(viz?.spectrum, viz?.nyquist),
    left: pairs(viz?.echoL),
    right: pairs(viz?.echoR),
    duck: viz?.duckGain,
    shaperPhase: viz?.shaperPhase,
    shaperValue: viz?.shaperValue,
    shaperLevel: viz?.shaperLevel,
    shaperLevelBins: viz?.shaperLevelBins,
    lufs: viz?.lufs,
    truePeakDb: viz?.truePeakDb,
    meters: viz?.meters,
    dynGr: viz?.dynGr,
    deqGain: viz?.deqGain,
    correlation: viz?.correlation,
    scopeL: viz?.scopeL,
    scopeR: viz?.scopeR,
    tonal: viz?.tonal,
    compareMatchDb: viz?.compareMatchDb,
    latency: viz?.latency,
  };
}

/** Actions a panel can run through the file chooser the host already has
 *  (`loadSample`), when the plugin reports a loadable sample (`sampleName`). */
export const FILE_ACTIONS = ["loadNoise", "loadIr"] as const;
export function panelActionsFor(state: PluginState): string[] {
  const native = state.panelActions ?? [];
  return state.sampleName !== undefined ? [...native, ...FILE_ACTIONS.filter((a) => !native.includes(a))] : [...native];
}
