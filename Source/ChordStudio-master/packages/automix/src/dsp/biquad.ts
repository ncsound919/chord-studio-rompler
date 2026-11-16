// RBJ cookbook biquads. Coefficients normalized with a0 = 1:
//   y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]

export interface BiquadCoeffs {
  b0: number;
  b1: number;
  b2: number;
  a1: number;
  a2: number;
}

function norm(
  b0: number,
  b1: number,
  b2: number,
  a0: number,
  a1: number,
  a2: number,
): BiquadCoeffs {
  return { b0: b0 / a0, b1: b1 / a0, b2: b2 / a0, a1: a1 / a0, a2: a2 / a0 };
}

export function designHighpass(fs: number, freq: number, q = 0.70710678): BiquadCoeffs {
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = Math.sin(w0) / (2 * q);
  const cw = Math.cos(w0);
  return norm((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

export function designLowpass(fs: number, freq: number, q = 0.70710678): BiquadCoeffs {
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = Math.sin(w0) / (2 * q);
  const cw = Math.cos(w0);
  return norm((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

export function designPeak(fs: number, freq: number, q: number, gainDb: number): BiquadCoeffs {
  const a = Math.pow(10, gainDb / 40);
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = Math.sin(w0) / (2 * q);
  const cw = Math.cos(w0);
  return norm(
    1 + alpha * a,
    -2 * cw,
    1 - alpha * a,
    1 + alpha / a,
    -2 * cw,
    1 - alpha / a,
  );
}

export function designLowShelf(fs: number, freq: number, gainDb: number, s = 1): BiquadCoeffs {
  const a = Math.pow(10, gainDb / 40);
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = (Math.sin(w0) / 2) * Math.sqrt((a + 1 / a) * (1 / s - 1) + 2);
  const cw = Math.cos(w0);
  const sq = 2 * Math.sqrt(a) * alpha;
  return norm(
    a * (a + 1 - (a - 1) * cw + sq),
    2 * a * ((a - 1) - (a + 1) * cw),
    a * (a + 1 - (a - 1) * cw - sq),
    a + 1 + (a - 1) * cw + sq,
    -2 * ((a - 1) + (a + 1) * cw),
    a + 1 + (a - 1) * cw - sq,
  );
}

export function designHighShelf(fs: number, freq: number, gainDb: number, s = 1): BiquadCoeffs {
  const a = Math.pow(10, gainDb / 40);
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = (Math.sin(w0) / 2) * Math.sqrt((a + 1 / a) * (1 / s - 1) + 2);
  const cw = Math.cos(w0);
  const sq = 2 * Math.sqrt(a) * alpha;
  return norm(
    a * (a + 1 + (a - 1) * cw + sq),
    -2 * a * ((a - 1) + (a + 1) * cw),
    a * (a + 1 + (a - 1) * cw - sq),
    a + 1 - (a - 1) * cw + sq,
    -2 * ((a - 1) - (a + 1) * cw),
    a + 1 - (a - 1) * cw - sq,
  );
}

/** Constant-0dB-peak-gain bandpass (RBJ "band pass"). */
export function designBandpass(fs: number, freq: number, q: number): BiquadCoeffs {
  const w0 = (2 * Math.PI * freq) / fs;
  const alpha = Math.sin(w0) / (2 * q);
  const cw = Math.cos(w0);
  return norm(alpha, 0, -alpha, 1 + alpha, -2 * cw, 1 - alpha);
}

// --- BS.1770-4 K-weighting -------------------------------------------------
// Exact Zolzer-shelf formulation (same as libebur128/FFmpeg): the RBJ
// cookbook shelf is a different analog prototype and is ~0.2 dB off.
//   pre-filter: f0=1681.974450955533, G=3.999843853973347, Q=0.7071752369554196
//   RLB: highpass f0=38.13547087602444, Q=0.5003270373238773
// At 48 kHz this reproduces the coefficient table in BS.1770-4.

export function design1770Prefilter(fs: number): BiquadCoeffs {
  const f0 = 1681.974450955533;
  const g = 3.999843853973347;
  const q = 0.7071752369554196;
  const k = Math.tan((Math.PI * f0) / fs);
  const vh = Math.pow(10, g / 20);
  const vb = Math.pow(vh, 0.4996667741545416);
  const a0 = 1 + k / q + k * k;
  return {
    b0: (vh + (vb * k) / q + k * k) / a0,
    b1: (2 * (k * k - vh)) / a0,
    b2: (vh - (vb * k) / q + k * k) / a0,
    a1: (2 * (k * k - 1)) / a0,
    a2: (1 - k / q + k * k) / a0,
  };
}

export function design1770Rlb(fs: number): BiquadCoeffs {
  const f0 = 38.13547087602444;
  const q = 0.5003270373238773;
  const k = Math.tan((Math.PI * f0) / fs);
  const denom = 1 + k / q + k * k;
  return {
    b0: 1 / denom,
    b1: -2 / denom,
    b2: 1 / denom,
    a1: (2 * (k * k - 1)) / denom,
    a2: (1 - k / q + k * k) / denom,
  };
}

export function kWeightStages(fs: number): [BiquadCoeffs, BiquadCoeffs] {
  return [design1770Prefilter(fs), design1770Rlb(fs)];
}

export function processBiquad(
  input: ArrayLike<number>,
  c: BiquadCoeffs,
  output?: Float64Array,
): Float64Array {
  const out = output ?? new Float64Array(input.length);
  let x1 = 0;
  let x2 = 0;
  let y1 = 0;
  let y2 = 0;
  for (let n = 0; n < input.length; n++) {
    const x0 = input[n];
    const y0 = c.b0 * x0 + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
    out[n] = y0;
    x2 = x1;
    x1 = x0;
    y2 = y1;
    y1 = y0;
  }
  return out;
}

export function processCascade(
  input: ArrayLike<number>,
  stages: readonly BiquadCoeffs[],
): Float64Array {
  let buf: Float64Array = Float64Array.from(input);
  for (const s of stages) buf = processBiquad(buf, s, new Float64Array(buf.length));
  return buf;
}

export function magnitudeResponse(c: BiquadCoeffs, fs: number, freq: number): number {
  const w = (2 * Math.PI * freq) / fs;
  const cw1 = Math.cos(w);
  const sw1 = Math.sin(w);
  const cw2 = Math.cos(2 * w);
  const sw2 = Math.sin(2 * w);
  const nb =
    (c.b0 + c.b1 * cw1 + c.b2 * cw2) ** 2 + (c.b1 * sw1 + c.b2 * sw2) ** 2;
  const na =
    (1 + c.a1 * cw1 + c.a2 * cw2) ** 2 + (c.a1 * sw1 + c.a2 * sw2) ** 2;
  return Math.sqrt(nb / na);
}
