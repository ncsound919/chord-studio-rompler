import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import type { Stage } from "../plan/schema.js";
import { renderChain, DETECTION_BLOCK } from "../render/chain.js";
import { smallReverb } from "../render/fx.js";
import { designBandpass, processBiquad } from "../dsp/biquad.js";
import { monoAverage } from "../dsp/channels.js";
import { decodePcm16Base64 } from "../io/wav.js";
import { mapToOverlay, referenceDynBandGr, referenceReverbIr, correctDrive, __test } from "../adapters/overlay/overlay.js";
import { ATTACK_SCALE, KNEE_SCALE, RATIO_SCALE, RELEASE_SCALE } from "../adapters/overlay/twin.js";
import { bass808, hatsLike, kickLike, noise, vocalLike } from "./synth.js";

const FS = 22050;
const BPM = 140;
const SECS = 4;

// Parameter ids copied from plugins/overlay-fx/plugins/*/Source/Ids.h (audited 2026-09-25).
const IDS: Record<string, Set<string>> = {
  OverlayChannelStrip: new Set(("input hpfOn hpfFreq lpfOn lpfFreq eqOn lowGain lowFreq lmfGain lmfFreq lmfQ hmfGain hmfFreq hmfQ highGain highFreq " +
    "hpfSlope lpfSlope lowShape lowSlope lowDynOn lowDynThresh lowDynRange lmfShape lmfSlope lmfDynOn lmfDynThresh lmfDynRange hmfShape hmfSlope " +
    "hmfDynOn hmfDynThresh hmfDynRange highShape highSlope highDynOn highDynThresh highDynRange dynAtk dynRel dynPreEq compOn compType compThresh " +
    "compRatio compAttack compRelease compKnee compMakeup compMix scHpf compLook compHold compRange compAmount compAutoRel compAutoGain scEqFreq " +
    "scEqGain scEqQ satOn satDrive satMix satMode satBias satTone satOversample satOutput output width mono").split(" ")),
  OverlayMaster: new Set(("eqOn eqLowG eqLowF eqLMG eqLMF eqHMG eqHMF eqHighG eqHighF satOn satDrive satMix dynOn dynThresh dynRatio dynAttack " +
    "dynRelease dynMakeup dynLook dynAutoRel dynAutoGain dynRange deqOn deqFreq deqQ deqThresh deqRange deqShape deqSlope deqAtk deqRel imgOn " +
    "imgWidth imgMono maxOn maxThresh maxCeiling maxRelease maxOversample ditherOn ditherBits target outputTrim refMonitor refMatch refIndex").split(" ")),
  OverlayReverb: new Set("irLength reverseIr normalise quality predelay lowCut highCut tilt width modRate modDepth mix output".split(" ")),
  OverlayDelay: new Set("mode style sync division timeMs feedback drive age modRate modDepth pitchSemis ghostShift diffusion diffusionSize duck lowCut highCut width mix output".split(" ")),
  OverlayRetroColor: new Set(("noiseOn wobbleOn distortOn digitalOn digitalRate digitalBits digitalBalance digitalSmooth digitalMix spaceOn " +
    "magneticOn magnitude flux tone width output").split(" ")),
};
// Ranges from each makeLayout() (float params only).
const RANGES: Record<string, [number, number]> = {
  input: [-24, 24], hpfFreq: [16, 350], lpfFreq: [1000, 20000], lowGain: [-18, 18], lowFreq: [30, 450], lmfGain: [-18, 18], lmfFreq: [200, 2500],
  lmfQ: [0.1, 4], hmfGain: [-18, 18], hmfFreq: [600, 7000], hmfQ: [0.1, 4], highGain: [-18, 18], highFreq: [1500, 16000],
  lowDynThresh: [-48, 0], lmfDynThresh: [-48, 0], hmfDynThresh: [-48, 0], highDynThresh: [-48, 0],
  lowDynRange: [-18, 18], lmfDynRange: [-18, 18], hmfDynRange: [-18, 18], highDynRange: [-18, 18],
  dynAtk: [0.5, 100], dynRel: [10, 1000], compThresh: [-48, 6], compRatio: [1, 20], compAttack: [0.1, 120], compRelease: [10, 1000],
  compKnee: [0, 24], compMakeup: [-12, 24], compMix: [0, 1], satDrive: [0, 24], satMix: [0, 1], output: [-24, 24], width: [0, 2],
  dynThresh: [-48, 6], dynRatio: [1, 10], dynAttack: [1, 200], dynRelease: [10, 1000], dynMakeup: [-12, 24],
  maxThresh: [-24, 0], maxCeiling: [-3, 0], maxRelease: [10, 500], predelay: [0, 250], lowCut: [20, 1000], highCut: [1000, 20000],
  feedback: [0, 1.1], mix: [0, 1], digitalRate: [0, 1], digitalBits: [0, 1], timeMs: [1, 2000],
};

function stems() {
  return [
    { id: "kick", name: "Kick", channels: [kickLike(BPM, SECS, FS)], sampleRate: FS },
    { id: "bass", name: "808 Sub", channels: [bass808(BPM, SECS, FS)], sampleRate: FS },
    { id: "vox", name: "Lead Vocal", channels: [vocalLike(SECS, FS)], sampleRate: FS },
    { id: "hats", name: "Hats", channels: [hatsLike(BPM, SECS, FS)], sampleRate: FS },
  ];
}

describe("overlay twins", () => {
  it("pins the fx::Compressor per-type scalings (update if Compressor.h changes)", () => {
    expect(ATTACK_SCALE).toEqual({ vca: 1, fet: 0.5, opto: 2.5, varimu: 3 });
    expect(RELEASE_SCALE).toEqual({ vca: 1, fet: 0.7, opto: 3, varimu: 4 });
    expect(KNEE_SCALE).toEqual({ vca: 1, fet: 0.12, opto: 1.6, varimu: 1.3 });
    expect(RATIO_SCALE).toEqual({ vca: 1, fet: 1.5, opto: 1, varimu: 1 });
  });

  it("dynamic-band replica reproduces the reference renderer exactly", () => {
    const x = vocalLike(2, FS);
    const stage: Stage = { type: "deesser", freq: { value: 6000, prov: { kind: "rule", rule: "t" } }, thresholdDb: { value: -40, prov: { kind: "rule", rule: "t" } }, rangeDb: { value: 6, prov: { kind: "rule", rule: "t" } } };
    const [out] = renderChain([stage], [x], FS);
    const gr = referenceDynBandGr([x], FS, 6000, 1, -40, 6, 1, 60);
    const mono = monoAverage([x]);
    const band = processBiquad(mono, designBandpass(FS, 6000, 1));
    let maxErr = 0;
    for (let i = 0; i < x.length; i++) {
      const g = Math.pow(10, -gr[Math.floor(i / DETECTION_BLOCK)] / 20);
      const wet = mono[i] + (g - 1) * band[i];
      const want = mono[i] !== 0 ? x[i] * (wet / mono[i]) : x[i];
      maxErr = Math.max(maxErr, Math.abs(want - out[i]));
    }
    expect(maxErr).toBeLessThan(1e-4);
    expect(Math.max(...gr)).toBeGreaterThan(0.5);
  });

  it("calibrated compressor thresholds reproduce the reference gain reduction per type", () => {
    const x = [vocalLike(3, FS)];
    for (const character of ["vca", "fet", "opto", "vari-mu"] as const) {
      const s: Extract<Stage, { type: "compressor" }> = {
        type: "compressor", character,
        thresholdDb: { value: -24, prov: { kind: "rule", rule: "t" } }, ratio: { value: 4, prov: { kind: "rule", rule: "t" } },
        attackMs: { value: 10, prov: { kind: "rule", rule: "t" } }, releaseMs: { value: 120, prov: { kind: "rule", rule: "t" } },
        kneeDb: { value: 6, prov: { kind: "rule", rule: "t" } }, makeupDb: { value: 0, prov: { kind: "rule", rule: "t" } }, mix: { value: 1, prov: { kind: "rule", rule: "t" } },
      };
      const m = __test.mapCompressor(s, x, FS, { thr: [-48, 6], ratio: [1, 20], atk: [0.1, 120], rel: [10, 1000], knee: [0, 24] });
      expect(m.calibrated).toBe(true);
      expect(m.refMeanGr!).toBeGreaterThan(0.5);
      expect(Math.abs(m.twinMeanGr! - m.refMeanGr!)).toBeLessThan(0.1);
    }
  });
});

describe("overlay session mapping", () => {
  const input = { tracks: stems(), bpm: BPM, sampleRate: FS };
  const result = automix(input, { profile: "guru", masterTargetLufs: -14 });
  const sources = new Map(input.tracks.map((t) => [t.id, t.channels]));
  const session = mapToOverlay(result, sources);

  it("uses only real parameter ids, inside their ranges", () => {
    const all = [...session.channels.flatMap((c) => c.inserts), ...session.submixes.flatMap((s) => s.inserts), ...session.master.inserts];
    expect(all.length).toBeGreaterThan(0);
    for (const inst of all) {
      for (const [id, v] of Object.entries(inst.params)) {
        expect(IDS[inst.plugin].has(id), `${inst.plugin}.${id}`).toBe(true);
        if (typeof v === "number") {
          expect(Number.isFinite(v), `${inst.plugin}.${id}`).toBe(true);
          const r = RANGES[id];
          if (r) expect(v >= r[0] - 1e-9 && v <= r[1] + 1e-9, `${inst.plugin}.${id}=${v} not in ${r}`).toBe(true);
        }
      }
    }
    for (const c of session.channels) {
      expect(c.gainLinear).toBeLessThanOrEqual(1.5);
      expect(c.pan01).toBeGreaterThanOrEqual(0);
      expect(c.pan01).toBeLessThanOrEqual(1);
      expect([1, 2]).not.toContain(c.outputSubmix); // drum-pad sends own submixes 1/2
    }
  });

  it("accounts for every plan stage: mapped, or listed as a gap", () => {
    for (const t of result.plan.tracks) {
      const ch = session.channels.find((c) => c.trackId === t.trackId)!;
      const mapped = new Set(ch.inserts.flatMap((i) => i.fromStages));
      t.chain.forEach((s, idx) => {
        const gap = session.gaps.some((g) => g.where === `track:${t.trackId}` && g.stage === `${idx}:${s.type}`);
        expect(mapped.has(idx) || gap, `${t.trackId} stage ${idx} ${s.type}`).toBe(true);
      });
    }
  });

  it("calibrates every dynamic stage to within 0.25 dB of the reference", () => {
    expect(session.calibrated).toBe(true);
    const cal = session.approximations.filter((a) => a.detail.startsWith("threshold calibrated"));
    expect(cal.length).toBeGreaterThan(0);
    for (const a of cal) expect(a.errorDb!, `${a.where} ${a.stage}`).toBeLessThan(0.25);
  });

  it("names the real gaps: kick→808 duck, host sends, master drive", () => {
    expect(session.gaps.some((g) => g.stage.endsWith(":duck"))).toBe(true);
    expect(session.gaps.some((g) => g.where === "host" && g.stage === "sends")).toBe(true);
    expect(session.gaps.some((g) => g.where === "master" && g.stage.endsWith(":limiter"))).toBe(true);
  });

  it("send-as-insert keeps wet exact and discloses the dry loss (output gain is wet-only)", () => {
    for (const ch of session.channels) for (const e of ch.sendEmulation) {
      const s = Math.pow(10, e.sendDb / 20);
      const g = Math.pow(10, e.outputDb / 20);
      // Construction: wet coefficient m·g = s; dry keeps (1−m), restored nowhere.
      expect(e.mix).toBeCloseTo(s / (1 + s), 2);
      expect(e.mix * g).toBeCloseTo(s, 2);
      const dryLoss = -20 * Math.log10(1 + s);
      const note = session.approximations.find(
        (a) => a.where === `track:${ch.trackId}` && a.stage === `send:${e.to}` && a.errorDb !== undefined,
      );
      expect(note, `${ch.trackId} send:${e.to} discloses dry loss`).toBeTruthy();
      expect(note!.errorDb!).toBeCloseTo(-dryLoss, 1);
    }
  });

  it("ships the IR audio itself, not just a path the host cannot resolve", () => {
    // The host never sees the adapter's working directory, so a session that
    // only names a file leaves Overlay Reverb pointing at nothing — and the
    // reverb then passes dry with its mix already applied.
    const reverbs = [...session.channels.flatMap((c) => c.inserts),
                     ...session.submixes.flatMap((s) => s.inserts),
                     ...session.master.inserts].filter((i) => i.plugin === "OverlayReverb");
    expect(reverbs.length).toBeGreaterThan(0);
    for (const inst of reverbs) {
      const path = inst.state?.irPath;
      expect(path, "a reverb names the IR it needs").toBeTruthy();
      const file = session.files.find((f) => f.path === path);
      expect(file, `session carries the file for ${path}`).toBeTruthy();
      expect(file!.pcm16.length).toBeGreaterThan(0);
    }
    // Every file is a kind the host knows how to write, and it round-trips.
    for (const f of session.files) {
      expect(f.kind).toBe("impulse-response");
      const back = decodePcm16Base64(f.pcm16, f.channels.length);
      expect(back[0].length).toBe(f.channels[0].length);
      for (let n = 0; n < back[0].length; n += 997) {
        expect(back[0][n]).toBeCloseTo(f.channels[0][n], 4);
      }
    }
  });

  it("is deterministic", () => {
    const again = mapToOverlay(result, sources);
    const strip = (x: typeof session) => JSON.stringify({ ...x, files: x.files.map((f) => f.path) });
    expect(strip(again)).toBe(strip(session));
  });

  it("correctDrive closes the loop on a host measurement", () => {
    const copy = mapToOverlay(result, null);
    const drive = copy.master.inserts.find((i) => i.purpose.startsWith("master drive"))!;
    const before = drive.params["output"] as number;
    correctDrive(copy, -15.2, -14);
    expect(drive.params["output"]).toBeCloseTo(before + 1.2, 5);
    expect(copy.calibrated).toBe(false);
  });
});

describe("reverb IR", () => {
  it("is the reference reverb's impulse response (LTI → convolution reproduces it)", () => {
    const fs = 8000;
    const x = noise(0.02, fs);
    const ir = referenceReverbIr(fs, 3);
    const padded = new Float32Array(x.length + ir[0].length);
    padded.set(x);
    const [wantL] = smallReverb(padded, fs);
    let maxErr = 0, maxAbs = 0;
    for (let n = 0; n < 4000; n++) {
      let acc = 0;
      for (let k = 0; k <= Math.min(n, x.length - 1); k++) acc += x[k] * ir[0][n - k];
      maxErr = Math.max(maxErr, Math.abs(acc - wantL[n]));
      maxAbs = Math.max(maxAbs, Math.abs(wantL[n]));
    }
    expect(maxAbs).toBeGreaterThan(1e-3);
    expect(maxErr / maxAbs).toBeLessThan(1e-4);
  });
});

describe("reference delay return", () => {
  it("is 100% wet: nothing before the first echo, echo at exactly d samples", async () => {
    const { feedbackDelay } = await import("../render/fx.js");
    const x = new Float32Array(1000); x[0] = 1;
    const y = feedbackDelay(x, 1000, 0.1, 0.5);
    for (let i = 0; i < 100; i++) expect(y[i]).toBe(0);
    expect(y[100]).toBeCloseTo(0.6, 6);
    expect(y[200]).toBeCloseTo(0.3, 6);
  });
});
