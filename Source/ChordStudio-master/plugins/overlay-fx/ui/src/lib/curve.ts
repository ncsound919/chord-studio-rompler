// Biquad magnitude (RBJ) for drawing live EQ curves in the hero display.

export type BandKind =
  | "peak"
  | "lowShelf"
  | "highShelf"
  | "lowPass"
  | "highPass"
  | "notch"
  | "bandPass"
  | "allPass";

export const GAIN_SHAPES: ReadonlySet<BandKind> = new Set(["peak", "lowShelf", "highShelf"]);
// Shapes the DSP builds as a Butterworth cascade (fx/DynamicEq.h
// shapeUsesButterworth): each section gets its own Q, not the user Q.
const BUTTERWORTH_SHAPES: ReadonlySet<BandKind> = new Set(["highPass", "lowPass", "lowShelf", "highShelf"]);

/** Q of section k of an N-section Butterworth cascade (mirrors fx::butterworthQ). */
export function butterworthQ(stages: number, k: number): number {
  const n = Math.max(1, stages);
  return 1 / (2 * Math.sin(((2 * k + 1) * Math.PI) / (4 * n)));
}

export interface Band {
  id: string;
  kind: BandKind;
  freqId: string;
  gainId?: string;
  qId?: string;
  // Bool param id that enables this band (HP -> hpfOn, LP -> lpfOn, EQ bands ->
  // the EQ group's bridge bool). Absent = no on/off toggle available.
  onId?: string;
  freq: number;
  gain: number;
  q: number;
  on: boolean;
  // Cascaded sections (slope = order * 12 dB/oct). Default 1.
  order?: number;
  // Choice param controlling the shape + the current index (for the band list).
  shapeId?: string;
  slopeId?: string;
  shapeIndex?: number;
  // Per-band dynamics.
  dynOnId?: string;
  dynThreshId?: string;
  dynRangeId?: string;
  dynOn?: boolean;
  dynThresh?: number;
  dynRange?: number;
}

// Magnitude (dB) of a single biquad section.
function sectionDb(
  kind: BandKind, freq: number, center: number, gain: number, q: number, sr: number,
): number {
  const w0 = (2 * Math.PI * Math.min(center, sr * 0.49)) / sr;
  const cw = Math.cos(w0);
  const sw = Math.sin(w0);
  const Q = Math.max(0.05, q);
  const alpha = sw / (2 * Q);
  const A = Math.pow(10, gain / 40);
  const sqrtA = Math.sqrt(A);

  let b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

  switch (kind) {
    case "peak":
      b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
      a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
      break;
    case "lowShelf":
      b0 = A * ((A + 1) - (A - 1) * cw + 2 * sqrtA * alpha);
      b1 = 2 * A * ((A - 1) - (A + 1) * cw);
      b2 = A * ((A + 1) - (A - 1) * cw - 2 * sqrtA * alpha);
      a0 = (A + 1) + (A - 1) * cw + 2 * sqrtA * alpha;
      a1 = -2 * ((A - 1) + (A + 1) * cw);
      a2 = (A + 1) + (A - 1) * cw - 2 * sqrtA * alpha;
      break;
    case "highShelf":
      b0 = A * ((A + 1) + (A - 1) * cw + 2 * sqrtA * alpha);
      b1 = -2 * A * ((A - 1) + (A + 1) * cw);
      b2 = A * ((A + 1) + (A - 1) * cw - 2 * sqrtA * alpha);
      a0 = (A + 1) - (A - 1) * cw + 2 * sqrtA * alpha;
      a1 = 2 * ((A - 1) - (A + 1) * cw);
      a2 = (A + 1) - (A - 1) * cw - 2 * sqrtA * alpha;
      break;
    case "lowPass":
      b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0;
      a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
      break;
    case "highPass":
      b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0;
      a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
      break;
    case "notch":
      b0 = 1; b1 = -2 * cw; b2 = 1;
      a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
      break;
    case "bandPass":
      b0 = alpha; b1 = 0; b2 = -alpha;
      a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
      break;
    case "allPass":
      b0 = 1 - alpha; b1 = -2 * cw; b2 = 1 + alpha;
      a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
      break;
  }

  const w = (2 * Math.PI * freq) / sr;
  const z1 = { re: Math.cos(-w), im: Math.sin(-w) };
  const z2 = { re: Math.cos(-2 * w), im: Math.sin(-2 * w) };
  const mul = (c: number, z: { re: number; im: number }) => ({ re: c * z.re, im: c * z.im });
  const num = add(add({ re: b0 / a0, im: 0 }, mul(b1 / a0, z1)), mul(b2 / a0, z2));
  const den = add(add({ re: 1, im: 0 }, mul(a1 / a0, z1)), mul(a2 / a0, z2));
  const mag = Math.hypot(num.re, num.im) / Math.hypot(den.re, den.im);
  return 20 * Math.log10(Math.max(1e-6, mag));
}

export function bandGainDb(band: Band, freq: number, sr = 48000): number {
  if (!band.on) return 0;
  const order = Math.max(1, Math.min(4, band.order ?? 1));
  // Gain shapes are built per-section at gain/order so the plateau is preserved.
  const perGain = GAIN_SHAPES.has(band.kind) ? band.gain / order : 0;
  if (!BUTTERWORTH_SHAPES.has(band.kind)) return sectionDb(band.kind, freq, band.freq, perGain, band.q, sr) * order;
  // Cuts and shelves: sum the real cascade, section k at butterworthQ(order, k),
  // exactly as the DSP builds it (-3 dB at cutoff at every slope).
  let db = 0;
  for (let k = 0; k < order; k++) db += sectionDb(band.kind, freq, band.freq, perGain, butterworthQ(order, k), sr);
  return db;
}

function add(a: { re: number; im: number }, b: { re: number; im: number }) {
  return { re: a.re + b.re, im: a.im + b.im };
}

export function freqToX(freq: number, w: number): number {
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  return ((Math.log10(Math.min(20000, Math.max(20, freq))) - lo) / (hi - lo)) * w;
}

export function xToFreq(x: number, w: number): number {
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  return Math.pow(10, lo + (x / w) * (hi - lo));
}

export function gainToY(gainDb: number, h: number, range = 24): number {
  return h / 2 - (gainDb / range) * (h / 2);
}

export function yToGain(y: number, h: number, range = 24): number {
  return ((h / 2 - y) / (h / 2)) * range;
}
