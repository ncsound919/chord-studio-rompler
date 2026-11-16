// Offline chain renderer: applies a Stage[] to channel buffers.
// Block-wise detector (256-sample blocks) for dynamics; sample-wise for
// static stages. transient / lofi / width are v1 passthroughs (not rendered
// in verification) — they stay in the plan for the adapter layer.
import type { EqBand, Stage } from "../plan/schema.js";
import {
  designBandpass,
  designHighpass,
  designHighShelf,
  designLowpass,
  designLowShelf,
  designPeak,
  magnitudeResponse,
  processBiquad,
  type BiquadCoeffs,
} from "../dsp/biquad.js";
import { monoAverage } from "../dsp/channels.js";

export const DETECTION_BLOCK = 256;

const dbToLin = (db: number) => Math.pow(10, db / 20);

function applyGain(block: Float32Array, gain: number): void {
  for (let i = 0; i < block.length; i++) block[i] *= gain;
}

/** Static compressor curve: gain change in dB (<= 0) for a detector input level. */
export function staticCurve(grInputDb: number, thr: number, ratio: number, knee: number): number {
  const over = grInputDb - thr;
  if (over <= -knee / 2) return 0;
  if (over < knee / 2) {
    const x = over + knee / 2;
    return ((1 / ratio - 1) * x * x) / (2 * knee);
  }
  return over * (1 / ratio - 1);
}

/**
 * Per-block smoothed peak envelope (dB) of a chain input, exactly as the
 * compressor's detector computes it. The detector is threshold-independent, so
 * this is computed once and reused to evaluate any threshold analytically —
 * which is what lets the on-signal compressor solve drop its bisection renders.
 */
export function blockPeakEnvelopeDb(
  input: Float32Array[],
  attackMs: number,
  releaseMs: number,
  fs: number,
): Float64Array {
  const mono = monoAverage(input);
  const nBlocks = Math.ceil(mono.length / DETECTION_BLOCK);
  const out = new Float64Array(nBlocks);
  const aA = Math.exp(-DETECTION_BLOCK / Math.max(1, (attackMs / 1000) * fs));
  const aR = Math.exp(-DETECTION_BLOCK / Math.max(1, (releaseMs / 1000) * fs));
  let env = 0;
  for (let b = 0; b < nBlocks; b++) {
    let peak = 0;
    const end = Math.min(mono.length, (b + 1) * DETECTION_BLOCK);
    for (let i = b * DETECTION_BLOCK; i < end; i++) {
      const a = Math.abs(mono[i]);
      if (a > peak) peak = a;
    }
    const a = peak > env ? aA : aR;
    env = a * env + (1 - a) * peak;
    out[b] = 20 * Math.log10(Math.max(env, 1e-12));
  }
  return out;
}

/** Per-block "active" mask (block mean square >= 1e-6, i.e. above ~-60 dBFS), matching blockGrP95. */
export function activeBlockMask(input: Float32Array[]): Uint8Array {
  const n = input[0]?.length ?? 0;
  const nBlocks = Math.ceil(n / DETECTION_BLOCK);
  const mask = new Uint8Array(nBlocks);
  for (let b = 0; b < nBlocks; b++) {
    const end = Math.min(n, (b + 1) * DETECTION_BLOCK);
    let sum = 0;
    for (const ch of input) for (let i = b * DETECTION_BLOCK; i < end; i++) sum += ch[i] * ch[i];
    const k = (end - b * DETECTION_BLOCK) * input.length;
    mask[b] = k > 0 && sum / k >= 1e-6 ? 1 : 0;
  }
  return mask;
}

function eqStageCoeffs(fs: number, stage: Extract<Stage, { type: "eq" }>): BiquadCoeffs[] {
  // Backstop: bands outside (0, Nyquist) would alias into unstable biquads.
  const nyquist = (fs / 2) * 0.95;
  const coeffs: BiquadCoeffs[] = [];
  for (const b of stage.bands) {
    if (!(b.freq.value > 0 && b.freq.value < nyquist && b.q.value > 0)) continue;
    if (!Number.isFinite(b.gainDb.value) || b.gainDb.value === 0) continue;
    if (b.type === "peak") coeffs.push(designPeak(fs, b.freq.value, b.q.value, b.gainDb.value));
    else if (b.type === "lowshelf") coeffs.push(designLowShelf(fs, b.freq.value, b.gainDb.value));
    else coeffs.push(designHighShelf(fs, b.freq.value, b.gainDb.value));
  }
  return coeffs;
}

/**
 * Magnitude response of an EQ band list at the given frequencies, in dB.
 * The EQ is LTI, so this lets the masking negotiation predict the spectrum
 * after a set of cuts without re-rendering the audio.
 */
export function eqResponseDb(bands: EqBand[], fs: number, freqs: number[]): number[] {
  const stage: Extract<Stage, { type: "eq" }> = { type: "eq", bands };
  const coeffs = eqStageCoeffs(fs, stage);
  if (coeffs.length === 0) return freqs.map(() => 0);
  return freqs.map((f) => {
    let mag = 1;
    for (const c of coeffs) mag *= magnitudeResponse(c, fs, f);
    return 20 * Math.log10(Math.max(mag, 1e-9));
  });
}

/** One-pole peak detector run over block peaks. Returns per-block gains (linear). */
function blockGains(
  mono: Float32Array,
  attackMs: number,
  releaseMs: number,
  fs: number,
  grDbOfBlockPeakDb: (peakDb: number) => number,
): Float64Array {
  const nBlocks = Math.ceil(mono.length / DETECTION_BLOCK);
  const gains = new Float64Array(nBlocks);
  const aA = Math.exp(-DETECTION_BLOCK / Math.max(1, ((attackMs / 1000) * fs)));
  const aR = Math.exp(-DETECTION_BLOCK / Math.max(1, ((releaseMs / 1000) * fs)));
  let env = 0;
  for (let b = 0; b < nBlocks; b++) {
    let peak = 0;
    const end = Math.min(mono.length, (b + 1) * DETECTION_BLOCK);
    for (let i = b * DETECTION_BLOCK; i < end; i++) {
      const a = Math.abs(mono[i]);
      if (a > peak) peak = a;
    }
    const a = peak > env ? aA : aR;
    env = a * env + (1 - a) * peak;
    const grDb = grDbOfBlockPeakDb(20 * Math.log10(Math.max(env, 1e-12)));
    gains[b] = dbToLin(grDb);
  }
  return gains;
}

function applyBlockGains(channels: Float32Array[], gains: Float64Array): void {
  for (const ch of channels) {
    for (let b = 0; b < gains.length; b++) {
      const g = gains[b];
      const end = Math.min(ch.length, (b + 1) * DETECTION_BLOCK);
      for (let i = b * DETECTION_BLOCK; i < end; i++) ch[i] *= g;
    }
  }
}

/**
 * Dynamic band cut shared by deesser and dyneq: split the band out,
 * reduce it where its envelope exceeds the threshold (capped at range),
 * add the residual back, and distribute the delta across channels.
 */
function applyDynamicBand(
  buf: Float32Array[],
  freq: number,
  q: number,
  thresholdDb: number,
  rangeDb: number,
  attackMs: number,
  releaseMs: number,
  sampleRate: number,
): void {
  const mono = monoAverage(buf);
  const nyquist = (sampleRate / 2) * 0.95;
  const f = Math.min(Math.max(freq, 20), nyquist);
  const band = processBiquad(mono, designBandpass(sampleRate, f, Math.max(q, 0.3)));
  const gains = blockGains(monoAverage([Float32Array.from(band)]), attackMs, releaseMs, sampleRate, (peakDb) => {
    const gr = Math.min(rangeDb, Math.max(0, peakDb - thresholdDb));
    return -gr;
  });
  const bandBuf = Float32Array.from(band);
  applyBlockGains([bandBuf], gains);
  const wet = Float32Array.from(mono);
  for (let i = 0; i < wet.length; i++) wet[i] += bandBuf[i] - band[i];
  for (const ch of buf) {
    for (let i = 0; i < ch.length; i++) {
      const ratio = mono[i] !== 0 ? wet[i] / mono[i] : 1;
      ch[i] *= Number.isFinite(ratio) ? ratio : 1;
    }
  }
}

export interface KeySources {
  /** trackId -> mono source audio (pre-chain) for duck keys. */
  monoByTrack: Map<string, Float32Array>;
}

export function renderChain(
  chain: Stage[],
  channels: Float32Array[],
  sampleRate: number,
  keys?: KeySources,
): Float32Array[] {
  let buf = channels.map((c) => Float32Array.from(c));
  // Reused across every biquad stage and channel: the old code allocated two
  // Float64Arrays per channel per stage, which dominated GC for EQ-heavy chains.
  const n = buf[0]?.length ?? 0;
  const scratchA = new Float64Array(n);
  const scratchB = new Float64Array(n);
  const runBiquads = (ch: Float32Array, coeffs: BiquadCoeffs[]): void => {
    if (coeffs.length === 0) return;
    for (let i = 0; i < n; i++) scratchA[i] = ch[i];
    let a = scratchA;
    let b = scratchB;
    for (const c of coeffs) {
      processBiquad(a, c, b);
      const t = a;
      a = b;
      b = t;
    }
    for (let i = 0; i < n; i++) ch[i] = a[i];
  };
  for (const s of chain) {
    switch (s.type) {
      case "trim": {
        const g = dbToLin(s.gainDb.value);
        for (const ch of buf) applyGain(ch, g);
        break;
      }
      case "filter": {
        const nyquist = (sampleRate / 2) * 0.95;
        const freq = Math.min(Math.max(s.freq.value, 5), nyquist);
        const one = s.mode === "highpass"
          ? designHighpass(sampleRate, freq)
          : designLowpass(sampleRate, freq);
        const stages = s.slope === 24 ? [one, one] : [one];
        for (const ch of buf) runBiquads(ch, stages);
        break;
      }
      case "eq": {
        const coeffs = eqStageCoeffs(sampleRate, s);
        for (const ch of buf) runBiquads(ch, coeffs);
        break;
      }
      case "deesser": {
        applyDynamicBand(buf, s.freq.value, 1, s.thresholdDb.value, s.rangeDb.value, 1, 60, sampleRate);
        break;
      }
      case "dyneq": {
        applyDynamicBand(
          buf, s.freq.value, s.q.value, s.thresholdDb.value, s.rangeDb.value, 5, 100, sampleRate,
        );
        break;
      }
      case "compressor": {
        const mono = monoAverage(buf);
        const gains = blockGains(mono, s.attackMs.value, s.releaseMs.value, sampleRate, (peakDb) =>
          staticCurve(peakDb, s.thresholdDb.value, s.ratio.value, s.kneeDb.value),
        );
        const makeup = dbToLin(s.makeupDb.value);
        const mix = s.mix.value;
        const wet = buf.map((c) => Float32Array.from(c));
        applyBlockGains(wet, gains);
        for (const w of wet) applyGain(w, makeup);
        for (let c = 0; c < buf.length; c++) {
          for (let i = 0; i < buf[c].length; i++) {
            buf[c][i] = buf[c][i] * (1 - mix) + wet[c][i] * mix;
          }
        }
        break;
      }
      case "duck": {
        const keyMono = keys?.monoByTrack.get(s.keyTrackId);
        if (!keyMono) break;
        // Band-limit key to keyBand.
        let band = processBiquad(keyMono, designHighpass(sampleRate, s.keyBand[0]));
        band = processBiquad(band, designLowpass(sampleRate, s.keyBand[1]), new Float64Array(band.length));
        // Threshold: median-ish of key band envelope (p50 of block peaks).
        const nBlocks = Math.ceil(band.length / DETECTION_BLOCK);
        const peaks = new Float64Array(nBlocks);
        for (let b = 0; b < nBlocks; b++) {
          let peak = 0;
          const end = Math.min(band.length, (b + 1) * DETECTION_BLOCK);
          for (let i = b * DETECTION_BLOCK; i < end; i++) {
            const a = Math.abs(band[i]);
            if (a > peak) peak = a;
          }
          peaks[b] = 20 * Math.log10(Math.max(peak, 1e-12));
        }
        const sorted = Float64Array.from(peaks).sort();
        const thr = sorted[Math.floor(sorted.length / 2)] ?? -40;
        const bandMono = Float32Array.from(band);
        const gains = blockGains(bandMono, s.attackMs.value, s.releaseMs.value, sampleRate, (peakDb) => {
          const gr = Math.min(s.depthDb.value, Math.max(0, peakDb - thr));
          return -gr;
        });
        applyBlockGains(buf, gains);
        break;
      }
      case "saturation": {
        const g = dbToLin(s.driveDb.value);
        const norm = Math.tanh(g);
        const mix = s.mix.value;
        for (const ch of buf) {
          for (let i = 0; i < ch.length; i++) {
            const wet = Math.tanh(ch[i] * g) / norm;
            ch[i] = ch[i] * (1 - mix) + wet * mix;
          }
        }
        break;
      }
      case "limiter": {
        const g = dbToLin(s.driveDb.value);
        const ceil = dbToLin(s.ceilingDbtp.value);
        for (const ch of buf) {
          for (let i = 0; i < ch.length; i++) ch[i] = ceil * Math.tanh((ch[i] * g) / ceil);
        }
        break;
      }
      case "transient":
      case "lofi":
      case "width":
        // v1 passthrough: kept in the plan for adapters, not rendered.
        break;
    }
  }
  return buf;
}
