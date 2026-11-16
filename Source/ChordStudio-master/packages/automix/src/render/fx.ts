// Deterministic time-based FX: feedback delay + fixed-tuning Freeverb-style
// reverb. No noise buffers, no RNG — tunings are constants scaled to fs.
import { processBiquad, designHighpass } from "../dsp/biquad.js";

export function feedbackDelay(
  x: Float32Array,
  sampleRate: number,
  delaySec: number,
  feedback = 0.35,
): Float32Array {
  // 100% wet return: first echo at d, then feedback repeats. (Previously the undelayed input was
  // summed into the return at 0.6 — a dry copy of every sent track leaking in through the delay.)
  const d = Math.max(1, Math.round(delaySec * sampleRate));
  const y = new Float32Array(x.length);
  for (let n = d; n < x.length; n++) y[n] = x[n - d] + y[n - d] * feedback;
  for (let n = 0; n < y.length; n++) y[n] = y[n] * 0.6;
  return y;
}

const COMB_TUNINGS = [1557, 1617, 1491, 1422];
const COMB_DAMPING = 0.84;
const ALLPASS_TUNINGS = [225, 556];
const ALLPASS_FEEDBACK = 0.5;

function comb(x: Float32Array, delaySamples: number, feedback: number, damping: number): Float32Array {
  const buf = new Float32Array(delaySamples);
  const y = new Float32Array(x.length);
  let idx = 0;
  let filterStore = 0;
  for (let n = 0; n < x.length; n++) {
    const out = buf[idx];
    filterStore = out * (1 - damping) + filterStore * damping;
    buf[idx] = x[n] + filterStore * feedback;
    y[n] = out;
    idx = (idx + 1) % delaySamples;
  }
  return y;
}

function allpass(x: Float32Array, delaySamples: number, feedback: number): Float32Array {
  const buf = new Float32Array(delaySamples);
  const y = new Float32Array(x.length);
  let idx = 0;
  for (let n = 0; n < x.length; n++) {
    const bufOut = buf[idx];
    const input = x[n] + bufOut * -feedback;
    buf[idx] = input;
    y[n] = bufOut + input * feedback;
    idx = (idx + 1) % delaySamples;
  }
  return y;
}

/** Mono-in, stereo-ish out (decorrelated R via extra allpass). */
export function smallReverb(x: Float32Array, sampleRate: number): [Float32Array, Float32Array] {
  const scale = sampleRate / 44100;
  let left: Float32Array = new Float32Array(x.length);
  for (const t of COMB_TUNINGS) {
    const c = comb(x, Math.max(8, Math.round(t * scale)), 0.82, COMB_DAMPING);
    for (let i = 0; i < left.length; i++) left[i] += c[i] * 0.25;
  }
  for (const t of ALLPASS_TUNINGS) {
    left = allpass(left, Math.max(8, Math.round(t * scale)), ALLPASS_FEEDBACK);
  }
  const right = allpass(left, Math.max(8, Math.round(342 * scale)), ALLPASS_FEEDBACK);
  // Return HPF is applied by the FxReturn chain; keep the tail level sane.
  for (let i = 0; i < left.length; i++) {
    left[i] *= 0.5;
    right[i] *= 0.5;
  }
  return [left, right];
}

export function applyReturnHpf(
  channels: Float32Array[],
  sampleRate: number,
  freq: number,
): Float32Array[] {
  const c = designHighpass(sampleRate, freq);
  return channels.map((ch) => Float32Array.from(processBiquad(ch, c)));
}
