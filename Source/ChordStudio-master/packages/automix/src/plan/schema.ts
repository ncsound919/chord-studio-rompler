// Automix plan schema (automix.plan/v1). Pure types + validation + JSON ser.
// Deterministic: no RNG, no clock anywhere in this package.

export type SourceId = string;

export type Provenance =
  | { kind: "measured"; detail: string }
  | { kind: "sourced"; source: SourceId; quote?: string }
  | { kind: "handtuned"; note?: string }
  | { kind: "rule"; rule: string };

export interface Param<T = number> {
  value: T;
  unit?: string;
  prov: Provenance;
}

export function num(value: number, prov: Provenance, unit?: string): Param<number> {
  return unit === undefined ? { value, prov } : { value, unit, prov };
}

export type TrackRole =
  | "leadVocal"
  | "rapVocal"
  | "bgVocal"
  | "adlib"
  | "kick"
  | "snare"
  | "hats"
  | "perc"
  | "808"
  | "bass"
  | "keys"
  | "pad"
  | "sample"
  | "guitar"
  | "fx"
  | "other";

export type BusName = "drums" | "music" | "vocals" | "fx";

export interface EqBand {
  type: "peak" | "lowshelf" | "highshelf";
  freq: Param;
  gainDb: Param;
  q: Param;
}

export type Stage =
  | { type: "trim"; gainDb: Param }
  | { type: "filter"; mode: "highpass" | "lowpass"; freq: Param; slope: 12 | 24 }
  | { type: "eq"; bands: EqBand[] }
  | { type: "deesser"; freq: Param; thresholdDb: Param; rangeDb: Param }
  | { type: "dyneq"; freq: Param; q: Param; thresholdDb: Param; rangeDb: Param }
  | {
      type: "compressor";
      thresholdDb: Param;
      ratio: Param;
      attackMs: Param;
      releaseMs: Param;
      kneeDb: Param;
      makeupDb: Param;
      mix: Param;
      character: "clean" | "fet" | "opto" | "vca" | "vari-mu";
    }
  | {
      type: "duck";
      keyTrackId: string;
      keyBand: [number, number];
      depthDb: Param;
      attackMs: Param;
      releaseMs: Param;
    }
  | {
      type: "saturation";
      model: "tape" | "tube" | "transformer" | "softclip";
      driveDb: Param;
      mix: Param;
    }
  | { type: "transient"; attack: Param; sustain: Param }
  | { type: "lofi"; sampleRateHz: Param; bits: Param; mix: Param }
  | { type: "width"; amount: Param }
  | { type: "limiter"; ceilingDbtp: Param; driveDb: Param; releaseMs: Param };

export interface Send {
  to: string;
  gainDb: Param;
}

export interface TrackPlan {
  trackId: string;
  role: TrackRole;
  roleConfidence: number;
  bus: BusName;
  chain: Stage[];
  faderDb: Param;
  pan: Param;
  sends: Send[];
}

export interface BusPlan {
  name: BusName;
  chain: Stage[];
  faderDb: Param;
}

export interface FxReturn {
  name: string;
  kind: "delay" | "reverb";
  chain: Stage[];
  /** e.g. delay time in beats, reverb decay seconds — kept generic for v1. */
  params: Record<string, number>;
  faderDb: Param;
}

export interface AutomationLane {
  trackId: string;
  param: string;
  /** Sorted by timeSec. */
  points: { timeSec: number; value: number }[];
}

export interface MixPlan {
  schema: "automix.plan/v1";
  profile: string;
  bpm: number;
  sampleRate: number;
  tracks: TrackPlan[];
  buses: BusPlan[];
  fx: FxReturn[];
  master: { chain: Stage[]; targetLufs: number; ceilingDbtp: number; driveDb: Param };
  automation: AutomationLane[];
}

export interface InputTrack {
  id: string;
  name: string;
  roleHint?: TrackRole;
  /** One Float32Array per channel (mono = 1, stereo = 2). */
  channels: Float32Array[];
  sampleRate: number;
}

export interface SongSection {
  name: string;
  startSec: number;
  endSec: number;
}

export interface AutomixInput {
  tracks: InputTrack[];
  bpm: number;
  sampleRate: number;
  sections?: SongSection[];
}

export interface TrackReport {
  trackId: string;
  role: TrackRole;
  roleConfidence: number;
  beforeLufs: number;
  afterLufsIsolated: number;
  relativeLuVsTarget: number;
}

export interface Decision {
  rule: string;
  trackId?: string;
  detail: string;
  /** 0..1: how sure the engine is this was the right move. */
  confidence: number;
  /** Predicted level effect in dB, when the move has one (cut depth, fader). */
  deltaDb?: number;
}

/** One masking negotiation outcome: the masking-meter data point. */
export interface MaskingScore {
  higherTrackId: string;
  lowerTrackId: string;
  freq: number;
  overlapDb: number;
  cutDb: number;
  round: number;
  /** True when the pair sits on different buses (reduced-weight tier). */
  crossBus: boolean;
}

export interface MixReport {
  perTrack: TrackReport[];
  mixLufs: number;
  mixTruePeakDbtp: number;
  mixLra: number;
  decisions: Decision[];
  warnings: string[];
  iterations: number;
  residualLu: number;
  maskingScores: MaskingScore[];
}

export interface AutomixResult {
  plan: MixPlan;
  report: MixReport;
}

const ROLES: ReadonlySet<string> = new Set([
  "leadVocal",
  "rapVocal",
  "bgVocal",
  "adlib",
  "kick",
  "snare",
  "hats",
  "perc",
  "808",
  "bass",
  "keys",
  "pad",
  "sample",
  "guitar",
  "fx",
  "other",
]);

const BUSES: ReadonlySet<string> = new Set(["drums", "music", "vocals", "fx"]);

export function validateMixPlan(plan: MixPlan): string[] {
  const errors: string[] = [];
  if (plan === null || typeof plan !== "object") return ["plan must be an object"];
  if (plan.schema !== "automix.plan/v1") errors.push("schema must be automix.plan/v1");
  if (!Number.isFinite(plan.bpm) || plan.bpm < 40 || plan.bpm > 300)
    errors.push("bpm must be finite in 40..300");
  if (!Number.isFinite(plan.sampleRate) || plan.sampleRate < 8000 || plan.sampleRate > 384000)
    errors.push("sampleRate out of range");
  if (!Array.isArray(plan.tracks) || plan.tracks.length === 0) errors.push("tracks must be non-empty");
  const ids = new Set<string>();
  for (const t of plan.tracks ?? []) {
    if (typeof t.trackId !== "string" || t.trackId.length === 0) errors.push("track missing trackId");
    else if (ids.has(t.trackId)) errors.push(`duplicate trackId ${t.trackId}`);
    else ids.add(t.trackId);
    if (!ROLES.has(t.role)) errors.push(`track ${t.trackId}: unknown role ${t.role}`);
    if (typeof t.roleConfidence !== "number" || t.roleConfidence < 0 || t.roleConfidence > 1)
      errors.push(`track ${t.trackId}: roleConfidence must be 0..1`);
    if (!BUSES.has(t.bus)) errors.push(`track ${t.trackId}: unknown bus ${t.bus}`);
    if (!Array.isArray(t.chain)) errors.push(`track ${t.trackId}: chain must be an array`);
    if (!Number.isFinite(t.faderDb?.value)) errors.push(`track ${t.trackId}: faderDb missing`);
  }
  // Second pass so forward references (duck keys defined later) validate.
  for (const t of plan.tracks ?? []) {
    for (const s of t.chain ?? []) {
      if (s.type === "duck" && !ids.has((s as { keyTrackId: string }).keyTrackId))
        errors.push(`track ${t.trackId}: duck key ${(s as { keyTrackId: string }).keyTrackId} unknown`);
    }
  }
  return errors;
}

export function serializeMixPlan(plan: MixPlan): string {
  return JSON.stringify(plan);
}

export function parseMixPlan(json: string): MixPlan {
  const plan = JSON.parse(json) as MixPlan;
  const errors = validateMixPlan(plan);
  if (errors.length > 0) throw new Error(`invalid MixPlan: ${errors.join("; ")}`);
  return plan;
}
