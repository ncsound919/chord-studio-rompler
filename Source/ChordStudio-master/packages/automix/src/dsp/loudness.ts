// BS.1770-4 loudness: K-weighting, 400ms/75%-overlap blocks, gated
// integrated, momentary/short-term, LRA (Tech 3342), 4x polyphase true peak.

import { kWeightStages, processBiquad } from "./biquad.js";

export interface LoudnessResult {
  integrated: number;
  /** -70 LUFS absolute gate + -10 LU relative gate, per 1770-4. */
  gatedBlockCount: number;
  momentaryMax: number;
  shortTermMax: number;
}

const BLOCK_SEC = 0.4;
const HOP_SEC = 0.1;
const ABS_GATE = -70;
const REL_GATE_LU = 10;

function channelWeight(index: number, channelCount: number): number {
  // 1770-4 Table 2: stereo L/R = 1.0. Surround weights only apply to 5.1
  // layouts, which this engine never produces; treat extra channels as 1.0.
  void index;
  void channelCount;
  return 1.0;
}

function kFilter(channel: ArrayLike<number>, fs: number): Float64Array {
  const [pre, rlb] = kWeightStages(fs);
  const tmp = processBiquad(channel, pre);
  return processBiquad(tmp, rlb, new Float64Array(tmp.length));
}

function blockEnergies(
  filtered: Float64Array[],
  weights: number[],
  fs: number,
): number[] {
  const blockLen = Math.max(1, Math.round(BLOCK_SEC * fs));
  const hopLen = Math.max(1, Math.round(HOP_SEC * fs));
  const n = filtered[0].length;
  const energies: number[] = [];
  for (let start = 0; start + blockLen <= n; start += hopLen) {
    let e = 0;
    for (let c = 0; c < filtered.length; c++) {
      const ch = filtered[c];
      let sum = 0;
      for (let i = start; i < start + blockLen; i++) sum += ch[i] * ch[i];
      e += weights[c] * (sum / blockLen);
    }
    energies.push(e);
  }
  return energies;
}

function energyToLufs(e: number): number {
  return -0.691 + 10 * Math.log10(Math.max(e, 1e-12));
}

/** Full loudness picture from a SINGLE K-filtered pass. */
export interface LoudnessAnalysis {
  integrated: number;
  gatedBlockCount: number;
  momentaryMax: number;
  shortTermMax: number;
  /** 3 s sliding series in LUFS (for LRA). */
  shortTerm: number[];
  lra: number;
}

const EMPTY_ANALYSIS: LoudnessAnalysis = {
  integrated: -70,
  gatedBlockCount: 0,
  momentaryMax: -70,
  shortTermMax: -70,
  shortTerm: [],
  lra: 0,
};

export function analyzeLoudness(
  channels: ArrayLike<number>[],
  sampleRate: number,
): LoudnessAnalysis {
  const ch = channels.map((c) => kFilter(c, sampleRate));
  const weights = ch.map((_, i) => channelWeight(i, ch.length));
  const energies = blockEnergies(ch, weights, sampleRate);
  if (energies.length === 0) return { ...EMPTY_ANALYSIS };
  const lufs = energies.map(energyToLufs);
  const momentaryMax = Math.max(...lufs);
  // Short-term (3s) series + max from the same blocks.
  const stLen = Math.round(3 / HOP_SEC);
  const shortTerm: number[] =
    energies.length < stLen
      ? energies.map(energyToLufs)
      : energies
        .slice(0, energies.length - stLen + 1)
        .map((_, i) => energyToLufs(energies.slice(i, i + stLen).reduce((a, b) => a + b, 0) / stLen));
  const shortTermMax = shortTerm.length > 0 ? Math.max(...shortTerm, -70) : -70;
  // Absolute gate, then relative gate at (ungated - 10 LU).
  const absKept = energies.filter((_, i) => lufs[i] >= ABS_GATE);
  if (absKept.length === 0) return { ...EMPTY_ANALYSIS, momentaryMax, shortTermMax, shortTerm };
  const ungated = absKept.reduce((a, b) => a + b, 0) / absKept.length;
  const relThreshold = energyToLufs(ungated) - REL_GATE_LU;
  const gated = energies.filter((_, i) => lufs[i] >= ABS_GATE && lufs[i] >= relThreshold);
  if (gated.length === 0) return { ...EMPTY_ANALYSIS, momentaryMax, shortTermMax, shortTerm };
  const integrated = energyToLufs(gated.reduce((a, b) => a + b, 0) / gated.length);
  // LRA per Tech 3342 over the same series.
  const kept = shortTerm.filter((v) => v >= ABS_GATE && v >= integrated - 20).sort((a, b) => a - b);
  let lra = 0;
  if (kept.length >= 2) {
    const p10 = kept[Math.min(kept.length - 1, Math.floor(0.1 * (kept.length - 1)))];
    const p95 = kept[Math.min(kept.length - 1, Math.floor(0.95 * (kept.length - 1)))];
    lra = Math.max(0, p95 - p10);
  }
  return {
    integrated,
    gatedBlockCount: gated.length,
    momentaryMax,
    shortTermMax,
    shortTerm,
    lra,
  };
}

export function measureLoudness(
  channels: ArrayLike<number>[],
  sampleRate: number,
): LoudnessResult {
  const a = analyzeLoudness(channels, sampleRate);
  return {
    integrated: a.integrated,
    gatedBlockCount: a.gatedBlockCount,
    momentaryMax: a.momentaryMax,
    shortTermMax: a.shortTermMax,
  };
}

/** Short-term (3s) series used for LRA. Returns LUFS values. */
export function shortTermSeries(
  channels: ArrayLike<number>[],
  sampleRate: number,
): number[] {
  return analyzeLoudness(channels, sampleRate).shortTerm;
}

/** LRA per EBU Tech 3342: P95 - P10 of short-term values above abs+rel gates. */
export function loudnessRange(
  channels: ArrayLike<number>[],
  sampleRate: number,
  integrated?: number,
): number {
  const a = analyzeLoudness(channels, sampleRate);
  if (integrated === undefined) return a.lra;
  const kept = a.shortTerm.filter((v) => v >= ABS_GATE && v >= integrated - 20).sort((x, y) => x - y);
  if (kept.length < 2) return 0;
  const p10 = kept[Math.min(kept.length - 1, Math.floor(0.1 * (kept.length - 1)))];
  const p95 = kept[Math.min(kept.length - 1, Math.floor(0.95 * (kept.length - 1)))];
  return Math.max(0, p95 - p10);
}

// --- True peak (4x polyphase, windowed-sinc, 12 taps/phase) -----------------

const TP_PHASES = 4;
const TP_TAPS_PER_PHASE = 12;
const TP_LEN = TP_PHASES * TP_TAPS_PER_PHASE;

function truePeakKernel(): Float64Array {
  // Lowpass at original Nyquist (0.125 cycles/up-sampled-sample).
  // Each polyphase branch gets unity DC gain so constants interpolate exactly.
  const h = new Float64Array(TP_LEN);
  const fc = 0.125;
  const m = (TP_LEN - 1) / 2;
  for (let n = 0; n < TP_LEN; n++) {
    const x = n - m;
    const sinc = x === 0 ? 1 : Math.sin(2 * Math.PI * fc * x) / (Math.PI * x);
    // Hann window.
    const w = 0.5 * (1 - Math.cos((2 * Math.PI * n) / (TP_LEN - 1)));
    h[n] = sinc * w;
  }
  for (let p = 0; p < TP_PHASES; p++) {
    let dc = 0;
    for (let n = p; n < TP_LEN; n += TP_PHASES) dc += h[n];
    const k = 1 / dc;
    for (let n = p; n < TP_LEN; n += TP_PHASES) h[n] *= k;
  }
  return h;
}

let cachedKernel: Float64Array | null = null;

export function truePeak(channels: ArrayLike<number>[]): number {
  if (cachedKernel === null) cachedKernel = truePeakKernel();
  const h = cachedKernel;
  let peak = 0;
  for (const ch of channels) {
    const n = ch.length;
    for (let phase = 0; phase < TP_PHASES; phase++) {
      for (let i = 0; i < n + TP_TAPS_PER_PHASE; i++) {
        let acc = 0;
        for (let t = 0; t < TP_TAPS_PER_PHASE; t++) {
          const idx = i - t;
          const x = idx >= 0 && idx < n ? ch[idx] : 0;
          acc += x * h[phase + t * TP_PHASES];
        }
        const a = Math.abs(acc);
        if (a > peak) peak = a;
      }
    }
  }
  return peak;
}

export function truePeakDbtp(channels: ArrayLike<number>[]): number {
  const p = truePeak(channels);
  return 20 * Math.log10(Math.max(p, 1e-12));
}
