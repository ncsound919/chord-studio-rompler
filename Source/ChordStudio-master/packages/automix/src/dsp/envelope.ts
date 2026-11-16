// RMS/peak envelope followers + percentiles. Deterministic.

/** Windowed RMS envelope with hop; returns one value per hop. */
export function rmsEnvelope(
  signal: ArrayLike<number>,
  sampleRate: number,
  windowSec = 0.05,
  hopSec = 0.01,
): Float64Array {
  const win = Math.max(1, Math.round(windowSec * sampleRate));
  const hop = Math.max(1, Math.round(hopSec * sampleRate));
  const n = signal.length;
  if (n === 0) return new Float64Array(0);
  const frames: number[] = [];
  let sum = 0;
  // Trailing window RMS.
  for (let start = 0; start < n; start += hop) {
    const end = Math.min(n, start + win);
    sum = 0;
    for (let i = start; i < end; i++) sum += signal[i] * signal[i];
    frames.push(Math.sqrt(sum / Math.max(1, end - start)));
  }
  return Float64Array.from(frames);
}

/** Peak envelope with attack/release one-pole followers. */
export function peakEnvelope(
  signal: ArrayLike<number>,
  sampleRate: number,
  attackMs = 1,
  releaseMs = 100,
): Float64Array {
  const aA = Math.exp(-1 / Math.max(1, ((attackMs / 1000) * sampleRate)));
  const aR = Math.exp(-1 / Math.max(1, ((releaseMs / 1000) * sampleRate)));
  const out = new Float64Array(signal.length);
  let env = 0;
  for (let i = 0; i < signal.length; i++) {
    const x = Math.abs(signal[i]);
    const a = x > env ? aA : aR;
    env = a * env + (1 - a) * x;
    out[i] = env;
  }
  return out;
}

export function percentile(sortedAsc: ArrayLike<number>, p: number): number {
  const n = sortedAsc.length;
  if (n === 0) return 0;
  const q = Math.min(1, Math.max(0, p));
  const idx = q * (n - 1);
  const lo = Math.floor(idx);
  const hi = Math.ceil(idx);
  if (lo === hi) return sortedAsc[lo];
  return sortedAsc[lo] + (sortedAsc[hi] - sortedAsc[lo]) * (idx - lo);
}

export function sortedCopy(values: ArrayLike<number>): Float64Array {
  return Float64Array.from(values).sort();
}

/** dBFS peak of a buffer (20*log10(max|x|)). */
export function peakDbfs(signal: ArrayLike<number>): number {
  let peak = 0;
  for (let i = 0; i < signal.length; i++) {
    const a = Math.abs(signal[i]);
    if (a > peak) peak = a;
  }
  return 20 * Math.log10(Math.max(peak, 1e-12));
}

/** Crest factor in dB: peak dBFS minus RMS dBFS. */
export function crestDb(signal: ArrayLike<number>): number {
  let sum = 0;
  let peak = 0;
  for (let i = 0; i < signal.length; i++) {
    sum += signal[i] * signal[i];
    const a = Math.abs(signal[i]);
    if (a > peak) peak = a;
  }
  if (signal.length === 0 || peak === 0) return 0;
  const rms = Math.sqrt(sum / signal.length);
  return 20 * Math.log10(peak / Math.max(rms, 1e-12));
}
