// Radix-2 complex FFT (in-place), Hann window, STFT magnitude iterator.
// Deterministic: no RNG.

export function isPowerOfTwo(n: number): boolean {
  return n > 0 && (n & (n - 1)) === 0;
}

export function fftInPlace(re: Float64Array, im: Float64Array): void {
  const n = re.length;
  if (n !== im.length || !isPowerOfTwo(n)) throw new Error("fft length must be a power of two");
  // Bit-reversal permutation.
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      const tr = re[i]; re[i] = re[j]; re[j] = tr;
      const ti = im[i]; im[i] = im[j]; im[j] = ti;
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (-2 * Math.PI) / len;
    const wr = Math.cos(ang);
    const wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cwr = 1;
      let cwi = 0;
      for (let k = 0; k < len / 2; k++) {
        const ur = re[i + k];
        const ui = im[i + k];
        const vr = re[i + k + len / 2] * cwr - im[i + k + len / 2] * cwi;
        const vi = re[i + k + len / 2] * cwi + im[i + k + len / 2] * cwr;
        re[i + k] = ur + vr;
        im[i + k] = ui + vi;
        re[i + k + len / 2] = ur - vr;
        im[i + k + len / 2] = ui - vi;
        const nwr = cwr * wr - cwi * wi;
        cwi = cwr * wi + cwi * wr;
        cwr = nwr;
      }
    }
  }
}

export function hannWindow(n: number): Float64Array {
  const w = new Float64Array(n);
  for (let i = 0; i < n; i++) w[i] = 0.5 * (1 - Math.cos((2 * Math.PI * i) / n));
  return w;
}

export interface StftOptions {
  size?: number;
  hop?: number;
  window?: Float64Array;
}

/** Yield one-sided magnitude spectra (|X[k]|, k = 0..size/2) per frame. */
export function* stftMagnitudes(
  signal: ArrayLike<number>,
  opts: StftOptions = {},
): Generator<Float64Array> {
  const size = opts.size ?? 4096;
  const hop = opts.hop ?? 2048;
  if (!isPowerOfTwo(size)) throw new Error("stft size must be a power of two");
  const window = opts.window ?? hannWindow(size);
  const re = new Float64Array(size);
  const im = new Float64Array(size);
  const n = signal.length;
  if (n < size) return;
  for (let start = 0; start + size <= n; start += hop) {
    re.fill(0);
    im.fill(0);
    for (let i = 0; i < size; i++) re[i] = signal[start + i] * window[i];
    fftInPlace(re, im);
    const mags = new Float64Array(size / 2 + 1);
    for (let k = 0; k <= size / 2; k++) mags[k] = Math.hypot(re[k], im[k]);
    yield mags;
  }
}

/** Average magnitude spectrum over all frames (for long-term spectrum). */
export function averageSpectrum(
  signal: ArrayLike<number>,
  opts: StftOptions = {},
): Float64Array {
  const size = opts.size ?? 4096;
  const out = new Float64Array(size / 2 + 1);
  let count = 0;
  for (const mags of stftMagnitudes(signal, opts)) {
    for (let k = 0; k < mags.length; k++) out[k] += mags[k];
    count++;
  }
  if (count > 0) for (let k = 0; k < out.length; k++) out[k] /= count;
  return out;
}
