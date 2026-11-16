// Per-track feature extraction. One mono STFT pass + K-filtered loudness.
import { averageSpectrum } from "../dsp/fft.js";
import { designBandpass, processBiquad } from "../dsp/biquad.js";
import { crestDb, peakDbfs, rmsEnvelope, sortedCopy, percentile } from "../dsp/envelope.js";
import { analyzeLoudness, truePeakDbtp } from "../dsp/loudness.js";

export interface Resonance {
  freq: number;
  excessDb: number;
  /** 90th percentile of this band's RMS envelope in dBFS (dynamic threshold). */
  bandP90Db: number;
}

export interface TrackFeatures {
  trackId: string;
  integratedLufs: number;
  shortTermMax: number;
  lra: number;
  truePeakDbtp: number;
  peakDbfs: number;
  crestDb: number;
  /** Third-octave band centers + energies (linear power, avg spectrum). */
  bandCenters: number[];
  bandEnergies: number[];
  sibilancePeakHz: number;
  resonances: Resonance[];
  /** Hz where spectrum first comes within 30 dB of the loudest band (LF extent). */
  lfExtentHz: number;
  /** 0 = mono, ~1 = wide. Side/mid RMS ratio clamped 0..1. */
  width: number;
  /** Fraction of 100ms blocks above -70 LUFS. */
  activity: number;
  /** 50/90/95th percentiles of the RMS envelope in dBFS. */
  envP50Db: number;
  envP90Db: number;
  envP95Db: number;
  /** 90th percentile of the sibilance-band envelope in dBFS (de-ess threshold). */
  sibBandP90Db: number;
  silent: boolean;
}

export const THIRD_OCTAVE_CENTERS = [
  100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000,
  2500, 3150, 4000, 5000, 6300, 8000,
];

export function toMono(channels: Float32Array[]): Float64Array {
  const n = channels[0]?.length ?? 0;
  const out = new Float64Array(n);
  for (const ch of channels) for (let i = 0; i < n; i++) out[i] += ch[i];
  if (channels.length > 0) for (let i = 0; i < n; i++) out[i] /= channels.length;
  return out;
}

export function bandEnergiesFromSpectrum(
  spectrum: Float64Array,
  sampleRate: number,
  fftSize: number,
): number[] {
  const binHz = sampleRate / fftSize;
  return THIRD_OCTAVE_CENTERS.map((fc) => {
    const lo = fc * Math.pow(2, -1 / 6);
    const hi = fc * Math.pow(2, 1 / 6);
    const kLo = Math.max(1, Math.floor(lo / binHz));
    const kHi = Math.min(spectrum.length - 1, Math.ceil(hi / binHz));
    let e = 0;
    for (let k = kLo; k <= kHi; k++) e += spectrum[k] * spectrum[k];
    return e;
  });
}

function findResonances(
  centers: number[],
  energies: number[],
): Resonance[] {
  const db = energies.map((e) => 10 * Math.log10(Math.max(e, 1e-18)));
  const peak = Math.max(...db);
  const out: Resonance[] = [];
  for (let i = 1; i < db.length - 1; i++) {
    if (centers[i] < 150 || centers[i] > 8000) continue;
    // Ignore near-silent regions: must be within 30 dB of the peak band.
    if (peak - db[i] > 30) continue;
    // Local peak vs neighbours and vs smoothed (avg of ±2 bands).
    const neighbourhood = [db[i - 1], db[i + 1]];
    const smooth =
      (db[Math.max(0, i - 2)] + db[Math.max(0, i - 1)] + db[Math.min(db.length - 1, i + 1)] + db[Math.min(db.length - 1, i + 2)]) / 4;
    if (db[i] > neighbourhood[0] + 1 && db[i] > neighbourhood[1] + 1 && db[i] - smooth >= 6) {
      // bandP90Db is measured by the caller (needs audio); default is silence.
      out.push({ freq: centers[i], excessDb: db[i] - smooth, bandP90Db: -90 });
    }
  }
  return out.slice(0, 3);
}

function lfExtentHz(centers: number[], energies: number[]): number {
  const db = energies.map((e) => 10 * Math.log10(Math.max(e, 1e-18)));
  const loudest = Math.max(...db);
  for (let i = 0; i < db.length; i++) {
    if (loudest - db[i] <= 30) return centers[i];
  }
  return centers[0];
}

function sibilancePeak(centers: number[], energies: number[]): number {
  let best = 6000;
  let bestE = -Infinity;
  for (let i = 0; i < centers.length; i++) {
    if (centers[i] < 4500 || centers[i] > 10000) continue;
    if (energies[i] > bestE) {
      bestE = energies[i];
      best = centers[i];
    }
  }
  return best;
}

function stereoWidth(channels: Float32Array[]): number {
  if (channels.length < 2) return 0;
  const n = channels[0].length;
  let mid = 0;
  let side = 0;
  for (let i = 0; i < n; i++) {
    const m = (channels[0][i] + channels[1][i]) / 2;
    const s = (channels[0][i] - channels[1][i]) / 2;
    mid += m * m;
    side += s * s;
  }
  const ratio = Math.sqrt(side / Math.max(mid, 1e-18));
  return Math.min(1, Math.max(0, ratio));
}

export function extractFeatures(
  trackId: string,
  channels: Float32Array[],
  sampleRate: number,
): TrackFeatures {
  const n = channels[0]?.length ?? 0;
  const silent =
    n === 0 ||
    channels.every((ch) => {
      for (let i = 0; i < ch.length; i++) if (ch[i] !== 0) return false;
      return true;
    });
  const mono = toMono(channels);
  const loud = analyzeLoudness(channels, sampleRate);
  // True peak is ~4x the cost of a whole K-weighted loudness pass (4 phases x
  // 12 taps per sample). Skip it when no channel can get near the -1 dBTP
  // warning threshold: intersample overs add at most ~3 dB over the sample
  // peak, so a sample peak below -6 dBFS cannot reach it. Report the sample
  // peak in that case, which is a safe lower bound.
  let channelPeakDbfs = -Infinity;
  for (const ch of channels) channelPeakDbfs = Math.max(channelPeakDbfs, peakDbfs(ch));
  const tp = channelPeakDbfs > -6 ? truePeakDbtp(channels) : channelPeakDbfs;
  const fftSize = 4096;
  const spectrum = n >= fftSize ? averageSpectrum(mono, { size: fftSize, hop: 2048 }) : new Float64Array(fftSize / 2 + 1);
  const energies = bandEnergiesFromSpectrum(spectrum, sampleRate, fftSize);
  const env = rmsEnvelope(mono, sampleRate, 0.05, 0.01);
  const envDb = Float64Array.from(env, (v) => 20 * Math.log10(Math.max(v, 1e-9)));
  const sorted = sortedCopy(envDb);
  // Sibilance-band envelope (bandpass at the measured peak, Q=1).
  const sibPeak = sibilancePeak(THIRD_OCTAVE_CENTERS, energies);
  const sibBand = processBiquad(mono, designBandpass(sampleRate, sibPeak, 1));
  const sibEnv = rmsEnvelope(sibBand, sampleRate, 0.03, 0.01);
  const sibDb = sortedCopy(Float64Array.from(sibEnv, (v) => 20 * Math.log10(Math.max(v, 1e-9))));
  // Activity: fraction of 100ms RMS blocks above -70 dBFS.
  const actWin = Math.max(1, Math.round(0.1 * sampleRate));
  let active = 0;
  let blocks = 0;
  for (let s = 0; s < n; s += actWin) {
    let sum = 0;
    const end = Math.min(n, s + actWin);
    for (let i = s; i < end; i++) sum += mono[i] * mono[i];
    const rms = Math.sqrt(sum / Math.max(1, end - s));
    blocks++;
    if (20 * Math.log10(Math.max(rms, 1e-12)) > -70) active++;
  }
  const resonances = silent ? [] : findResonances(THIRD_OCTAVE_CENTERS, energies);
  // Per-resonance band envelopes (Q 2.5, matching the dynamic cut) so the
  // dynamic threshold is measured, not guessed. Skipped for very short audio.
  if (!silent && n >= 2048) {
    for (const r of resonances) {
      if (r.freq >= sampleRate * 0.45) {
        r.bandP90Db = -90;
        continue;
      }
      const band = processBiquad(mono, designBandpass(sampleRate, r.freq, 2.5));
      const benv = rmsEnvelope(band, sampleRate, 0.03, 0.01);
      const bdb = sortedCopy(Float64Array.from(benv, (v) => 20 * Math.log10(Math.max(v, 1e-9))));
      r.bandP90Db = bdb.length ? percentile(bdb, 0.9) : -90;
    }
  }
  return {
    trackId,
    integratedLufs: silent ? -70 : loud.integrated,
    shortTermMax: loud.shortTermMax,
    lra: loud.lra,
    truePeakDbtp: tp,
    peakDbfs: peakDbfs(mono),
    crestDb: crestDb(mono),
    bandCenters: [...THIRD_OCTAVE_CENTERS],
    bandEnergies: energies,
    sibilancePeakHz: sibPeak,
    resonances,
    lfExtentHz: lfExtentHz(THIRD_OCTAVE_CENTERS, energies),
    width: stereoWidth(channels),
    activity: blocks === 0 ? 0 : active / blocks,
    envP50Db: envDb.length ? percentile(sorted, 0.5) : -90,
    envP90Db: envDb.length ? percentile(sorted, 0.9) : -90,
    envP95Db: envDb.length ? percentile(sorted, 0.95) : -90,
    sibBandP90Db: sibDb.length ? percentile(sibDb, 0.9) : -90,
    silent,
  };
}

/** Re-measure third-octave band energies (e.g. post-chain for masking rounds). */
export function measureBandEnergies(
  mono: ArrayLike<number>,
  sampleRate: number,
  fftSize = 4096,
): { centers: number[]; energies: number[] } {
  const centers = [...THIRD_OCTAVE_CENTERS];
  if (mono.length < fftSize) {
    return { centers, energies: centers.map(() => 0) };
  }
  const spectrum = averageSpectrum(mono, { size: fftSize, hop: 2048 });
  return { centers, energies: bandEnergiesFromSpectrum(spectrum, sampleRate, fftSize) };
}

/** Total linear energy across the analysis bands. */
export function totalBandEnergy(f: TrackFeatures): number {
  return f.bandEnergies.reduce((a, b) => a + b, 0);
}

/** Fraction of band energy below freq Hz. */
export function lfRatio(f: TrackFeatures, freq: number): number {
  let num = 0;
  let den = 0;
  for (let i = 0; i < f.bandCenters.length; i++) {
    den += f.bandEnergies[i];
    if (f.bandCenters[i] <= freq) num += f.bandEnergies[i];
  }
  return den > 0 ? num / den : 0;
}

/** Fraction of band energy above freq Hz. */
export function hfRatio(f: TrackFeatures, freq: number): number {
  let num = 0;
  let den = 0;
  for (let i = 0; i < f.bandCenters.length; i++) {
    den += f.bandEnergies[i];
    if (f.bandCenters[i] >= freq) num += f.bandEnergies[i];
  }
  return den > 0 ? num / den : 0;
}

/** Relative strength (dB below own strongest band) of a band index. */
export function bandStrengthDb(f: TrackFeatures, index: number): number {
  const peak = Math.max(...f.bandEnergies, 1e-18);
  return 10 * Math.log10(Math.max(f.bandEnergies[index], 1e-18) / peak);
}
