// Full-plan renderer: per-track chains + fader/pan, bus sums + bus chains,
// send FX returns, master chain. Streams per track; only the mix sum and the
// per-track post-fader images needed by the correction loop are retained.
import type { FxReturn, MixPlan } from "../plan/schema.js";
import { renderChain, type KeySources } from "./chain.js";
import { feedbackDelay, smallReverb } from "./fx.js";
import { monoAverage } from "../dsp/channels.js";

const dbToLin = (db: number) => Math.pow(10, db / 20);

/** Constant-power balance law; exported for tests. */
export function applyFaderPan(
  channels: Float32Array[],
  faderDb: number,
  pan: number,
): [Float32Array, Float32Array] {
  const n = channels[0]?.length ?? 0;
  const g = dbToLin(faderDb);
  const p = Math.min(1, Math.max(-1, pan));
  const gl = Math.cos(((p + 1) * Math.PI) / 4) * g;
  const gr = Math.sin(((p + 1) * Math.PI) / 4) * g;
  const L = new Float32Array(n);
  const R = new Float32Array(n);
  if (channels.length === 1) {
    for (let i = 0; i < n; i++) {
      L[i] = channels[0][i] * gl;
      R[i] = channels[0][i] * gr;
    }
  } else {
    // Balance law: each channel keeps its image, gains are constant-power.
    for (let i = 0; i < n; i++) {
      L[i] = channels[0][i] * gl;
      R[i] = channels[1][i] * gr;
    }
  }
  return [L, R];
}

function renderReturn(
  fx: FxReturn,
  tapMono: Float32Array,
  sampleRate: number,
): [Float32Array, Float32Array] {
  const n = tapMono.length;
  let wetL: Float32Array;
  let wetR: Float32Array;
  if (fx.kind === "delay") {
    const timeSec = fx.params["timeSec"] ?? 0.375;
    wetL = feedbackDelay(tapMono, sampleRate, timeSec);
    wetR = Float32Array.from(wetL);
  } else {
    [wetL, wetR] = smallReverb(tapMono, sampleRate);
    // Predelay: hold the wet tail back so the dry transient stays in front.
    // (Decay shaping is adapter-side; the reference tail is fixed.)
    const pre = Math.max(0, Math.round(((fx.params["predelayMs"] ?? 0) / 1000) * sampleRate));
    if (pre > 0 && pre < n) {
      const shift = (x: Float32Array): Float32Array => {
        const out = new Float32Array(n);
        out.set(x.subarray(0, n - pre), pre);
        return out;
      };
      wetL = shift(wetL);
      wetR = shift(wetR);
    }
  }
  // FxReturn chain holds the return HPF/LPF filters.
  const rendered = renderChain(fx.chain, [wetL, wetR], sampleRate);
  const g = dbToLin(fx.faderDb.value);
  const L = rendered[0] ?? new Float32Array(n);
  const R = rendered[1] ?? new Float32Array(n);
  for (let i = 0; i < n; i++) {
    L[i] *= g;
    R[i] *= g;
  }
  return [L, R];
}

export interface RenderedMix {
  mix: [Float32Array, Float32Array];
  premaster: [Float32Array, Float32Array];
  /** Post-fader stereo images (pre-bus), for isolated measurement. */
  perTrack: Map<string, [Float32Array, Float32Array]>;
}

export function buildKeys(sources: Map<string, Float32Array[]>): KeySources {
  return {
    monoByTrack: new Map([...sources.entries()].map(([id, ch]) => [id, monoAverage(ch)])),
  };
}

/**
 * Chain renders per track, pre-fader. Faders and pan are applied later, so the
 * same chains serve the base measurement pass and the final mix — the fader
 * correction no longer re-renders every track chain.
 */
export function renderTrackChains(
  plan: MixPlan,
  sources: Map<string, Float32Array[]>,
  sampleRate: number,
  keys?: KeySources,
  cache?: Map<string, Float32Array[]>,
): Map<string, Float32Array[]> {
  const chains = new Map<string, Float32Array[]>();
  for (const t of plan.tracks) {
    const cached = cache?.get(t.trackId);
    if (cached) {
      chains.set(t.trackId, cached);
      continue;
    }
    const src = sources.get(t.trackId);
    if (!src) continue;
    chains.set(t.trackId, renderChain(t.chain, src, sampleRate, keys));
  }
  return chains;
}

/** Fader/pan, bus sums and chains, send returns, master. No track-chain work. */
export function mixFromChains(
  plan: MixPlan,
  chains: Map<string, Float32Array[]>,
  sampleRate: number,
  keys?: KeySources,
): RenderedMix {
  const perTrack = new Map<string, [Float32Array, Float32Array]>();
  // Render tracks, group by bus.
  const busSums = new Map<string, [Float32Array, Float32Array]>();
  let n = 0;
  for (const c of chains.values()) {
    n = c[0]?.length ?? 0;
    break;
  }
  const busOf = (id: string) => plan.tracks.find((t) => t.trackId === id)?.bus ?? "music";

  for (const t of plan.tracks) {
    const rendered = chains.get(t.trackId);
    if (!rendered) continue;
    const stereo = applyFaderPan(rendered, t.faderDb.value, t.pan.value);
    perTrack.set(t.trackId, stereo);
    const bus = busOf(t.trackId);
    let sum = busSums.get(bus);
    if (!sum) {
      sum = [new Float32Array(n), new Float32Array(n)];
      busSums.set(bus, sum);
    }
    for (let i = 0; i < n; i++) {
      sum[0][i] += stereo[0][i];
      sum[1][i] += stereo[1][i];
    }
  }
  // Bus chains.
  const premasterL = new Float32Array(n);
  const premasterR = new Float32Array(n);
  for (const b of plan.buses) {
    const sum = busSums.get(b.name);
    if (!sum) continue;
    const processed = renderChain(b.chain, [sum[0], sum[1]], sampleRate, keys);
    const g = dbToLin(b.faderDb.value);
    for (let i = 0; i < n; i++) {
      premasterL[i] += (processed[0]?.[i] ?? 0) * g;
      premasterR[i] += (processed[1]?.[i] ?? 0) * g;
    }
  }
  // Send returns (taps from post-fader track images).
  for (const fx of plan.fx) {
    const tap = new Float32Array(n);
    for (const t of plan.tracks) {
      const send = t.sends.find((s) => s.to === fx.name);
      if (!send) continue;
      const stereo = perTrack.get(t.trackId);
      if (!stereo) continue;
      const g = dbToLin(send.gainDb.value);
      for (let i = 0; i < n; i++) tap[i] += ((stereo[0][i] + stereo[1][i]) / 2) * g;
    }
    const [wl, wr] = renderReturn(fx, tap, sampleRate);
    for (let i = 0; i < n; i++) {
      premasterL[i] += wl[i];
      premasterR[i] += wr[i];
    }
  }
  const premaster: [Float32Array, Float32Array] = [premasterL, premasterR];
  const mastered = renderChain(plan.master.chain, [premasterL, premasterR], sampleRate, keys);
  const mix: [Float32Array, Float32Array] = [
    mastered[0] ?? new Float32Array(n),
    mastered[1] ?? new Float32Array(n),
  ];
  return { mix, premaster, perTrack };
}

export function renderMix(
  plan: MixPlan,
  sources: Map<string, Float32Array[]>,
  sampleRate: number,
): RenderedMix {
  const keys = buildKeys(sources);
  return mixFromChains(plan, renderTrackChains(plan, sources, sampleRate, keys), sampleRate, keys);
}

