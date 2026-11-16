// Digital twins of the Overlay FX DSP the automix drives, ported line-for-line
// from plugins/overlay-fx/libs/fx_core/include/fx/{Compressor,DynamicEq,Biquad}.h
// (Overlay FX 0.1.0). Purpose: translate plan thresholds into thresholds that
// produce the SAME gain reduction in the real plugin, whose detectors differ
// from the reference renderer (per-sample peak vs 256-sample block peak, type
// scalings on ratio/knee/attack/release, RMS detector for opto/vari-mu).
//
// Only the gain computer is ported (what threshold calibration needs). If the
// C++ changes, `overlay.test.ts` pins the constants this file mirrors.

export type OverlayCompType = "vca" | "fet" | "opto" | "varimu";

export interface OverlayCompParams {
  thresholdDb: number;
  ratio: number;
  attackMs: number;
  releaseMs: number;
  kneeDb: number;
  sidechainHpfHz: number;
  type: OverlayCompType;
  holdMs: number;
  rangeDb: number;
  autoRelease: boolean;
}

// fx::Compressor private scalings — keep in sync with Compressor.h.
export const ATTACK_SCALE: Record<OverlayCompType, number> = { vca: 1, fet: 0.5, opto: 2.5, varimu: 3 };
export const RELEASE_SCALE: Record<OverlayCompType, number> = { vca: 1, fet: 0.7, opto: 3, varimu: 4 };
export const KNEE_SCALE: Record<OverlayCompType, number> = { vca: 1, fet: 0.12, opto: 1.6, varimu: 1.3 };
export const RATIO_SCALE: Record<OverlayCompType, number> = { vca: 1, fet: 1.5, opto: 1, varimu: 1 };

/**
 * Per-sample gain-reduction trajectory (dB, >= 0) of fx::Compressor for a
 * stereo (or mono) input. Mirrors Compressor::process() minus lookahead/audio.
 */
export function overlayCompressorGr(channels: Float32Array[], fs: number, p: OverlayCompParams): Float32Array {
  const L = channels[0];
  const R = channels.length > 1 ? channels[1] : channels[0];
  const stereo = channels.length > 1;
  const n = L.length;
  const out = new Float32Array(n);
  const scCoeff = Math.exp((-2 * Math.PI * p.sidechainHpfHz) / fs);
  const rmsCoeff = Math.exp(-1 / (0.010 * fs));
  const attackCoeff = Math.exp(-1 / (0.001 * Math.max(0.05, p.attackMs * ATTACK_SCALE[p.type]) * fs));
  const releaseCoeffBase = Math.exp(-1 / (0.001 * Math.max(1, p.releaseMs * RELEASE_SCALE[p.type]) * fs));
  const knee = Math.max(0.1, p.kneeDb * KNEE_SCALE[p.type]);
  const baseRatio = Math.max(1.001, p.ratio * RATIO_SCALE[p.type]);
  const holdSamples = Math.round(Math.min(Math.max(p.holdMs, 0), 500) * 0.001 * fs);
  const programDep = p.type === "opto" || p.type === "varimu";
  let scL = 0, scR = 0, det0 = 0, grDb = 0, hold = 0;
  for (let i = 0; i < n; i++) {
    const inL = L[i], inR = R[i];
    scL = inL * (1 - scCoeff) + scL * scCoeff;
    const sl = inL - scL;
    let sr = sl;
    if (stereo) {
      scR = inR * (1 - scCoeff) + scR * scCoeff;
      sr = inR - scR;
    }
    let det = Math.max(Math.abs(sl), Math.abs(sr));
    if (programDep) {
      const sq = Math.max(sl * sl, sr * sr);
      det0 = sq + rmsCoeff * (det0 - sq);
      det = Math.sqrt(Math.max(0, det0));
    }
    const inDb = det > 1e-9 ? 20 * Math.log10(det) : -120;
    let effRatio = baseRatio;
    if (p.type === "varimu") effRatio = 1 + (effRatio - 1) / (1 + Math.max(0, grDb) * 0.18);
    const over = inDb - p.thresholdDb;
    let target = 0;
    if (over >= knee * 0.5) target = over - over / effRatio;
    else if (over > -knee * 0.5) {
      const x = over + knee * 0.5;
      target = ((x * x) / (2 * knee)) * (1 - 1 / effRatio);
    }
    target = Math.min(target, Math.max(0, p.rangeDb));
    let rCoeff = releaseCoeffBase;
    if (programDep || p.autoRelease) {
      let relMs = p.releaseMs * RELEASE_SCALE[p.type];
      if (programDep) relMs *= 1 + 0.05 * Math.max(0, grDb);
      if (p.autoRelease) relMs *= 1 + 0.5 * Math.max(0, grDb);
      rCoeff = Math.exp(-1 / (0.001 * Math.max(1, relMs) * fs));
    }
    if (target > grDb) {
      grDb = target + (grDb - target) * attackCoeff;
      hold = holdSamples;
    } else if (hold > 0) {
      hold--;
    } else {
      grDb = target + (grDb - target) * rCoeff;
    }
    out[i] = grDb;
  }
  return out;
}

/** RBJ band-pass, constant 0 dB peak — identical to fx::BiquadCoeffs::from(bandPass), including its clamps. */
function bandpass(fs: number, freq: number, q: number) {
  const f = Math.min(Math.max(freq, 10), fs * 0.49);
  const w0 = (2 * Math.PI * f) / fs;
  const cw = Math.cos(w0);
  const alpha = Math.sin(w0) / (2 * q);
  const a0 = 1 + alpha;
  return { b0: alpha / a0, b1: 0, b2: -alpha / a0, a1: (-2 * cw) / a0, a2: (1 - alpha) / a0 };
}

export interface OverlayDynBandParams {
  freq: number;
  q: number;
  thresholdDb: number;
  /** Positive range = dynamic cut (Overlay sign convention). */
  rangeDb: number;
  attackMs: number;
  releaseMs: number;
}

/**
 * Per-sample dynamic gain (dB, <= 0 for a cut) of fx::DynamicEqBand — the gain
 * applied at the band centre on top of the static gain.
 */
export function overlayDynBandGain(channels: Float32Array[], fs: number, p: OverlayDynBandParams): Float32Array {
  const L = channels[0];
  const R = channels.length > 1 ? channels[1] : channels[0];
  const n = L.length;
  const c = bandpass(fs, p.freq, Math.max(0.05, p.q));
  const aC = Math.exp(-1 / (0.001 * Math.max(0.1, p.attackMs) * fs));
  const rC = Math.exp(-1 / (0.001 * Math.max(1, p.releaseMs) * fs));
  let lz1 = 0, lz2 = 0, rz1 = 0, rz2 = 0, g = 0;
  const out = new Float32Array(n);
  const range = Math.abs(p.rangeDb);
  const sign = p.rangeDb >= 0 ? -1 : 1;
  for (let i = 0; i < n; i++) {
    const xl = L[i];
    const yl = c.b0 * xl + lz1;
    lz1 = c.b1 * xl - c.a1 * yl + lz2;
    lz2 = c.b2 * xl - c.a2 * yl;
    const xr = R[i];
    const yr = c.b0 * xr + rz1;
    rz1 = c.b1 * xr - c.a1 * yr + rz2;
    rz2 = c.b2 * xr - c.a2 * yr;
    const peak = Math.max(Math.abs(yl), Math.abs(yr));
    const peakDb = peak > 1e-9 ? 20 * Math.log10(peak) : -120;
    const over = peakDb - p.thresholdDb;
    const target = over > 0 ? sign * Math.min(range, over) : 0;
    const coeff = Math.abs(target) > Math.abs(g) ? aC : rC;
    g = target + (g - target) * coeff;
    out[i] = g;
  }
  return out;
}

export const OVERLAY_BLOCK = 256;

/** Mean of |gain| in dB over 256-sample blocks whose input is active (> -60 dBFS RMS). */
export function meanBlockGrDb(grDb: Float32Array, activeMask: Uint8Array): number {
  let sum = 0, cnt = 0;
  for (let b = 0; b < activeMask.length; b++) {
    if (!activeMask[b]) continue;
    const end = Math.min(grDb.length, (b + 1) * OVERLAY_BLOCK);
    let acc = 0;
    for (let i = b * OVERLAY_BLOCK; i < end; i++) acc += Math.abs(grDb[i]);
    sum += acc / Math.max(1, end - b * OVERLAY_BLOCK);
    cnt++;
  }
  return cnt ? sum / cnt : 0;
}

export function activeBlocks(channels: Float32Array[], floorDb = -60): Uint8Array {
  const n = channels[0].length;
  const nb = Math.ceil(n / OVERLAY_BLOCK);
  const mask = new Uint8Array(nb);
  const floor = Math.pow(10, floorDb / 10);
  for (let b = 0; b < nb; b++) {
    let s = 0, k = 0;
    const end = Math.min(n, (b + 1) * OVERLAY_BLOCK);
    for (const ch of channels) for (let i = b * OVERLAY_BLOCK; i < end; i++) { s += ch[i] * ch[i]; k++; }
    mask[b] = k && s / k > floor ? 1 : 0;
  }
  return mask;
}

/** Monotone bisection: find x in [lo, hi] with f(x) ≈ target where f decreases as x rises. */
export function bisectDecreasing(f: (x: number) => number, target: number, lo: number, hi: number, tol = 0.05, iters = 40): { x: number; value: number; clamped: boolean } {
  let a = lo, b = hi;
  const fa = f(a), fb = f(b);
  if (target >= fa) return { x: a, value: fa, clamped: target - fa > tol };
  if (target <= fb) return { x: b, value: fb, clamped: fb - target > tol };
  let x = (a + b) / 2, v = f(x);
  for (let i = 0; i < iters && Math.abs(v - target) > tol; i++) {
    if (v > target) a = x; else b = x;
    x = (a + b) / 2;
    v = f(x);
  }
  return { x, value: v, clamped: false };
}
