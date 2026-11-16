// Rules 5-7: de-ess, compression (threshold solved from p95 envelope),
// sidechain duck for 808/bass keyed from the kick.
import type { Decision, Stage, TrackRole } from "../../plan/schema.js";
import { lfRatio, type TrackFeatures } from "../../analysis/features.js";
import type { StyleProfile } from "../../profiles/types.js";
import { clamp, compKeys, db, decision, hz, ms, noteToMs, provFor } from "./common.js";
import { designBandpass, processBiquad } from "../../dsp/biquad.js";
import { monoAverage } from "../../dsp/channels.js";
import { activeBlockMask, blockPeakEnvelopeDb, staticCurve } from "../../render/chain.js";

const VOCAL_ROLES: TrackRole[] = ["leadVocal", "rapVocal", "bgVocal", "adlib"];

export function deesserStages(
  f: TrackFeatures,
  role: TrackRole,
  profile: StyleProfile,
  bpm: number,
  sampleRate: number,
): { stages: Stage[]; decisions: Decision[] } {
  void bpm;
  if (!VOCAL_ROLES.includes(role)) return { stages: [], decisions: [] };
  // The sibilance band must be representable: skip de-essing at low rates.
  const maxF = Math.min(10000, sampleRate * 0.45);
  if (maxF < 4500) {
    return {
      stages: [],
      decisions: [decision("de-ess", `skipped (sibilance band above Nyquist at ${sampleRate} Hz)`, f.trackId)],
    };
  }
  const freq = clamp(f.sibilancePeakHz, 4500, maxF);
  const mk = (threshold: number, tag: string): Stage => ({
    type: "deesser",
    freq: hz(freq, {
      kind: "measured",
      detail: `sibilance peak ${f.sibilancePeakHz} Hz clamped to 4.5-10 kHz`,
    }),
    thresholdDb: db(threshold, {
      kind: "measured",
      detail: `90th percentile of ${tag} envelope`,
    }),
    rangeDb: db(
      profile.deessRangeDb,
      provFor(profile, ["deess.range", "deess.*"], { kind: "handtuned", note: "de-ess range" }),
      "dB",
    ),
  });
  const stages: Stage[] = [mk(f.sibBandP90Db, "sibilance-band")];
  const decisions: Decision[] = [
    decision("de-ess", `${freq} Hz, threshold ${f.sibBandP90Db.toFixed(1)} dBFS (band p90)`, f.trackId),
  ];
  if (profile.secondDeesser) {
    stages.push(mk(f.sibBandP90Db + 2, "sibilance-band (post-comp)"));
    decisions.push(decision("de-ess", "second post-compressor de-esser", f.trackId));
  }
  return { stages, decisions };
}

const RELEASE_CLAMP: Record<string, [number, number]> = {
  clean: [20, 400],
  fet: [10, 200],
  opto: [50, 800],
  vca: [20, 400],
  "vari-mu": [50, 1000],
};

export function compressorStage(
  f: TrackFeatures,
  role: TrackRole,
  profile: StyleProfile,
  bpm: number,
): { stage: Stage | null; decisions: Decision[] } {
  if (f.silent) return { stage: null, decisions: [] };
  if (role === "fx") return { stage: null, decisions: [] };
  const spec = profile.compByRole[role] ?? profile.defaultComp;
  // Solve threshold so peak GR (at the 95th-pct envelope) equals target GR:
  // thr = p95 - targetGR / (1 - 1/ratio).
  const thr = f.envP95Db - spec.targetGrDb / (1 - 1 / spec.ratio);
  const release = clamp(
    noteToMs(spec.releaseNote, bpm),
    ...(RELEASE_CLAMP[spec.character] ?? [20, 400]),
  );
  const makeup = spec.targetGrDb * 0.7;
  const stage: Stage = {
    type: "compressor",
    thresholdDb: db(thr, {
      kind: "measured",
      detail: `p95 ${f.envP95Db.toFixed(1)} dBFS for ${spec.targetGrDb} dB peak GR at ${spec.ratio}:1`,
    }),
    ratio: { value: spec.ratio, prov: provFor(profile, compKeys(role, "ratio"), { kind: "handtuned", note: `${spec.character} ratio` }) },
    attackMs: ms(spec.attackMs, provFor(profile, compKeys(role, "attack", "attackMs"), { kind: "handtuned", note: `${spec.character} attack` })),
    releaseMs: ms(release, { kind: "rule", rule: `tempo-synced ${spec.releaseNote} at ${bpm} bpm, clamped` }),
    kneeDb: db(spec.kneeDb, provFor(profile, compKeys(role, "knee"), { kind: "handtuned", note: "knee" })),
    makeupDb: db(makeup, { kind: "rule", rule: "makeup 0.7 x target GR" }),
    mix: { value: spec.mix, prov: provFor(profile, [`comp.${role}.parallel`, "comp.parallel"], { kind: "handtuned", note: "parallel mix" }) },
    character: spec.character,
  };
  return {
    stage,
    decisions: [
      decision(
        "compression",
        `${spec.character} ${spec.ratio}:1 thr ${thr.toFixed(1)} dB rel ${release.toFixed(0)} ms (${spec.releaseNote})`,
        f.trackId,
      ),
    ],
  };
}

export interface DuckInput {
  trackId: string;
  role: TrackRole;
  features: TrackFeatures;
}

export function duckStage(
  self: DuckInput,
  kick: DuckInput | null,
  profile: StyleProfile,
  bpm: number,
): { stage: Stage | null; decisions: Decision[] } {
  if (self.role !== "808" && self.role !== "bass") return { stage: null, decisions: [] };
  if (!kick) return { stage: null, decisions: [] };
  // Both must carry overlapping 40-120 Hz energy (measured).
  const selfLf = lfRatio(self.features, 120);
  const kickLf = lfRatio(kick.features, 120);
  if (selfLf < 0.15 || kickLf < 0.15) {
    return {
      stage: null,
      decisions: [
        decision("sidechain", `no duck: LF overlap too small (self ${selfLf.toFixed(2)}, kick ${kickLf.toFixed(2)})`, self.trackId),
      ],
    };
  }
  const release = noteToMs("1/16", bpm);
  return {
    stage: {
      type: "duck",
      keyTrackId: kick.trackId,
      keyBand: [40, 150],
      depthDb: db(profile.duckDepthDb, provFor(profile, ["duck.depth", "duck.*"], { kind: "handtuned", note: "duck depth 2-6 dB" })),
      attackMs: ms(5, { kind: "rule", rule: "duck attack" }),
      releaseMs: ms(release, { kind: "rule", rule: "duck release 1/16 note" }),
    },
    decisions: [
      decision(
        "sidechain",
        `duck ${profile.duckDepthDb} dB from ${kick.trackId} (40-150 Hz key; bus-comp sidechain trick NOT applied to the key)`,
        self.trackId,
      ),
    ],
  };
}

/**
 * Solve every compressor threshold on the signal that actually reaches it (after trim/HPF/EQ/
 * de-ess in the assembled chain), through the reference renderer's own detector, so the p95 block
 * gain reduction equals the profile target. De-esser / dynamic-EQ thresholds are re-measured with the
 * renderer's own band detector on the chain signal (they were measured on the raw, untrimmed track
 * with a different detector, so e.g. the de-esser cut ~5.5 dB almost continuously).
 *
 * Before this pass, thresholds came from the raw, untrimmed 10 ms RMS envelope while the renderer
 * detects block peaks after trim — e.g. hats got ~8.5 dB mean GR for a 2 dB target and kick 0.2 dB.
 */
export function solveChainDynamics(
  chain: Stage[],
  source: Float32Array[],
  sampleRate: number,
  spec: { targetGrDb: number } | null,
  render: (stages: Stage[], input: Float32Array[]) => Float32Array[],
): { chain: Stage[]; decisions: Decision[]; achievedGrDb: number | null; rendered: Float32Array[] } {
  const out: Stage[] = [];
  const decisions: Decision[] = [];
  let cur = source;
  let achieved: number | null = null;
  for (const s of chain) {
    let st = s;
    if (s.type === "deesser" || s.type === "dyneq") {
      // Same intent as the feature-based rule (de-ess: act on the loudest 10% of sibilant moments;
      // dyneq: band p90 + 3 dB), but measured with the renderer's own detector on this signal.
      const isDe = s.type === "deesser";
      const env = dynBandEnvDb(cur, sampleRate, s.freq.value, isDe ? 1 : s.q.value, isDe ? 1 : 5, isDe ? 60 : 100);
      if (env.length) {
        const nth = out.filter((x) => x.type === "deesser").length;
        const thr = isDe ? pct(env, nth === 0 ? 0.9 : 0.95) : pct(env, 0.9) + 3;
        st = { ...s, thresholdDb: { value: Math.round(thr * 100) / 100, prov: { kind: "measured", detail: isDe ? `renderer band detector p${nth === 0 ? 90 : 95} on the chain signal` : "renderer band detector p90 + 3 dB on the chain signal" } } };
      }
    }
    if (s.type === "compressor" && spec) {
      const target = spec.targetGrDb;
      // The detector is threshold-independent, so the per-block envelope is
      // computed once and every candidate threshold is evaluated in closed form.
      // The old bisection rendered the compressor up to 30 times per track.
      const envDb = blockPeakEnvelopeDb(cur, s.attackMs.value, s.releaseMs.value, sampleRate);
      const active = activeBlockMask(cur);
      const p95At = (thr: number) => {
        const grs: number[] = [];
        for (let b = 0; b < envDb.length; b++) {
          if (!active[b]) continue;
          grs.push(-staticCurve(envDb[b], thr, s.ratio.value, s.kneeDb.value));
        }
        if (grs.length === 0) return 0;
        grs.sort((a, b) => a - b);
        return grs[Math.min(grs.length - 1, Math.floor(0.95 * (grs.length - 1)))];
      };
      let lo = -90, hi = 12;
      let thr = s.thresholdDb.value;
      let got = p95At(thr);
      for (let i = 0; i < 30 && Math.abs(got - target) > 0.1; i++) {
        if (got > target) lo = thr; else hi = thr;
        thr = (lo + hi) / 2;
        got = p95At(thr);
      }
      achieved = got;
      st = { ...s, thresholdDb: { value: Math.round(thr * 100) / 100, prov: { kind: "measured", detail: `solved on the chain signal: p95 block GR ${got.toFixed(2)} dB for target ${target} dB` } } };
      decisions.push(decision("compression", `threshold solved on-signal ${thr.toFixed(1)} dB → p95 GR ${got.toFixed(2)} dB (target ${target})`, undefined));
    }
    out.push(st);
    cur = render([st], cur);
  }
  return { chain: out, decisions, achievedGrDb: achieved, rendered: cur };
}

function pct(sorted: number[], p: number): number {
  return sorted[Math.min(sorted.length - 1, Math.max(0, Math.floor(p * (sorted.length - 1))))];
}

/** Sorted per-block envelope (dB) of the renderer's dynamic-band detector, active blocks only. */
function dynBandEnvDb(x: Float32Array[], fs: number, freq: number, q: number, attackMs: number, releaseMs: number): number[] {
  const B = 256;
  const mono = monoAverage(x);
  const f = Math.min(Math.max(freq, 20), (fs / 2) * 0.95);
  const band = processBiquad(mono, designBandpass(fs, f, Math.max(q, 0.3)));
  const aA = Math.exp(-B / Math.max(1, (attackMs / 1000) * fs));
  const aR = Math.exp(-B / Math.max(1, (releaseMs / 1000) * fs));
  const out: number[] = [];
  let env = 0;
  for (let b = 0; b * B < band.length; b++) {
    let peak = 0, e = 0;
    const end = Math.min(band.length, (b + 1) * B);
    for (let i = b * B; i < end; i++) { const a = Math.abs(band[i]); if (a > peak) peak = a; e += mono[i] * mono[i]; }
    const a = peak > env ? aA : aR;
    env = a * env + (1 - a) * peak;
    if (e / Math.max(1, end - b * B) > 1e-6) out.push(20 * Math.log10(Math.max(env, 1e-12)));
  }
  return out.sort((p, q2) => p - q2);
}
