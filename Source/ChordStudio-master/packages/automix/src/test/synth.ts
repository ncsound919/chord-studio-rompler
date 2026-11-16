// Deterministic synthetic signals for tests (fixed-seed LCG, no Math.random).
export function sine(freq: number, seconds: number, fs: number, peak = 0.5, phase = 0): Float32Array {
  const n = Math.round(seconds * fs);
  const out = new Float32Array(n);
  for (let i = 0; i < n; i++) out[i] = peak * Math.sin(2 * Math.PI * freq * (i / fs) + phase);
  return out;
}

/** Deterministic noise in [-1, 1]. Same output every call. */
export function noise(seconds: number, fs: number, seed = 0x12345678): Float32Array {
  const n = Math.round(seconds * fs);
  const out = new Float32Array(n);
  let s = seed >>> 0;
  for (let i = 0; i < n; i++) {
    s = (1664525 * s + 1013904223) >>> 0;
    out[i] = (s / 0x80000000) - 1;
  }
  return out;
}

/** Kick-like: 55 Hz thumps with exp decay on each beat. */
export function kickLike(bpm: number, seconds: number, fs: number, peak = 0.9): Float32Array {
  const n = Math.round(seconds * fs);
  const out = new Float32Array(n);
  const beat = 60 / bpm;
  for (let i = 0; i < n; i++) {
    const t = i / fs;
    const since = t % beat;
    out[i] = peak * Math.sin(2 * Math.PI * 55 * t) * Math.exp(-since * 14);
  }
  return out;
}

/** 808-like: sustained 55 Hz with slow decay per bar. */
export function bass808(bpm: number, seconds: number, fs: number, peak = 0.6): Float32Array {
  const n = Math.round(seconds * fs);
  const out = new Float32Array(n);
  const bar = (60 / bpm) * 4;
  for (let i = 0; i < n; i++) {
    const t = i / fs;
    out[i] = peak * Math.sin(2 * Math.PI * 55 * t) * (0.6 + 0.4 * Math.exp(-(t % bar)));
  }
  return out;
}

/** Vocal-like: 220 Hz harmonic stack with tremolo + HF shimmer. */
export function vocalLike(seconds: number, fs: number, peak = 0.4): Float32Array {
  const n = Math.round(seconds * fs);
  const out = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const t = i / fs;
    const trem = 0.7 + 0.3 * Math.sin(2 * Math.PI * 4 * t);
    let v = Math.sin(2 * Math.PI * 220 * t)
      + 0.4 * Math.sin(2 * Math.PI * 440 * t)
      + 0.25 * Math.sin(2 * Math.PI * 880 * t)
      + 0.12 * Math.sin(2 * Math.PI * 2500 * t)
      + 0.06 * Math.sin(2 * Math.PI * 6000 * t);
    out[i] = peak * v * trem * 0.5;
  }
  return out;
}

/** Hats-like: deterministic noise bursts, 8ths, highpassed character via diff. */
export function hatsLike(bpm: number, seconds: number, fs: number, peak = 0.3): Float32Array {
  const nz = noise(seconds, fs);
  const n = nz.length;
  const out = new Float32Array(n);
  const eighth = 60 / bpm / 2;
  let prev = 0;
  for (let i = 0; i < n; i++) {
    const t = i / fs;
    const since = t % eighth;
    const hp = nz[i] - prev;
    prev = nz[i];
    out[i] = peak * hp * Math.exp(-since * 90);
  }
  return out;
}

export function stereo(mono: Float32Array): [Float32Array, Float32Array] {
  return [mono, Float32Array.from(mono)];
}
