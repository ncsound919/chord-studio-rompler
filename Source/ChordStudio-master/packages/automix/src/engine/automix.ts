// Orchestration: analyze -> classify -> rules -> draft plan -> render ->
// measure -> closed-form faders -> limiter drive on the premaster -> plan+report.
// Deterministic: track order = input order, no RNG, no clock.
import type {
  AutomixInput,
  AutomixResult,
  BusPlan,
  Decision,
  EqBand,
  InputTrack,
  MaskingScore,
  MixPlan,
  Param,
  Stage,
  TrackPlan,
  TrackReport,
} from "../plan/schema.js";
import { num, validateMixPlan } from "../plan/schema.js";
import { extractFeatures, type TrackFeatures } from "../analysis/features.js";
import { classifyTrack } from "../analysis/classify.js";
import {
  MASK_ROUNDS,
  maskingRound,
  type MaskingInput,
} from "../analysis/masking.js";
import { getProfile, roleBus } from "../profiles/index.js";
import type { TrackRole } from "../plan/schema.js";
import { normalizeTrim } from "./rules/gain.js";
import { hpfStage, dynamicResonanceStages, vocalBoostBands } from "./rules/eq.js";
import { solveChainDynamics, compressorStage, deesserStages, duckStage, type DuckInput } from "./rules/dynamics.js";
import {
  buildBuses,
  buildSends,
  drumBusChain,
  masterChain,
  sectionAutomation,
} from "./rules/routing.js";
import { analyzeLoudness, measureLoudness, truePeakDbtp } from "../dsp/loudness.js";
import { monoAverage } from "../dsp/channels.js";
import { renderChain, eqResponseDb, type KeySources } from "../render/chain.js";
import { mixFromChains, renderTrackChains } from "../render/mix.js";

export interface AutomixOptions {
  profile?: string;
  masterTargetLufs?: number;
  ceilingDbtp?: number;
}

function assertFiniteAudio(t: InputTrack): void {
  for (const ch of t.channels) {
    for (let i = 0; i < ch.length; i++) {
      if (!Number.isFinite(ch[i])) throw new Error(`track "${t.name}" contains non-finite audio at sample ${i}`);
    }
  }
}

function autoPan(role: TrackRole): { value: number; why: string } {
  switch (role) {
    case "hats": return { value: 0.25, why: "hats right" };
    case "perc": return { value: -0.2, why: "perc left" };
    case "keys": return { value: -0.15, why: "keys left" };
    case "guitar": return { value: 0.15, why: "guitar right" };
    case "bgVocal": return { value: -0.3, why: "bg left" };
    case "adlib": return { value: 0.3, why: "adlib right" };
    default: return { value: 0, why: "center" };
  }
}

function eqStage(resoBoost: EqBand[], masks: EqBand[]): Stage[] {
  const bands = [...resoBoost, ...masks];
  return bands.length > 0 ? [{ type: "eq", bands }] : [];
}

export function automix(input: AutomixInput, opts: AutomixOptions = {}): AutomixResult {
  const profile = getProfile(opts.profile ?? "vocal-forward");
  const targetLufs = opts.masterTargetLufs ?? -9;
  const ceilingDbtp = opts.ceilingDbtp ?? -1;
  if (input.tracks.length === 0) throw new Error("automix needs at least one track");
  const sampleRate = input.sampleRate;
  const decisions: Decision[] = [];
  const warnings: string[] = [];

  const seenIds = new Set<string>();
  let expectedFrames = -1;
  for (const t of input.tracks) {
    if (seenIds.has(t.id)) throw new Error(`duplicate track id "${t.id}"`);
    seenIds.add(t.id);
    if (t.channels.length === 0) throw new Error(`track "${t.name}" has no channels`);
    if (t.sampleRate !== sampleRate) {
      throw new Error(
        `track "${t.name}" is ${t.sampleRate} Hz but the session is ${sampleRate} Hz — resample first`,
      );
    }
    const frames = t.channels[0]?.length ?? 0;
    for (const ch of t.channels) {
      if (ch.length !== frames) throw new Error(`track "${t.name}" has mismatched channel lengths`);
    }
    if (expectedFrames < 0) expectedFrames = frames;
    else if (frames !== expectedFrames) {
      throw new Error(
        `track "${t.name}" has ${frames} frames but expected ${expectedFrames} — align stems first`,
      );
    }
  }

  const sources = new Map<string, Float32Array[]>();
  const features = new Map<string, TrackFeatures>();
  const roles = new Map<string, TrackRole>();
  const confidences = new Map<string, number>();

  for (const t of input.tracks) {
    assertFiniteAudio(t);
    if (t.channels.length === 0 || (t.channels[0]?.length ?? 0) === 0) {
      warnings.push(`track "${t.name}" is empty`);
    }
    sources.set(t.id, t.channels);
    const f = extractFeatures(t.id, t.channels, t.sampleRate);
    features.set(t.id, f);
    const c = classifyTrack(t.name, t.roleHint, f);
    roles.set(t.id, c.role);
    confidences.set(t.id, c.confidence);
    decisions.push({ rule: "classify", trackId: t.id, detail: `${c.role} (${c.confidence.toFixed(2)}): ${c.reason}`, confidence: c.confidence });
    if (f.silent) warnings.push(`track "${t.name}": silent, no chain`);
    else if (c.confidence < 0.5) warnings.push(`track "${t.name}": low role confidence ${c.confidence.toFixed(2)} (${c.role})`);
    if (f.truePeakDbtp > -1 && !f.silent) {
      warnings.push(`track "${t.name}": true peak ${f.truePeakDbtp.toFixed(1)} dBTP (intersample overs)`);
    }
  }

  // Gain staging first (masking needs trims).
  const trims = new Map<string, number>();
  const chainParts = new Map<string, Stage[]>();
  for (const t of input.tracks) {
    const f = features.get(t.id);
    if (!f) continue;
    const { stage, trimDb, decisions: d } = normalizeTrim(f);
    trims.set(t.id, trimDb);
    chainParts.set(t.id, f.silent ? [] : [stage]);
    decisions.push(...d);
  }

  const kickTrack = input.tracks.find((t) => roles.get(t.id) === "kick" && !features.get(t.id)?.silent) ?? null;
  if (!kickTrack && input.tracks.some((t) => (roles.get(t.id) === "808" || roles.get(t.id) === "bass") && !features.get(t.id)?.silent)) {
    warnings.push("808/bass present but no kick: sidechain skipped");
  }

  // Per-track base: trim + HPF now; static boosts collected; dynamics
  // (dynamic resonances first, then de-ess/comp/duck) staged for assembly
  // after masking negotiation (masks need all trims, refinement rounds need
  // full chains to re-measure through).
  const staticBoostBands = new Map<string, EqBand[]>();
  const dynParts = new Map<string, Stage[]>();
  for (const t of input.tracks) {
    const f = features.get(t.id);
    const role = roles.get(t.id) ?? "other";
    if (!f || f.silent) continue;
    const parts = chainParts.get(t.id) ?? [];
    const hpf = hpfStage(f, role, profile, sampleRate);
    parts.push(hpf.stage);
    decisions.push(...hpf.decisions);
    const boost = vocalBoostBands(role, profile, t.id, sampleRate);
    staticBoostBands.set(t.id, [...boost.bands]);
    decisions.push(...boost.decisions);
    const dyn: Stage[] = [];
    const dynRes = dynamicResonanceStages(f, t.id, sampleRate);
    dyn.push(...dynRes.stages);
    decisions.push(...dynRes.decisions);
    const deess = deesserStages(f, role, profile, input.bpm, sampleRate);
    dyn.push(...deess.stages);
    decisions.push(...deess.decisions);
    const comp = compressorStage(f, role, profile, input.bpm);
    if (comp.stage) {
      dyn.push(comp.stage);
      decisions.push(...comp.decisions);
    }
    const self: DuckInput = { trackId: t.id, role, features: f };
    const kick: DuckInput | null = kickTrack
      ? { trackId: kickTrack.id, role: "kick", features: features.get(kickTrack.id) ?? f }
      : null;
    const duck = duckStage(self, kick, profile, input.bpm);
    if (duck.stage) dyn.push(duck.stage);
    decisions.push(...duck.decisions);
    dynParts.set(t.id, dyn);
    chainParts.set(t.id, parts);
  }

  // Masking 2.0 negotiation: up to MASK_ROUNDS rounds. Round 1 measures
  // pre-chain band energies; later rounds re-render through the current
  // chains (with cuts so far) and re-measure, damping each correction so
  // tracks cannot fight each other into oscillation. Fixed rounds + fixed
  // pair order keep it deterministic.
  const liveTracks = input.tracks.filter((t) => !features.get(t.id)?.silent);
  // Masking needs real spectra: skip tracks whose band energies are all zero
  // (shorter than one STFT frame — nothing to negotiate with).
  const audibleTracks = liveTracks.filter((t) => {
    const f = features.get(t.id);
    const has = f?.bandEnergies.some((e) => e > 0) ?? false;
    if (!has) decisions.push({ rule: "masking", trackId: t.id, detail: "skipped (no measurable spectrum)", confidence: 0.9 });
    return has;
  });
  const keys: KeySources = {
    monoByTrack: new Map(
      [...sources.entries()].map(([id, ch]) => [id, monoAverage(ch)]),
    ),
  };
  const snapshots = new Map<string, { centers: number[]; energies: number[] }>();
  for (const t of liveTracks) {
    const f = features.get(t.id);
    if (f) snapshots.set(t.id, { centers: f.bandCenters, energies: f.bandEnergies });
  }
  const maskBands = new Map<string, EqBand[]>(liveTracks.map((t) => [t.id, []]));
  const maskDecisions = new Map<string, Decision[]>(liveTracks.map((t) => [t.id, []]));
  const maskingScores: MaskingScore[] = [];
  if (audibleTracks.length > 1) {
    for (let round = 0; round < MASK_ROUNDS; round++) {
      const inputs: MaskingInput[] = audibleTracks.map((t) => {
        const snap = snapshots.get(t.id);
        return {
          trackId: t.id,
          role: roles.get(t.id) ?? "other",
          bus: roleBus(roles.get(t.id) ?? "other"),
          bandCenters: snap?.centers ?? [],
          bandEnergies: snap?.energies ?? [],
          trimDb: trims.get(t.id) ?? 0,
        };
      });
      const existing = new Map(
        [...maskBands.entries()].map(([id, bands]) => [id, bands.map((b) => b.freq.value)] as [string, number[]]),
      );
      const result = maskingRound(inputs, profile, {
        impact: profile.maskImpact,
        round,
        existing,
        perRoundCap: 2,
        totalCap: 4,
      });
      let added = 0;
      for (const [id, slot] of result.perTrack) {
        if (slot.bands.length === 0) continue;
        added += slot.bands.length;
        maskBands.get(id)?.push(...slot.bands);
        maskDecisions.get(id)?.push(...slot.decisions);
      }
      maskingScores.push(...result.scores);
      decisions.push({
        rule: "masking",
        detail: `round ${round + 1}: ${added} new cut(s), impact ${profile.maskImpact}`,
        confidence: 0.75,
      });
      if (added === 0) break;
      if (round + 1 >= MASK_ROUNDS) break;
      // Prepare the next round's spectrum WITHOUT re-rendering: the cuts are
      // LTI EQ, so apply the cumulative band response to the pre-chain band
      // energies. The old code re-rendered every track's whole chain per round
      // (the single biggest cost after the fader loop) to learn the same thing.
      for (const t of audibleTracks) {
        const base = features.get(t.id);
        if (!base) continue;
        const bands = [...(staticBoostBands.get(t.id) ?? []), ...(maskBands.get(t.id) ?? [])];
        const db = eqResponseDb(bands, sampleRate, base.bandCenters);
        snapshots.set(t.id, {
          centers: base.bandCenters,
          energies: base.bandEnergies.map((e, i) => e * Math.pow(10, db[i] / 10)),
        });
      }
    }
  }

  // Final assembly: trim, HPF, EQ (static boosts + negotiated masks),
  // then dynamics (dynamic resonances first).
  for (const t of liveTracks) {
    const parts = chainParts.get(t.id) ?? [];
    parts.push(...eqStage(staticBoostBands.get(t.id) ?? [], maskBands.get(t.id) ?? []));
    decisions.push(...(maskDecisions.get(t.id) ?? []));
    parts.push(...(dynParts.get(t.id) ?? []));
    chainParts.set(t.id, parts);
  }

  // Dynamics solved on the assembled chain's real signal (threshold ↔ GR verified by render).
  // The solver's final render IS the chain output, so it is cached and the mix
  // pass below does not re-render the same chains.
  const solvedChains = new Map<string, Float32Array[]>();
  for (const t of liveTracks) {
    const src = sources.get(t.id);
    const role = roles.get(t.id) ?? "other";
    if (!src) continue;
    const spec = profile.compByRole[role] ?? profile.defaultComp;
    const solved = solveChainDynamics(chainParts.get(t.id) ?? [], src, sampleRate, spec, (stages, x) => renderChain(stages, x, sampleRate, keys));
    chainParts.set(t.id, solved.chain);
    solvedChains.set(t.id, solved.rendered);
    for (const d of solved.decisions) decisions.push({ ...d, trackId: t.id });
  }

  // Routing: buses, sends, master, automation.
  const routable = input.tracks.map((t) => ({
    trackId: t.id,
    role: roles.get(t.id) ?? "other",
    silent: features.get(t.id)?.silent ?? true,
  }));
  const { names: busNames } = buildBuses(profile);
  const { sends, fx, decisions: sendDecisions } = buildSends(routable, profile, input.bpm);
  decisions.push(...sendDecisions);
  const { chain: masterStages, decisions: masterDecisions } = masterChain(profile, targetLufs, ceilingDbtp);
  decisions.push(...masterDecisions);
  const automation = sectionAutomation(routable, input.sections, input.bpm);
  if (automation.length > 0) decisions.push({ rule: "automation", detail: `${automation.length} lanes from ${input.sections?.length ?? 0} sections`, confidence: 0.7 });

  const hasDrums = routable.some((t) => roleBus(t.role) === "drums" && !t.silent);
  const buses: BusPlan[] = busNames.map((name) => ({
    name,
    chain: name === "drums" && hasDrums ? drumBusChain(profile, input.bpm) : [],
    faderDb: num(0, { kind: "handtuned", note: "bus fader" }, "dB"),
  }));
  if (hasDrums) decisions.push({ rule: "buses", detail: `drum parallel mix ${profile.drumParallelMix}`, confidence: 0.8 });

  // -------------------------------------------------------------------------
  // Levels are solved in closed form, not iterated. The fader is applied after
  // the chain, and loudness is additive in dB, so one base render gives every
  // track's post-chain isolated level and the fader follows directly:
  //   fader_i = (refBase + target_i) - base_i
  // The old loop re-rendered the entire mix up to four times to converge on the
  // same answer.
  const faders = new Map<string, number>(input.tracks.map((t) => [t.id, 0]));
  const audible = input.tracks.filter((t) => !(features.get(t.id)?.silent ?? true));

  let plan = buildPlan(profile.id, input, roles, confidences, chainParts, sends, buses, fx, masterStages, targetLufs, ceilingDbtp, automation, faders);
  // Track chains are fader-independent, so render them once and reuse them for
  // both the base measurement pass and the final mix (the solver's renders are
  // reused too).
  const chains = renderTrackChains(plan, sources, sampleRate, keys, solvedChains);
  let rendered = mixFromChains(plan, chains, sampleRate, keys);

  if (audible.length > 0) {
    const baseIso = new Map<string, number>();
    for (const [id, stereo] of rendered.perTrack) {
      baseIso.set(id, measureLoudness([stereo[0], stereo[1]], sampleRate).integrated);
    }
    const vocalRef = audible.find((t) => roles.get(t.id) === "leadVocal" || roles.get(t.id) === "rapVocal")?.id;
    const refId = vocalRef ?? [...baseIso.entries()].sort((a, b) => b[1] - a[1])[0]?.[0];
    if (refId !== undefined) {
      if (vocalRef === undefined) warnings.push(`no vocal reference: levels relative to loudest track (${refId})`);
      const refBase = baseIso.get(refId) ?? -23;
      for (const t of audible) {
        const role = roles.get(t.id) ?? "other";
        const want = refBase + profile.roleLevelLu[role];
        faders.set(t.id, Math.min(12, Math.max(-30, want - (baseIso.get(t.id) ?? want))));
      }
      decisions.push({ rule: "levels", detail: `closed-form faders vs ${refId} (${audible.length} tracks, 1 render)`, confidence: 0.95 });
    }
  }

  // Second mix pass with the solved faders: chains are reused, only the mix,
  // bus chains, sends and master are recomputed.
  plan = buildPlan(profile.id, input, roles, confidences, chainParts, sends, buses, fx, masterStages, targetLufs, ceilingDbtp, automation, faders);
  rendered = mixFromChains(plan, chains, sampleRate, keys);

  // -------------------------------------------------------------------------
  // Limiter drive: the limiter lives only in the master chain, so iterate on
  // the premaster buffer instead of re-rendering the whole mix each pass.
  const premaster = rendered.premaster;
  const premasterLufs = measureLoudness([premaster[0], premaster[1]], sampleRate).integrated;
  let drive = Math.min(24, Math.max(0, targetLufs - premasterLufs));
  let residualLu = 0;
  let mix: Float32Array[] = [];
  for (let pass = 0; pass < 3; pass++) {
    setLimiterDrive(masterStages, drive);
    mix = renderChain(masterStages, [premaster[0], premaster[1]], sampleRate);
    const mixLufs = measureLoudness([mix[0], mix[1]], sampleRate).integrated;
    residualLu = mixLufs - targetLufs;
    if (Math.abs(residualLu) <= 0.5) break;
    const next = Math.min(24, Math.max(0, drive - residualLu));
    if (next === drive) break;
    drive = next;
  }
  // Rebuild so the plan's master stage carries the settled drive value.
  plan = buildPlan(profile.id, input, roles, confidences, chainParts, sends, buses, fx, masterStages, targetLufs, ceilingDbtp, automation, faders);
  decisions.push({ rule: "master", detail: `premaster ${premasterLufs.toFixed(2)} LUFS (profile stages ${profile.premasterLufs}), limiter drive ${drive.toFixed(2)} dB`, confidence: 0.85 });
  if (Math.abs(premasterLufs - profile.premasterLufs) > 6) {
    warnings.push(`premaster ${premasterLufs.toFixed(1)} LUFS is far from the profile staging target ${profile.premasterLufs} — check bus levels`);
  }

  const mixAn = analyzeLoudness([mix[0], mix[1]], sampleRate);
  const mixLufs = mixAn.integrated;
  const mixTp = truePeakDbtp([mix[0], mix[1]]);
  const mixLra = mixAn.lra;
  if (Math.abs(residualLu) > 0.5) warnings.push(`master residual ${residualLu.toFixed(2)} LU vs target ${targetLufs}`);
  if (mixTp > ceilingDbtp + 0.3) warnings.push(`true peak ${mixTp.toFixed(2)} dBTP over ceiling ${ceilingDbtp}`);

  // Final isolated measurements for the report.
  const refId = input.tracks.find((t) => (roles.get(t.id) === "leadVocal" || roles.get(t.id) === "rapVocal") && !features.get(t.id)?.silent)?.id
    ?? [...rendered.perTrack.entries()]
      .map(([id, st]) => ({ id, lufs: measureLoudness([st[0], st[1]], sampleRate).integrated }))
      .sort((a, b) => b.lufs - a.lufs)[0]?.id;
  const refLufs = refId ? measureLoudness(rendered.perTrack.get(refId) ?? [new Float32Array(1), new Float32Array(1)], sampleRate).integrated : -23;
  const perTrack: TrackReport[] = input.tracks.map((t) => {
    const stereo = rendered.perTrack.get(t.id);
    const after = stereo ? measureLoudness([stereo[0], stereo[1]], sampleRate).integrated : -70;
    const role = roles.get(t.id) ?? "other";
    return {
      trackId: t.id,
      role,
      roleConfidence: confidences.get(t.id) ?? 0,
      beforeLufs: features.get(t.id)?.integratedLufs ?? -70,
      afterLufsIsolated: after,
      relativeLuVsTarget: after - refLufs - profile.roleLevelLu[role],
    };
  });

  const errors = validateMixPlan(plan);
  if (errors.length > 0) throw new Error(`internal error: invalid plan: ${errors.join("; ")}`);

  return {
    plan,
    report: {
      perTrack,
      mixLufs,
      mixTruePeakDbtp: mixTp,
      mixLra,
      decisions,
      warnings,
      iterations: 1,   // closed-form fader solve: one measurement pass
      residualLu,
      maskingScores,
    },
  };
}

function setLimiterDrive(chain: Stage[], drive: number): void {
  for (const s of chain) {
    if (s.type === "limiter") {
      s.driveDb = num(drive, { kind: "rule", rule: "limiter drive iterated to target" }, "dB");
    }
  }
}

function buildPlan(
  profileId: string,
  input: AutomixInput,
  roles: Map<string, TrackRole>,
  confidences: Map<string, number>,
  chainParts: Map<string, Stage[]>,
  sends: Map<string, { to: string; gainDb: Param }[]>,
  buses: BusPlan[],
  fx: MixPlan["fx"],
  masterStages: Stage[],
  targetLufs: number,
  ceilingDbtp: number,
  automation: MixPlan["automation"],
  faders: Map<string, number>,
): MixPlan {
  const tracks: TrackPlan[] = input.tracks.map((t) => {
    const role = roles.get(t.id) ?? "other";
    const pan = autoPan(role);
    return {
      trackId: t.id,
      role,
      roleConfidence: confidences.get(t.id) ?? 0,
      bus: roleBus(role),
      chain: chainParts.get(t.id) ?? [],
      faderDb: num(faders.get(t.id) ?? 0, { kind: "rule", rule: "closed-loop level correction" }, "dB"),
      pan: num(pan.value, { kind: "handtuned", note: `auto-pan: ${pan.why}` }),
      sends: sends.get(t.id) ?? [],
    };
  });
  const limiterDrive = masterStages.find((s) => s.type === "limiter")?.type === "limiter"
    ? (masterStages.find((s) => s.type === "limiter") as { driveDb: Param }).driveDb.value
    : 0;
  return {
    schema: "automix.plan/v1",
    profile: profileId,
    bpm: input.bpm,
    sampleRate: input.sampleRate,
    tracks,
    buses,
    fx,
    master: { chain: masterStages, targetLufs, ceilingDbtp, driveDb: num(limiterDrive, { kind: "rule", rule: "limiter drive iterated to target" }, "dB") },
    automation,
  };
}
