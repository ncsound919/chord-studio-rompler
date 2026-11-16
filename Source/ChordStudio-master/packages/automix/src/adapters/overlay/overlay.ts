// Overlay FX adapter: maps an automix MixPlan onto the real ChordStudio host +
// Overlay FX plugins (plugins/overlay-fx, audited 2026-09-25):
//
//   host   : 16 tracks (gain 0..1.5 linear, pan 0..1 cos/sin law, outputBus ->
//            submix | master), 8 submixes (pad Send 1/2 feed submixes 1/2),
//            12 inserts per track chain, masterGain applied AFTER the master chain,
//            NO per-track aux sends, NO sidechain routing.
//   Overlay Channel Strip : HPF/LPF + 4 flexible EQ bands (per-band dynamics,
//            shared attack/release) + one compressor (VCA/FET/Opto/VariMu,
//            internal detector) + saturator + width; EQ/Dyn/Sat order is a
//            state property, stereo in/out only (no sidechain bus).
//   Overlay Master : EQ, sat, comp, dyn-EQ, imager, true-peak maximizer
//            (threshold = soft-knee start, NO input drive), dither.
//   Overlay Reverb : convolution only, IR path in state, no IRs shipped.
//   Overlay Delay  : 6 modes, 4 topologies, sync divisions incl. triplets.
//   Overlay Lo-Fi  : Digital module (rate/bits via a balance split).
//
// Every plan stage ends up in exactly one bucket: mapped (exact), approximated
// (with the measured error), or a gap (with the fix and any workaround).
// Thresholds of dynamic stages are CALIBRATED against ported twins of the
// plugins' gain computers so the real plugin reproduces the plan's gain
// reduction, not just its threshold number.
import type { AutomixResult, BusName, EqBand, MixPlan, Stage } from "../../plan/schema.js";
import { renderChain, DETECTION_BLOCK, type KeySources } from "../../render/chain.js";
import { renderMix } from "../../render/mix.js";
import { smallReverb } from "../../render/fx.js";
import {
  designBandpass, designHighShelf, designLowShelf, designPeak, magnitudeResponse, processBiquad, type BiquadCoeffs,
} from "../../dsp/biquad.js";
import { encodePcm16Base64 } from "../../io/wav.js";
import { monoAverage } from "../../dsp/channels.js";
import {
  ATTACK_SCALE, KNEE_SCALE, RATIO_SCALE, RELEASE_SCALE,
  activeBlocks, bisectDecreasing, meanBlockGrDb, overlayCompressorGr, overlayDynBandGain,
  type OverlayCompType,
} from "./twin.js";

export type OverlayPlugin = "OverlayChannelStrip" | "OverlayMaster" | "OverlayReverb" | "OverlayDelay" | "OverlayRetroColor";

export interface OverlayInstance {
  plugin: OverlayPlugin;
  /** Parameter ids exactly as in each plugin's Ids.h; plain (denormalised) values, choices as indices. */
  params: Record<string, number | boolean>;
  /** Non-parameter state (ValueTree properties), e.g. chainOrder, irPath. */
  state?: Record<string, string>;
  purpose: string;
  /** Plan chain indices realised by this instance (track/bus chains). */
  fromStages: number[];
}

export interface OverlayChannel {
  trackId: string;
  /** Host Track::gain (linear, host clamps to 0..1.5). */
  gainLinear: number;
  /** Host Track::pan (0..1, 0.5 = centre; same cos/sin law as the reference renderer). */
  pan01: number;
  /** Host outputBus: submix index, or -1 = master. */
  outputSubmix: number;
  inserts: OverlayInstance[];
  /** Plan sends realised as inserts because the host has no aux sends. */
  sendEmulation: { to: string; sendDb: number; mix: number; outputDb: number }[];
  /**
   * Host ducking (Track::setDuck). Set by buildHostSession. Exactly one key is
   * present: keyDrumChannel names a drum-machine channel, keyTrack a host
   * mixer track. The native side rejects both/neither.
   */
  duck?: { keyDrumChannel?: number; keyTrack?: number; depthDb: number; thresholdDb: number; attackMs: number; releaseMs: number };
}

/**
 * A drum-machine output channel's level (DrumChannel volume 0..2, pan 0..1),
 * plus where it renders: -1 keeps it on the drum bus; a submix index routes it
 * through that submix's inserts (the session carries them as a normal submix
 * entry). That routing is how drum-channel EQ/compression gets applied.
 */
export interface OverlayDrumChannel { channel: number; gainLinear: number; pan01: number; outputSubmix: number }

export interface OverlaySubmix { index: number; bus: BusName | "return" | "drum"; name: string; gainLinear: number; pan01: number; inserts: OverlayInstance[] }

export interface OverlayFile {
  /**
   * Bare file name, no directory part. The host writes it somewhere it owns
   * (beside the project) and repoints the instance's irPath at the result, so
   * anything path-like here would be rejected rather than resolved.
   */
  path: string;
  kind: "impulse-response";
  sampleRate: number;
  /** The audio. Never serialised — a Float32Array would stringify to indices. */
  channels: Float32Array[];
  /**
   * The same audio as interleaved 16-bit LE base64, and the only form that
   * reaches a host: the session travels as one JSON string, so the host gets
   * the IR itself rather than a path it has no way to resolve.
   */
  pcm16: string;
  note: string;
}

/**
 * An IR as the host reads it (OverlaySession.cpp parseOverlaySession): `channels` is the channel
 * COUNT there, not the audio. Keep this and that parser in step.
 */
export interface OverlayFileWire { path: string; kind: OverlayFile["kind"]; sampleRate: number; channels: number; pcm16: string; note: string }

/**
 * The one correct way to hand a session to the host (`automixApplySession`, or overlay-session.json).
 * A plain JSON.stringify(session) sends `channels` as an array of index-keyed objects, and dropping
 * it sends no channel count at all; the host rejects both, so every automix apply would fail.
 */
export function serializeOverlaySession(session: OverlaySession, space?: number): string {
  const files: OverlayFileWire[] = session.files.map((f) => ({
    path: f.path, kind: f.kind, sampleRate: f.sampleRate, channels: f.channels.length, pcm16: f.pcm16, note: f.note,
  }));
  return JSON.stringify({ ...session, files }, null, space);
}

export interface OverlayNote { where: string; stage: string; detail: string; errorDb?: number }
export interface OverlayGap { where: string; stage: string; reason: string; fix: string; workaround?: string }

export interface OverlaySession {
  schema: "chordstudio.overlay-session/v1";
  planProfile: string;
  sampleRate: number;
  channels: OverlayChannel[];
  submixes: OverlaySubmix[];
  master: { inserts: OverlayInstance[]; hostMasterGain: number };
  files: OverlayFile[];
  /** Drum-machine channels the host sets (in-app automix only). */
  drumChannels?: OverlayDrumChannel[];
  calibrated: boolean;
  approximations: OverlayNote[];
  gaps: OverlayGap[];
}

export interface OverlayAdapterOptions {
  /** Host has per-track aux sends (it does NOT today). Default false → sends become inserts. */
  hostSends?: boolean;
  /** Submix per plan bus. Defaults skip submixes 1/2, which the drum machine's pad sends feed. */
  busSubmix?: Partial<Record<BusName, number>>;
  /** Submixes for returns when hostSends = true. */
  returnSubmix?: { delay: number; reverb: number };
  /**
   * Rate to generate reverb IRs at. Defaults to the plan's rate; pass the host's device rate when the
   * plan was made from reduced-rate stems (the in-app capture is 24 kHz), or the IR loses everything
   * above 12 kHz. The tail is defined in seconds, so it is the same reverb at any rate.
   */
  irSampleRate?: number;
  // No irDir: the host decides where the IR lands (it writes the WAV beside the
  // project and rewrites irPath to the absolute path it produced), so the session
  // only ever carries a bare file name.
}

const DEFAULT_BUS_SUBMIX: Record<BusName, number> = { drums: 0, music: 3, vocals: 4, fx: 5 };
const dbToLin = (db: number) => Math.pow(10, db / 20);
const linToDb = (g: number) => 20 * Math.log10(Math.max(g, 1e-12));
const clamp = (x: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, x));
const r2 = (x: number) => Math.round(x * 100) / 100;
const HOST_GAIN_MAX = 1.5;

// ---------------------------------------------------------------------------------------------
// Channel Strip EQ slots (PluginProcessor.cpp makeLayout + updateDsp: low/high bands are built
// with Q 0.707 regardless of the Q the user would want).

type SlotName = "low" | "lmf" | "hmf" | "high";
interface SlotDef { name: SlotName; min: number; max: number; qFixed?: number; qMin: number; qMax: number }
const SLOTS: SlotDef[] = [
  { name: "low", min: 30, max: 450, qFixed: 0.707, qMin: 0.707, qMax: 0.707 },
  { name: "lmf", min: 200, max: 2500, qMin: 0.1, qMax: 4 },
  { name: "hmf", min: 600, max: 7000, qMin: 0.1, qMax: 4 },
  { name: "high", min: 1500, max: 16000, qFixed: 0.707, qMin: 0.707, qMax: 0.707 },
];
const SHAPE_INDEX = { peak: 0, lowshelf: 1, highshelf: 2 } as const;

interface EqItem {
  stageIndex: number;
  kind: "static" | "dynamic";
  type: EqBand["type"];
  freq: number;
  q: number;
  gainDb: number;
  // dynamic only (Overlay units)
  dynThreshDb?: number;
  dynRangeDb?: number;
  dynAtkMs?: number;
  dynRelMs?: number;
  label: string;
}

const GRID = Array.from({ length: 48 }, (_, i) => 20 * Math.pow(1000, i / 47));

function bandCoeffs(fs: number, type: EqBand["type"], f: number, q: number, g: number): BiquadCoeffs {
  if (type === "peak") return designPeak(fs, f, q, g);
  if (type === "lowshelf") return designLowShelf(fs, f, g);
  return designHighShelf(fs, f, g);
}

/** RMS dB difference between the wanted band and what a slot can realise. Infinity if impossible. */
function slotCost(fs: number, item: EqItem, slot: SlotDef): { cost: number; freq: number; q: number } {
  // Dynamic bands use a bell + band-pass detector at the band Q.
  if (item.freq < slot.min * 0.5 || item.freq > slot.max * 2) return { cost: Infinity, freq: 0, q: 0 };
  const freq = clamp(item.freq, slot.min, slot.max);
  const q = slot.qFixed ?? clamp(item.q, slot.qMin, slot.qMax);
  const g = item.kind === "dynamic" ? -Math.abs(item.dynRangeDb ?? 6) : item.gainDb;
  const want = bandCoeffs(fs, item.type, item.freq, item.q, g);
  // Shelves ignore Q in the plugin (Butterworth sections, Q 0.707 for order 1):
  // model what the plugin builds, not what the plan asked for.
  const gotQ = item.type === "peak" ? q : 0.707;
  const got = bandCoeffs(fs, item.type, freq, gotQ, g);
  let s = 0;
  for (const f of GRID) {
    if (f >= fs / 2) continue;
    const d = linToDb(magnitudeResponse(want, fs, f)) - linToDb(magnitudeResponse(got, fs, f));
    s += d * d;
  }
  return { cost: Math.sqrt(s / GRID.length), freq, q };
}

/** Best injective assignment of ≤4 items to the 4 slots (brute force, 4P4 = 24). */
function assignSlots(fs: number, items: EqItem[]): { placed: { item: EqItem; slot: SlotDef; freq: number; q: number; cost: number }[]; overflow: EqItem[] } {
  // De-essers outrank resonance bands (they also set the strip's shared dyn attack/release),
  // dynamics outrank static bands, bigger static moves outrank smaller ones.
  const rank = (i: EqItem) => (i.label === "deesser" ? 0 : i.kind === "dynamic" ? 1 : 2);
  const ranked = [...items].sort((a, b) => rank(a) - rank(b) || Math.abs(b.gainDb) - Math.abs(a.gainDb) || a.freq - b.freq || a.stageIndex - b.stageIndex);
  const take = ranked.slice(0, 4);
  let best: { placed: { item: EqItem; slot: SlotDef; freq: number; q: number; cost: number }[]; total: number; dropped: EqItem[] } | null = null;
  const perm = (used: boolean[], idx: number, acc: { item: EqItem; slot: SlotDef; freq: number; q: number; cost: number }[], dropped: EqItem[]) => {
    if (idx === take.length) {
      // An unplaced item costs 12 dB (forces a second strip, which is exact but costs CPU).
      const total = acc.reduce((s, x) => s + x.cost, 0) + dropped.length * 12;
      if (!best || total < best.total - 1e-9) best = { placed: [...acc], total, dropped: [...dropped] };
      return;
    }
    const it = take[idx];
    for (let s = 0; s < SLOTS.length; s++) {
      if (used[s]) continue;
      const c = slotCost(fs, it, SLOTS[s]);
      if (!Number.isFinite(c.cost) || c.cost > 3) continue;
      used[s] = true;
      acc.push({ item: it, slot: SLOTS[s], ...c });
      perm(used, idx + 1, acc, dropped);
      acc.pop();
      used[s] = false;
    }
    dropped.push(it);
    perm(used, idx + 1, acc, dropped);
    dropped.pop();
  };
  perm([false, false, false, false], 0, [], []);
  const b = best as unknown as { placed: { item: EqItem; slot: SlotDef; freq: number; q: number; cost: number }[]; dropped: EqItem[] };
  return { placed: b.placed, overflow: [...b.dropped, ...ranked.slice(4)] };
}

// ---------------------------------------------------------------------------------------------
// Calibration against the reference renderer

/** Reference compressor GR (mean over active blocks) = the gain the reference renderer applies. */
function referenceCompMeanGr(pre: Float32Array[], fs: number, s: Extract<Stage, { type: "compressor" }>): number {
  const probe: Stage = { ...s, makeupDb: { ...s.makeupDb, value: 0 }, mix: { ...s.mix, value: 1 } };
  const out = renderChain([probe], pre, fs);
  const mask = activeBlocks(pre);
  const n = pre[0].length;
  let sum = 0, cnt = 0;
  for (let b = 0; b < mask.length; b++) {
    if (!mask[b]) continue;
    let ei = 0, eo = 0;
    const end = Math.min(n, (b + 1) * DETECTION_BLOCK);
    for (let c = 0; c < pre.length; c++) for (let i = b * DETECTION_BLOCK; i < end; i++) { ei += pre[c][i] ** 2; eo += out[c][i] ** 2; }
    if (ei > 0) { sum += -10 * Math.log10(Math.max(eo, 1e-30) / ei); cnt++; }
  }
  return cnt ? sum / cnt : 0;
}

/**
 * Replica of the reference renderer's dynamic-band gain (render/chain.ts applyDynamicBand +
 * blockGains): returns per-block GR in dB (>= 0). Pinned against renderChain by test.
 */
export function referenceDynBandGr(pre: Float32Array[], fs: number, freq: number, q: number, thr: number, range: number, attackMs: number, releaseMs: number): Float64Array {
  const mono = monoAverage(pre);
  const nyq = (fs / 2) * 0.95;
  const f = Math.min(Math.max(freq, 20), nyq);
  const band = processBiquad(mono, designBandpass(fs, f, Math.max(q, 0.3)));
  const bandMono = monoAverage([Float32Array.from(band)]);
  const nBlocks = Math.ceil(bandMono.length / DETECTION_BLOCK);
  const out = new Float64Array(nBlocks);
  const aA = Math.exp(-DETECTION_BLOCK / Math.max(1, (attackMs / 1000) * fs));
  const aR = Math.exp(-DETECTION_BLOCK / Math.max(1, (releaseMs / 1000) * fs));
  let env = 0;
  for (let b = 0; b < nBlocks; b++) {
    let peak = 0;
    const end = Math.min(bandMono.length, (b + 1) * DETECTION_BLOCK);
    for (let i = b * DETECTION_BLOCK; i < end; i++) { const a = Math.abs(bandMono[i]); if (a > peak) peak = a; }
    const a = peak > env ? aA : aR;
    env = a * env + (1 - a) * peak;
    out[b] = Math.min(range, Math.max(0, 20 * Math.log10(Math.max(env, 1e-12)) - thr));
  }
  return out;
}

function meanOver(values: ArrayLike<number>, mask: Uint8Array): number {
  let s = 0, c = 0;
  for (let b = 0; b < mask.length && b < values.length; b++) if (mask[b]) { s += Math.abs(values[b]); c++; }
  return c ? s / c : 0;
}

const COMP_TYPE: Record<Extract<Stage, { type: "compressor" }>["character"], { idx: number; type: OverlayCompType }> = {
  clean: { idx: 0, type: "vca" }, vca: { idx: 0, type: "vca" }, fet: { idx: 1, type: "fet" }, opto: { idx: 2, type: "opto" }, "vari-mu": { idx: 3, type: "varimu" },
};

interface CompMapping { params: Record<string, number | boolean>; notes: string[]; calibrated: boolean; refMeanGr?: number; twinMeanGr?: number }

/**
 * Map one compressor stage onto Channel Strip params. Ratio/knee/attack/release are divided by the
 * plugin's internal per-type scalings so the EFFECTIVE values equal the plan's; the threshold is
 * solved on the twin so mean gain reduction matches the reference render of the same input.
 */
function mapCompressor(
  s: Extract<Stage, { type: "compressor" }>, pre: Float32Array[] | null, fs: number,
  ranges: { thr: [number, number]; ratio: [number, number]; atk: [number, number]; rel: [number, number]; knee: [number, number] | null },
): CompMapping {
  const t = COMP_TYPE[s.character];
  const notes: string[] = [];
  const want = { ratio: s.ratio.value, knee: s.kneeDb.value, atk: s.attackMs.value, rel: s.releaseMs.value };
  const ratio = clamp(want.ratio / RATIO_SCALE[t.type], ranges.ratio[0], ranges.ratio[1]);
  const atk = clamp(want.atk / ATTACK_SCALE[t.type], ranges.atk[0], ranges.atk[1]);
  const rel = clamp(want.rel / RELEASE_SCALE[t.type], ranges.rel[0], ranges.rel[1]);
  const knee = ranges.knee ? clamp(want.knee / KNEE_SCALE[t.type], ranges.knee[0], ranges.knee[1]) : 6;
  const eff = { ratio: ratio * RATIO_SCALE[t.type], knee: knee * KNEE_SCALE[t.type], atk: atk * ATTACK_SCALE[t.type], rel: rel * RELEASE_SCALE[t.type] };
  if (Math.abs(eff.ratio - want.ratio) > 0.05) notes.push(`ratio ${want.ratio}:1 realised as ${r2(eff.ratio)}:1 (param range)`);
  if (ranges.knee && Math.abs(eff.knee - want.knee) > 0.25) notes.push(`knee ${want.knee} dB realised as ${r2(eff.knee)} dB (${s.character} scales knee ×${KNEE_SCALE[t.type]}, param max ${ranges.knee[1]})`);
  if (!ranges.knee && Math.abs(6 * KNEE_SCALE[t.type] - want.knee) > 0.25) notes.push(`knee not a parameter here; fixed 6 dB vs plan ${want.knee} dB`);
  if (Math.abs(eff.atk - want.atk) > 0.05) notes.push(`attack ${want.atk} ms realised as ${r2(eff.atk)} ms`);
  if (Math.abs(eff.rel - want.rel) > 0.5) notes.push(`release ${r2(want.rel)} ms realised as ${r2(eff.rel)} ms`);
  if (t.type === "opto" || t.type === "varimu") notes.push(`${t.type}: release is program-dependent in the plugin (stretches with GR)`);
  let thr = clamp(s.thresholdDb.value, ranges.thr[0], ranges.thr[1]);
  let calibrated = false;
  let refMeanGr: number | undefined, twinMeanGr: number | undefined;
  if (pre) {
    const mask = activeBlocks(pre);
    // Thresholds are gain-covariant (all detector stages are linear before the log), so when the
    // stage barely acts on this material, calibrate at a probe gain and carry the threshold OFFSET.
    let probe = 0;
    let x = pre;
    refMeanGr = referenceCompMeanGr(x, fs, s);
    while (refMeanGr < 0.5 && probe < 30) {
      probe += 6;
      const g = dbToLin(probe);
      x = pre.map((c) => c.map((v) => v * g));
      refMeanGr = referenceCompMeanGr(x, fs, s);
    }
    const probeIn = x;
    const twinAt = (th: number) => meanBlockGrDb(overlayCompressorGr(probeIn, fs, {
      thresholdDb: th, ratio, attackMs: atk, releaseMs: rel, kneeDb: knee, sidechainHpfHz: 20, type: t.type, holdMs: 0, rangeDb: 60, autoRelease: false,
    }), mask);
    const sol = bisectDecreasing(twinAt, refMeanGr, ranges.thr[0] - 30, ranges.thr[1] + 30, 0.05);
    thr = clamp(sol.x, ranges.thr[0], ranges.thr[1]);
    twinMeanGr = sol.value;
    calibrated = true;
    if (probe > 0) notes.push(`stage barely acts on this material (reference GR < 0.5 dB); threshold offset calibrated at a +${probe} dB probe`);
    if (thr !== sol.x || sol.clamped) notes.push(`threshold ${r2(sol.x)} dB is outside the plugin range [${ranges.thr[0]}, ${ranges.thr[1]}]; clamped`);
  } else {
    notes.push("threshold copied, not calibrated (no source audio passed) — detectors differ, expect a different amount of gain reduction");
  }
  return {
    params: { thr: r2(thr), ratio: r2(ratio), atk: r2(atk), rel: r2(rel), knee: r2(knee), typeIdx: t.idx, makeup: r2(clamp(s.makeupDb.value, -12, 24)), mix: r2(clamp(s.mix.value, 0, 1)) },
    notes, calibrated, refMeanGr, twinMeanGr,
  };
}

/** Solve the Overlay dyn-band threshold so its mean band cut equals the reference renderer's. */
function calibrateDynBand(
  pre: Float32Array[], fs: number, item: { freq: number; q: number; thr: number; range: number; atk: number; rel: number; refQ: number; refAtk: number; refRel: number; refThr: number },
  overlay: { freq: number; q: number; atk: number; rel: number },
): { thr: number; ref: number; twin: number; clamped: boolean; probe: number } {
  const mask = activeBlocks(pre);
  const refAt = (x: Float32Array[]) => meanOver(referenceDynBandGr(x, fs, item.freq, item.refQ, item.refThr, item.range, item.refAtk, item.refRel), mask);
  let probe = 0;
  let x = pre;
  let ref = refAt(x);
  while (ref < Math.min(0.5, item.range / 4) && probe < 30) {
    probe += 6;
    const g = dbToLin(probe);
    x = pre.map((c) => c.map((v) => v * g));
    ref = refAt(x);
  }
  const probeIn = x;
  const twinAt = (th: number) => meanBlockGrDb(overlayDynBandGain(probeIn, fs, { freq: overlay.freq, q: overlay.q, thresholdDb: th, rangeDb: item.range, attackMs: overlay.atk, releaseMs: overlay.rel }), mask);
  const sol = bisectDecreasing(twinAt, ref, -78, 30, 0.03);
  // threshold offset carries back to unity gain (gain-covariant detectors)
  const thr = clamp(sol.x, -48, 0);
  return { thr, ref, twin: sol.value, clamped: sol.clamped || thr !== sol.x, probe };
}

// ---------------------------------------------------------------------------------------------
// Strip builder

class StripBuilder {
  params: Record<string, number | boolean> = {};
  order: ("EQ" | "Dynamics" | "Saturation")[] = [];
  fromStages: number[] = [];
  eqItems: EqItem[] = [];
  hasHpf = false;
  hasLpf = false;
  lastClass: "EQ" | "Dynamics" | "Saturation" | null = null;
  /** Dynamic bands waiting for calibration (need their slot's freq/Q first). */
  pending: { item: EqItem; pre: Float32Array[] | null }[] = [];
  purpose: string;
  constructor(purpose: string) { this.purpose = purpose; }
  canTake(cls: "EQ" | "Dynamics" | "Saturation", stage: Stage): boolean {
    if (cls === "EQ") {
      if (this.order.includes("EQ") && this.lastClass !== "EQ") return false;
      if (stage.type === "filter" && ((stage.mode === "highpass" && this.hasHpf) || (stage.mode === "lowpass" && this.hasLpf))) return false;
      return true;
    }
    return !this.order.includes(cls);
  }
  use(cls: "EQ" | "Dynamics" | "Saturation", idx: number) {
    if (!this.order.includes(cls)) this.order.push(cls);
    this.lastClass = cls;
    this.fromStages.push(idx);
  }
  empty() { return this.fromStages.length === 0 && Object.keys(this.params).length === 0; }
}

function stageClass(s: Stage): "EQ" | "Dynamics" | "Saturation" | null {
  if (s.type === "filter" || s.type === "eq" || s.type === "deesser" || s.type === "dyneq") return "EQ";
  if (s.type === "compressor") return "Dynamics";
  if (s.type === "saturation") return "Saturation";
  return null;
}

const SAT_MODE: Record<Extract<Stage, { type: "saturation" }>["model"], { idx: number; exact: boolean }> = {
  tape: { idx: 0, exact: true }, tube: { idx: 1, exact: true }, softclip: { idx: 2, exact: false }, transformer: { idx: 0, exact: false },
};

interface ChainMapResult { inserts: OverlayInstance[]; notes: OverlayNote[]; gaps: OverlayGap[]; calibrated: boolean }

/**
 * Map a Stage[] (track or bus) to a sequence of Overlay inserts, walking the reference render
 * alongside so every dynamic stage is calibrated on the exact signal it will see.
 */
function mapChain(where: string, chain: Stage[], input: Float32Array[] | null, fs: number, keys: KeySources | undefined): ChainMapResult {
  const inserts: OverlayInstance[] = [];
  const notes: OverlayNote[] = [];
  const gaps: OverlayGap[] = [];
  let calibrated = input !== null;
  let cur = input;
  let strip = new StripBuilder(`${where} strip 1`);
  const flushStrip = () => {
    if (strip.empty()) return;
    finalizeStrip(strip, fs, where, notes, inserts, gaps);
    strip = new StripBuilder(`${where} strip ${inserts.filter((i) => i.plugin === "OverlayChannelStrip").length + 1}`);
  };

  chain.forEach((s, idx) => {
    const pre = cur;
    const cls = stageClass(s);
    if (cls && !strip.canTake(cls, s)) flushStrip();
    switch (s.type) {
      case "trim": {
        const g = clamp(s.gainDb.value, -24, 24);
        strip.params["input"] = r2(((strip.params["input"] as number) ?? 0) + g);
        strip.fromStages.push(idx);
        if (g !== s.gainDb.value) notes.push({ where, stage: `${idx}:trim`, detail: `trim ${r2(s.gainDb.value)} dB clamped to ±24 dB`, errorDb: Math.abs(g - s.gainDb.value) });
        break;
      }
      case "filter": {
        strip.use("EQ", idx);
        const hp = s.mode === "highpass";
        const [lo, hi] = hp ? [16, 350] : [1000, 20000];
        const f = clamp(s.freq.value, lo, hi);
        strip.params[hp ? "hpfOn" : "lpfOn"] = true;
        strip.params[hp ? "hpfFreq" : "lpfFreq"] = r2(f);
        strip.params[hp ? "hpfSlope" : "lpfSlope"] = s.slope === 24 ? 1 : 0;
        if (hp) strip.hasHpf = true; else strip.hasLpf = true;
        if (f !== s.freq.value) notes.push({ where, stage: `${idx}:filter`, detail: `${s.mode} ${r2(s.freq.value)} Hz clamped to ${f} Hz` });
        if (s.slope === 24) notes.push({ where, stage: `${idx}:filter`, detail: "24 dB/oct: plugin uses a Butterworth pair (-3 dB at fc); the reference renderer cascades two Q 0.707 sections (-6 dB at fc)" });
        break;
      }
      case "eq":
        strip.use("EQ", idx);
        for (const b of s.bands) {
          const g = clamp(b.gainDb.value, -18, 18);
          strip.eqItems.push({ stageIndex: idx, kind: "static", type: b.type, freq: b.freq.value, q: b.q.value, gainDb: g, label: `eq ${Math.round(b.freq.value)} Hz` });
          if (g !== b.gainDb.value) notes.push({ where, stage: `${idx}:eq`, detail: `static gain ${r2(b.gainDb.value)} dB clamped to ±18 dB`, errorDb: Math.abs(g - b.gainDb.value) });
        }
        break;
      case "deesser":
      case "dyneq": {
        strip.use("EQ", idx);
        const refQ = s.type === "deesser" ? 1 : s.q.value;
        const refAtk = s.type === "deesser" ? 1 : 5;
        const refRel = s.type === "deesser" ? 60 : 100;
        strip.eqItems.push({
          stageIndex: idx, kind: "dynamic", type: "peak", freq: s.freq.value, q: refQ, gainDb: 0,
          dynThreshDb: s.thresholdDb.value, dynRangeDb: Math.abs(s.rangeDb.value), dynAtkMs: refAtk, dynRelMs: refRel,
          label: s.type,
        });
        // calibration happens in finalizeStrip once the slot (and its Q/freq) is known
        strip.pending.push({ item: strip.eqItems[strip.eqItems.length - 1], pre });
        break;
      }
      case "compressor": {
        strip.use("Dynamics", idx);
        const m = mapCompressor(s, pre, fs, { thr: [-48, 6], ratio: [1, 20], atk: [0.1, 120], rel: [10, 1000], knee: [0, 24] });
        Object.assign(strip.params, {
          compOn: true, compType: m.params.typeIdx, compThresh: m.params.thr, compRatio: m.params.ratio, compAttack: m.params.atk,
          compRelease: m.params.rel, compKnee: m.params.knee, compMakeup: m.params.makeup, compMix: m.params.mix,
          scHpf: 20, compLook: 0, compHold: 0, compRange: 60, compAmount: 1, compAutoRel: false, compAutoGain: false,
        });
        for (const d of m.notes) notes.push({ where, stage: `${idx}:compressor`, detail: d });
        if (m.calibrated) notes.push({ where, stage: `${idx}:compressor`, detail: `threshold calibrated on the plugin twin: mean GR ${r2(m.twinMeanGr ?? 0)} dB vs reference ${r2(m.refMeanGr ?? 0)} dB`, errorDb: Math.abs((m.twinMeanGr ?? 0) - (m.refMeanGr ?? 0)) });
        break;
      }
      case "saturation": {
        strip.use("Saturation", idx);
        const sm = SAT_MODE[s.model];
        Object.assign(strip.params, { satOn: true, satMode: sm.idx, satDrive: r2(clamp(s.driveDb.value, 0, 24)), satMix: r2(clamp(s.mix.value, 0, 1)), satBias: 0, satTone: 0, satOversample: true, satOutput: 0 });
        if (!sm.exact) notes.push({ where, stage: `${idx}:saturation`, detail: `${s.model} has no exact Overlay mode; using ${["Tape", "Tube", "Diode"][sm.idx]}` });
        notes.push({ where, stage: `${idx}:saturation`, detail: "saturator transfer curve differs from the reference tanh; level not calibrated — re-measure after bounce" });
        break;
      }
      case "width":
        strip.params["width"] = r2(clamp(s.amount.value, 0, 2));
        strip.fromStages.push(idx);
        break;
      case "lofi": {
        flushStrip();
        // Overlay Lo-Fi Digital: holdMax = int(1 + rateAmt*fs/1200); levels = 2^max(1, 16 - bitAmt*14);
        // rateAmt = digitalRate*(1-balance), bitAmt = digitalBits*balance. Balance 0.5 lets both act.
        const hold = Math.max(1, Math.round(fs / Math.max(100, s.sampleRateHz.value)));
        const rateAmt = ((hold - 1) * 1200) / fs;
        const bitAmt = clamp((16 - s.bits.value) / 14, 0, 1);
        const balance = 0.5;
        const digitalRate = clamp(rateAmt / (1 - balance), 0, 1);
        const digitalBits = clamp(bitAmt / balance, 0, 1);
        const achievedHold = Math.floor(1 + digitalRate * (1 - balance) * (fs / 1200));
        inserts.push({
          plugin: "OverlayRetroColor", purpose: `${where} lo-fi`, fromStages: [idx],
          params: { noiseOn: false, wobbleOn: false, distortOn: false, spaceOn: false, magneticOn: false, digitalOn: true, digitalRate: r2(digitalRate), digitalBits: r2(digitalBits), digitalBalance: balance, digitalSmooth: 0, digitalMix: r2(clamp(s.mix.value, 0, 1)), magnitude: 1, flux: 0, tone: 0, width: 1, output: 0 },
        });
        notes.push({ where, stage: `${idx}:lofi`, detail: `sample-rate reduction ${s.sampleRateHz.value} Hz realised as ${Math.round(fs / achievedHold)} Hz (integer hold ${achievedHold} at ${fs} Hz)` });
        break;
      }
      case "duck":
        gaps.push({
          where, stage: `${idx}:duck`,
          reason: "no plugin sidechain: Overlay Channel Strip is stereo in/out only",
          fix: "in the app, buildHostSession realises it with the host's track ducker when the key is a drum-machine channel; other keys need a Channel Strip sidechain bus",
          workaround: "none faithful for a non-drum key — the track stays un-ducked; automix still keeps the plan's fader",
        });
        break;
      case "transient":
        gaps.push({ where, stage: `${idx}:transient`, reason: "no transient shaper in Overlay FX", fix: "add attack/sustain transient module (envelope-difference design) to Channel Strip or a new Overlay Transient plugin" });
        break;
      case "limiter":
        gaps.push({ where, stage: `${idx}:limiter`, reason: "limiter inside a track/bus chain has no Channel Strip equivalent", fix: "use Overlay Master's maximizer on that bus" });
        break;
    }
    if (input && pre) cur = renderChain([s], pre, fs, keys);
  });
  flushStrip();
  return { inserts, notes, gaps, calibrated };
}

function finalizeStrip(strip: StripBuilder, fs: number, where: string, notes: OverlayNote[], inserts: OverlayInstance[], gaps: OverlayGap[]): void {
  const pending = strip.pending;
  let items = strip.eqItems;
  const emitted: OverlayInstance[] = [];
  let first = true;
  while (first || items.length) {
    const params: Record<string, number | boolean> = first ? { ...strip.params } : {};
    const { placed, overflow } = assignSlots(fs, items);
    let dynTimes: { atk: number; rel: number } | null = null;
    if (placed.length) params["eqOn"] = true;
    for (const p of placed) {
      const key = p.slot.name;
      params[`${key}Freq`] = r2(p.freq);
      if (key === "lmf" || key === "hmf") params[`${key}Q`] = r2(p.q);
      params[`${key}Shape`] = SHAPE_INDEX[p.item.type];
      params[`${key}Slope`] = 0;
      if (p.item.kind === "static") {
        params[`${key}Gain`] = r2(p.item.gainDb);
        params[`${key}DynOn`] = false;
      } else {
        params[`${key}Gain`] = 0;
        params[`${key}DynOn`] = true;
        params[`${key}DynRange`] = r2(clamp(p.item.dynRangeDb ?? 6, 0, 18)); // positive = dynamic cut in Overlay
        if (!dynTimes) dynTimes = { atk: p.item.dynAtkMs ?? 10, rel: p.item.dynRelMs ?? 120 };
        else if (dynTimes.atk !== p.item.dynAtkMs || dynTimes.rel !== p.item.dynRelMs)
          notes.push({ where, stage: `${p.item.stageIndex}:${p.item.label}`, detail: `dynamic bands share attack/release in the Channel Strip; using ${dynTimes.atk}/${dynTimes.rel} ms instead of ${p.item.dynAtkMs}/${p.item.dynRelMs} ms` });
        const pend = pending.find((x) => x.item === p.item);
        const atk = clamp(dynTimes.atk, 0.5, 100), rel = clamp(dynTimes.rel, 10, 1000);
        if (pend?.pre) {
          const cal = calibrateDynBand(pend.pre, fs,
            { freq: p.item.freq, q: p.item.q, thr: p.item.dynThreshDb ?? -20, range: p.item.dynRangeDb ?? 6, atk, rel, refQ: p.item.q, refAtk: p.item.dynAtkMs ?? 1, refRel: p.item.dynRelMs ?? 60, refThr: p.item.dynThreshDb ?? -20 },
            { freq: p.freq, q: p.q, atk, rel });
          params[`${key}DynThresh`] = r2(cal.thr);
          notes.push({ where, stage: `${p.item.stageIndex}:${p.item.label}`, detail: `threshold calibrated on the plugin twin: mean band cut ${r2(cal.twin)} dB vs reference ${r2(cal.ref)} dB${cal.probe ? ` (at a +${cal.probe} dB probe — the band barely acts on this material)` : ""}${cal.clamped ? " (hit range limit)" : ""}`, errorDb: Math.abs(cal.twin - cal.ref) });
        } else {
          params[`${key}DynThresh`] = r2(clamp(p.item.dynThreshDb ?? -20, -48, 0));
        }
      }
      if (p.cost > 0.05) notes.push({ where, stage: `${p.item.stageIndex}:${p.item.label}`, detail: `placed in ${key} band (freq ${r2(p.freq)} Hz, Q ${r2(p.q)}); response error ${r2(p.cost)} dB RMS`, errorDb: p.cost });
    }
    if (dynTimes) { params["dynAtk"] = clamp(dynTimes.atk, 0.5, 100); params["dynRel"] = clamp(dynTimes.rel, 10, 1000); }
    const order = first ? strip.order : ["EQ", "Dynamics", "Saturation"];
    const fullOrder = [...order, ...(["EQ", "Dynamics", "Saturation"] as const).filter((x) => !order.includes(x))];
    emitted.push({
      plugin: "OverlayChannelStrip",
      purpose: first ? strip.purpose : `${strip.purpose} (EQ overflow)`,
      fromStages: first ? strip.fromStages : [...new Set(items.map((i) => i.stageIndex))],
      params,
      state: { chainOrder: fullOrder.join(",") },
    });
    if (overflow.length === items.length && !placed.length && items.length) {
      for (const it of items) gaps.push({ where, stage: `${it.stageIndex}:${it.label}`, reason: `band at ${r2(it.freq)} Hz cannot be placed in any Channel Strip band`, fix: "widen band ranges (low ≥ 20 Hz, high ≤ 20 kHz) or expose Q on low/high bands" });
      break;
    }
    items = overflow;
    first = false;
  }
  // Overflow strips hold static bands that sit BEFORE the dynamics in the plan: put them first.
  inserts.push(...emitted.slice(1), emitted[0]);
  if (emitted.length > 1) notes.push({ where, stage: "eq", detail: `${emitted.length - 1} extra Channel Strip(s) for EQ bands beyond the 4 slots, placed before the main strip` });
}

// ---------------------------------------------------------------------------------------------
// Returns

const DIVISIONS: [number, number][] = [[0.125, 0], [1 / 6, 1], [0.25, 2], [1 / 3, 3], [0.5, 4], [2 / 3, 5], [1, 6], [2, 7], [4, 8]];

function returnInstance(fx: MixPlan["fx"][number], bpm: number, irPath: string): { inst: OverlayInstance; notes: string[] } {
  const hp = fx.chain.find((s) => s.type === "filter" && s.mode === "highpass") as Extract<Stage, { type: "filter" }> | undefined;
  const lp = fx.chain.find((s) => s.type === "filter" && s.mode === "lowpass") as Extract<Stage, { type: "filter" }> | undefined;
  const notes: string[] = [];
  if (fx.kind === "delay") {
    const beats = fx.params["beats"] ?? ((fx.params["timeSec"] ?? 0.375) * bpm) / 60;
    const div = DIVISIONS.find(([b]) => Math.abs(b - beats) < 1e-6);
    const params: Record<string, number | boolean> = {
      mode: 0, style: 0, feedback: 0.35, drive: 0, age: 0, modDepth: 0, diffusion: 0, duck: 0, width: 1,
      lowCut: r2(clamp(hp?.freq.value ?? 20, 20, 1000)), highCut: r2(clamp(lp?.freq.value ?? 20000, 1000, 20000)),
      mix: 1, output: r2(linToDb(0.6)),
    };
    if (div) { params["sync"] = true; params["division"] = div[1]; }
    else { params["sync"] = false; params["timeMs"] = r2(clamp((beats * 60000) / bpm, 1, 2000)); notes.push(`${beats} beats is not a sync division; free time used`); }
    notes.push("Overlay Delay filters sit in the feedback loop; the reference filters only the return — later echoes get darker/thinner in the plugin");
    return { inst: { plugin: "OverlayDelay", purpose: `return ${fx.name}`, fromStages: [], params }, notes };
  }
  const params: Record<string, number | boolean> = {
    irLength: 100, reverseIr: false, normalise: false, quality: 1,
    predelay: r2(clamp(fx.params["predelayMs"] ?? 0, 0, 250)),
    lowCut: r2(clamp(hp?.freq.value ?? 20, 20, 1000)), highCut: r2(clamp(lp?.freq.value ?? 20000, 1000, 20000)),
    tilt: 0, width: 1, modRate: 0.3, modDepth: 0, mix: 1, output: 0,
  };
  notes.push("IR is the reference reverb's own impulse response (exact tail); normalise off so levels carry over");
  return { inst: { plugin: "OverlayReverb", purpose: `return ${fx.name}`, fromStages: [], params, state: { irPath } }, notes };
}

/** Impulse response of the reference reverb (render/fx.ts smallReverb is LTI). */
export function referenceReverbIr(fs: number, seconds = 3): Float32Array[] {
  const x = new Float32Array(Math.round(fs * seconds));
  x[0] = 1;
  const [l, r] = smallReverb(x, fs);
  return [l, r];
}

// ---------------------------------------------------------------------------------------------

/** FNV-1a (32-bit) as 8 hex digits: names a file by its content. Not a security boundary. */
function fnv1a32(text: string): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) {
    h ^= text.charCodeAt(i);
    h = Math.imul(h, 0x01000193) >>> 0;
  }
  return h.toString(16).padStart(8, "0");
}

export function mapToOverlay(
  planOrResult: MixPlan | AutomixResult,
  sources: Map<string, Float32Array[]> | null = null,
  opts: OverlayAdapterOptions = {},
): OverlaySession {
  const plan: MixPlan = "plan" in planOrResult ? planOrResult.plan : planOrResult;
  const fs = plan.sampleRate;
  const busSubmix = { ...DEFAULT_BUS_SUBMIX, ...(opts.busSubmix ?? {}) };
  const approximations: OverlayNote[] = [];
  const gaps: OverlayGap[] = [];
  const files: OverlayFile[] = [];
  const keys: KeySources | undefined = sources
    ? { monoByTrack: new Map([...sources.entries()].map(([id, ch]) => [id, monoAverage(ch)])) }
    : undefined;
  const rendered = sources ? renderMix(plan, sources, fs) : null;

  // Returns (plugin instances, reused per track when sends are emulated as inserts)
  const returns = new Map<string, { inst: OverlayInstance; fx: MixPlan["fx"][number] }>();
  for (const fx of plan.fx) {
    // A bare file name (the host writes the WAV where it wants and rewrites
    // irPath to the absolute path), named by content: a later automix run with
    // a different IR gets a new file instead of overwriting the one a saved
    // project already points at.
    const irFs = opts.irSampleRate && opts.irSampleRate > 0 ? opts.irSampleRate : fs;
    const irChannels = fx.kind === "reverb" ? referenceReverbIr(irFs) : null;
    const irPcm = irChannels ? encodePcm16Base64(irChannels) : "";
    const irPath = irChannels ? `${fx.name}-${fnv1a32(irPcm)}.wav` : `${fx.name}.wav`;
    const { inst, notes } = returnInstance(fx, plan.bpm, irPath);
    returns.set(fx.name, { inst, fx });
    for (const d of notes) approximations.push({ where: `return:${fx.name}`, stage: fx.kind, detail: d });
    if (irChannels) {
      files.push({
        path: irPath, kind: "impulse-response", sampleRate: irFs, channels: irChannels,
        pcm16: irPcm,
        note: `IR for ${fx.name}; the host writes this WAV next to the project and points Overlay Reverb's irPath at it`,
      });
    }
    const extra = fx.chain.filter((s) => s.type !== "filter");
    for (const s of extra) gaps.push({ where: `return:${fx.name}`, stage: s.type, reason: "return chain stage beyond HPF/LPF", fix: "add a Channel Strip on the return submix" });
  }
  if (!opts.hostSends && plan.fx.length) {
    gaps.push({
      where: "host", stage: "sends",
      reason: "tracks have no aux sends (only drum pads send, into submixes 1/2)",
      fix: "Track: add N post-fader sends → submix (AudioEngine::setChannelSend(track, submix, gain)); then returns live once on a submix",
      workaround: "each send is emulated as one insert (mix = s/(1+s), output = −20·log10(1−mix) on the wet-only output gain): wet exact, dry −20·log10(1+s) dB because the output gain cannot restore dry — recorded per send; two sends run in series, not parallel, and each reverb send costs its own instance (CPU)",
    });
  }

  // Channels
  const channels: OverlayChannel[] = [];
  let calibrated = sources !== null;
  for (const t of plan.tracks) {
    const src = sources?.get(t.trackId) ?? null;
    const m = mapChain(`track:${t.trackId}`, t.chain, src, fs, keys);
    calibrated = calibrated && m.calibrated;
    approximations.push(...m.notes);
    gaps.push(...m.gaps);
    const inserts = [...m.inserts];
    // Fader: host gain tops out at 1.5 (+3.52 dB); the rest goes into the last strip's output.
    const fader = t.faderDb.value;
    const hostDb = Math.min(fader, linToDb(HOST_GAIN_MAX));
    const rest = fader - hostDb;
    if (rest > 1e-6) {
      let strip = [...inserts].reverse().find((i) => i.plugin === "OverlayChannelStrip");
      if (!strip) { strip = { plugin: "OverlayChannelStrip", purpose: `track:${t.trackId} gain`, fromStages: [], params: {} }; inserts.push(strip); }
      const out = ((strip.params["output"] as number) ?? 0) + rest;
      strip.params["output"] = r2(clamp(out, -24, 24));
      approximations.push({ where: `track:${t.trackId}`, stage: "fader", detail: `fader ${r2(fader)} dB exceeds host max +3.52 dB; ${r2(rest)} dB moved into the Channel Strip output` });
    }
    const sendEmulation: OverlayChannel["sendEmulation"] = [];
    if (!opts.hostSends) {
      for (const snd of t.sends) {
        const ret = returns.get(snd.to);
        if (!ret) continue;
        const sDb = snd.gainDb.value + ret.fx.faderDb.value;
        const s = dbToLin(sDb);
        const mix = s / (1 + s);
        const outputDb = -linToDb(1 - mix);
        const inst: OverlayInstance = { ...ret.inst, purpose: `send→${snd.to} as insert`, params: { ...ret.inst.params, mix: r2(mix), output: r2(((ret.inst.params["output"] as number) ?? 0) + outputDb) } };
        inserts.push(inst);
        sendEmulation.push({ to: snd.to, sendDb: r2(sDb), mix: r2(mix), outputDb: r2(outputDb) });
        // The return's output gain is wet-only in both plugins, so it restores
        // the wet coefficient (m·g = s) but dry keeps (1−mix) = 1/(1+s).
        const dryLossDb = linToDb(1 - mix);
        approximations.push({ where: `track:${t.trackId}`, stage: `send:${snd.to}`, detail: `send as insert: wet level exact, dry ${r2(dryLossDb)} dB (output gain is wet-only)`, errorDb: -dryLossDb });
        approximations.push({ where: `track:${t.trackId}`, stage: `send:${snd.to}`, detail: "send taps a mono sum in the reference; the insert processes the stereo image" });
      }
      if (t.sends.length > 1) approximations.push({ where: `track:${t.trackId}`, stage: "sends", detail: `${t.sends.length} sends emulated in series (the later return also processes the earlier return's output)` });
    }
    channels.push({
      trackId: t.trackId,
      gainLinear: Math.round(dbToLin(hostDb) * 10000) / 10000,
      pan01: r2((clamp(t.pan.value, -1, 1) + 1) / 2),
      outputSubmix: busSubmix[t.bus] ?? -1,
      inserts,
      sendEmulation,
    });
  }

  // Buses → submixes (bus chains calibrated on the actual bus sums)
  const submixes: OverlaySubmix[] = [];
  for (const b of plan.buses) {
    let busIn: Float32Array[] | null = null;
    if (rendered) {
      const n = rendered.premaster[0].length;
      busIn = [new Float32Array(n), new Float32Array(n)];
      for (const t of plan.tracks) {
        if (t.bus !== b.name) continue;
        const img = rendered.perTrack.get(t.trackId);
        if (!img) continue;
        for (let i = 0; i < n; i++) { busIn[0][i] += img[0][i]; busIn[1][i] += img[1][i]; }
      }
    }
    const m = mapChain(`bus:${b.name}`, b.chain, busIn, fs, keys);
    approximations.push(...m.notes);
    gaps.push(...m.gaps);
    submixes.push({ index: busSubmix[b.name], bus: b.name, name: b.name, gainLinear: Math.round(dbToLin(Math.min(b.faderDb.value, linToDb(HOST_GAIN_MAX))) * 10000) / 10000, pan01: 0.5, inserts: m.inserts });
  }
  if (opts.hostSends) {
    const rs = opts.returnSubmix ?? { delay: 6, reverb: 7 };
    for (const [name, { inst, fx }] of returns) {
      submixes.push({ index: fx.kind === "delay" ? rs.delay : rs.reverb, bus: "return", name, gainLinear: Math.round(dbToLin(Math.min(fx.faderDb.value, 3.52)) * 10000) / 10000, pan01: 0.5, inserts: [inst] });
    }
  }

  // Master: drive strip (Overlay Master has no input gain) → Overlay Master (comp + maximizer)
  const masterInserts: OverlayInstance[] = [];
  const mParams: Record<string, number | boolean> = { eqOn: false, satOn: false, deqOn: false, imgOn: false, ditherOn: false, refMonitor: false, outputTrim: 0, dynOn: false, maxOn: false };
  plan.master.chain.forEach((s, idx) => {
    if (s.type === "compressor") {
      const m = mapCompressor(s, rendered ? rendered.premaster : null, fs, { thr: [-48, 6], ratio: [1, 10], atk: [1, 200], rel: [10, 1000], knee: null });
      Object.assign(mParams, { dynOn: true, dynThresh: m.params.thr, dynRatio: m.params.ratio, dynAttack: m.params.atk, dynRelease: m.params.rel, dynMakeup: m.params.makeup, dynLook: 0, dynRange: 60, dynAutoRel: false, dynAutoGain: false });
      if (m.params.typeIdx !== 0) m.notes.push("Overlay Master's compressor has no type selector (VCA); character not reproduced");
      if (m.params.mix !== 1) m.notes.push("Overlay Master's compressor has no parallel mix");
      for (const d of m.notes) approximations.push({ where: "master", stage: `${idx}:compressor`, detail: d });
      if (m.calibrated) approximations.push({ where: "master", stage: `${idx}:compressor`, detail: `threshold calibrated: mean GR ${r2(m.twinMeanGr ?? 0)} dB vs reference ${r2(m.refMeanGr ?? 0)} dB`, errorDb: Math.abs((m.twinMeanGr ?? 0) - (m.refMeanGr ?? 0)) });
    } else if (s.type === "limiter") {
      const drive = s.driveDb.value;
      masterInserts.push({ plugin: "OverlayChannelStrip", purpose: "master drive (Overlay Master has no input gain)", fromStages: [idx], params: { input: 0, output: r2(clamp(drive, -24, 24)), eqOn: false, compOn: false, satOn: false, hpfOn: false, lpfOn: false } });
      Object.assign(mParams, { maxOn: true, maxCeiling: r2(clamp(s.ceilingDbtp.value, -3, 0)), maxThresh: r2(clamp(s.ceilingDbtp.value, -24, 0)), maxRelease: r2(clamp(s.releaseMs.value, 10, 500)), maxOversample: 1 });
      gaps.push({ where: "master", stage: `${idx}:limiter`, reason: "Overlay Master maximizer has no input drive", fix: "add 'Drive' (0..24 dB, pre-maximizer) to Overlay Master", workaround: "Channel Strip before Overlay Master with output = drive" });
      approximations.push({ where: "master", stage: `${idx}:limiter`, detail: "maximizer (oversampled true-peak, soft knee) ≠ reference tanh limiter: final LUFS must be re-measured on a host bounce (Loudness.cpp) and drive corrected — see correctDrive()" });
    } else if (s.type !== "trim") {
      gaps.push({ where: "master", stage: `${idx}:${s.type}`, reason: "master stage not mapped", fix: "extend the Overlay adapter" });
    }
  });
  masterInserts.push({ plugin: "OverlayMaster", purpose: "master", fromStages: plan.master.chain.map((_, i) => i), params: mParams });

  return {
    schema: "chordstudio.overlay-session/v1",
    planProfile: plan.profile,
    sampleRate: fs,
    channels,
    submixes,
    master: { inserts: masterInserts, hostMasterGain: 1.0 },
    files,
    calibrated,
    approximations,
    gaps: dedupeGaps(gaps),
  };
}

function dedupeGaps(gaps: OverlayGap[]): OverlayGap[] {
  const seen = new Set<string>();
  return gaps.filter((g) => { const k = `${g.where}|${g.stage}|${g.reason}`; if (seen.has(k)) return false; seen.add(k); return true; });
}

/**
 * Closed loop on the real DSP: after the host bounces the mix and measures it with its BS.1770
 * meter, feed the reading back; returns the updated drive strip output (dB).
 */
export function correctDrive(session: OverlaySession, measuredLufs: number, targetLufs: number): number {
  const drive = session.master.inserts.find((i) => i.purpose.startsWith("master drive"));
  if (!drive) throw new Error("session has no master drive strip");
  const next = clamp(((drive.params["output"] as number) ?? 0) + (targetLufs - measuredLufs), -24, 24);
  drive.params["output"] = r2(next);
  return next;
}
export const __test = { mapCompressor, assignSlots };
