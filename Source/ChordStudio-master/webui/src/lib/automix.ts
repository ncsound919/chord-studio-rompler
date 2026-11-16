// In-app automix: capture stems from the host, run the automix engine
// (packages/automix) on them, apply the resulting Overlay FX session, then
// close the loudness loop on a real host bounce.
//
//   automixCaptureStems -> automixStem x N -> automixCaptured
//   buildHostSession (worker when available) -> automixApplySession -> automixResult
//   automixMeasure -> automixMeasured -> correctDrive -> re-apply (at most twice)
//
// Every host step answers on an event, so each wait subscribes BEFORE it
// triggers the call and gives up after a timeout instead of hanging the UI.

import {
  buildHostSession,
  correctDrive,
  PROFILES,
  serializeOverlaySession,
  type HostBinding,
  type HostCapture,
  type HostSession,
  type HostSessionOptions,
  type OverlaySession,
} from "../../../packages/automix/src/index.ts";
import type {
  AutomixBinding,
  AutomixCapturedEvent,
  AutomixMeasurement,
  AutomixProgressEvent,
  AutomixResult,
  AutomixStemEvent,
} from "../types";

/** The slice of `backend` automix needs (tests pass a fake host). */
export interface AutomixHost {
  automixCaptureStems(seconds: number): Promise<boolean>;
  automixCancelCapture(): Promise<boolean>;
  onAutomixProgress(cb: (p: AutomixProgressEvent) => void): () => void;
  onAutomixStem(cb: (stem: AutomixStemEvent) => void): () => void;
  onAutomixCaptured(cb: (summary: AutomixCapturedEvent) => void): () => void;
  automixApplySession(sessionJson: string, bindings: AutomixBinding[]): Promise<boolean>;
  onAutomixResult(cb: (result: AutomixResult) => void): () => void;
  automixMeasure(): Promise<boolean>;
  onAutomixMeasured(cb: (m: AutomixMeasurement) => void): () => void;
  automixRevert(): Promise<boolean>;
}

export type AutomixPhase = "capturing" | "analysing" | "applying" | "measuring" | "correcting";

/** What the build step returns; the session is kept for the drive loop. */
export interface BuiltSession {
  session: OverlaySession;
  sessionJson: string;
  bindings: HostBinding[];
  notes: string[];
}

export type SessionBuilder = (capture: HostCapture, opts: HostSessionOptions) => Promise<BuiltSession>;

export interface AutomixRunOptions {
  profile: string;
  targetLufs: number;
  /** Analysis budget: seconds of representative excerpts from the whole song (host clamps to 10..180). */
  seconds?: number;
  /**
   * Per host step. The capture renders the whole song per stem, so its limit is
   * an inactivity limit: every progress or stem event restarts it.
   */
  timeoutMs?: number;
  /** Aborting during the capture cancels it on the host; later, it stops before applying. */
  signal?: AbortSignal;
  build?: SessionBuilder;
}

export interface AutomixOutcome {
  ok: boolean;
  cancelled?: boolean;
  message: string;
  targetLufs: number;
  measuredLufs?: number;
  notes: string[];
  result?: AutomixResult;
}

export interface AutomixProfileOption { id: string; name: string }

/** Every engine profile, for the picker. */
export function automixProfiles(): AutomixProfileOption[] {
  return Object.values(PROFILES).map((p) => ({ id: p.id, name: p.name }));
}

/** Runs the engine on the calling thread (tests; fallback when no Worker). */
export const buildInline: SessionBuilder = async (capture, opts) => {
  const s: HostSession = buildHostSession(capture, opts);
  return { session: s.session, sessionJson: s.sessionJson, bindings: s.bindings, notes: s.notes };
};

/**
 * Ceiling on the worker analysis. Generous next to a real run, but finite: the
 * panel cannot cancel a build, so an un-settling worker has to be bounded here.
 */
const AUTOMIX_WORKER_TIMEOUT_MS = 120_000;

/**
 * Runs the engine in a module worker so a several-second analysis does not
 * freeze the UI. Falls back to inline when workers are unavailable.
 */
export const buildInWorker: SessionBuilder = (capture, opts) => {
  let worker: Worker;
  try {
    worker = new Worker(new URL("./automix.worker.ts", import.meta.url), { type: "module" });
  } catch {
    return buildInline(capture, opts);
  }
  return new Promise<BuiltSession>((resolve, reject) => {
    // Without this the promise never settles if the worker dies without
    // firing onerror (an OOM kill, for instance). The panel then sits on
    // "Analysing…" forever with Run disabled and Cancel unreachable, because
    // the cancel signal is only checked after this await resolves.
    const timer = setTimeout(() => {
      worker.terminate();
      reject(new Error("the automix analysis timed out"));
    }, AUTOMIX_WORKER_TIMEOUT_MS);

    const finish = () => clearTimeout(timer);

    worker.onmessage = (e: MessageEvent<{ ok: true; built: BuiltSession } | { ok: false; error: string }>) => {
      worker.terminate();
      finish();
      if (e.data.ok) resolve(e.data.built);
      else reject(new Error(e.data.error));
    };
    worker.onerror = (e) => {
      worker.terminate();
      finish();
      reject(new Error(e.message || "the automix worker failed"));
    };
    worker.postMessage({ capture, opts });
  });
};

function waitFor<T>(
  subscribe: (cb: (v: T) => void) => () => void,
  trigger: () => Promise<boolean>,
  timeoutMs: number,
  what: string,
  extra?: (keepAlive: () => void) => (() => void)[],
): Promise<T> {
  return new Promise<T>((resolve, reject) => {
    const offs: (() => void)[] = [];
    let timer: ReturnType<typeof setTimeout>;
    const done = () => { clearTimeout(timer); offs.forEach((off) => off()); };
    const arm = () => {
      clearTimeout(timer);
      timer = setTimeout(() => { done(); reject(new Error(`${what} timed out`)); }, timeoutMs);
    };
    arm();
    if (extra) offs.push(...extra(arm));
    offs.push(subscribe((v) => { done(); resolve(v); }));
    trigger().then(
      (accepted) => { if (!accepted) { done(); reject(new Error(`the host refused: ${what}`)); } },
      (err: unknown) => { done(); reject(err instanceof Error ? err : new Error(String(err))); },
    );
  });
}

function toCapture(stems: AutomixStemEvent[], summary: AutomixCapturedEvent): HostCapture {
  return {
    bpm: summary.bpm,
    hostSampleRate: summary.hostSampleRate,
    masterGain: summary.masterGain,
    userMasterGain: summary.userMasterGain,
    seconds: summary.seconds,
    songSeconds: summary.songSeconds,
    windows: summary.windows,
    stems: [...stems]
      .sort((a, b) => a.index - b.index)
      .map((s) => ({
        hostTrack: s.hostTrack, isDrums: s.isDrums, drumChannel: s.drumChannel, name: s.name, roleHint: s.roleHint,
        gain: s.gain, sampleRate: s.sampleRate, frames: s.frames, pcm16: s.pcm16,
      })),
  };
}

const LOUDNESS_TOLERANCE_LU = 0.5;
const MAX_CORRECTIONS = 2;

export async function runAutomix(
  host: AutomixHost,
  opts: AutomixRunOptions,
  onPhase: (phase: AutomixPhase, detail?: string) => void = () => {},
): Promise<AutomixOutcome> {
  const timeoutMs = opts.timeoutMs ?? 300_000;
  const build = opts.build ?? buildInline;
  const fail = (message: string, notes: string[] = [], result?: AutomixResult): AutomixOutcome =>
    ({ ok: false, message, targetLufs: opts.targetLufs, notes, result });
  const cancelled = (): AutomixOutcome =>
    ({ ok: false, cancelled: true, message: "Automix cancelled; your mix is unchanged.", targetLufs: opts.targetLufs, notes: [] });

  try {
    if (opts.signal?.aborted) return cancelled();
    onPhase("capturing");
    const stems: AutomixStemEvent[] = [];
    const onAbort = () => { void host.automixCancelCapture().catch(() => false); };
    opts.signal?.addEventListener("abort", onAbort);
    let summary: AutomixCapturedEvent;
    try {
      summary = await waitFor<AutomixCapturedEvent>(
        (cb) => host.onAutomixCaptured(cb),
        () => host.automixCaptureStems(opts.seconds ?? 60),
        timeoutMs, "stem capture",
        (keepAlive) => [
          host.onAutomixStem((st) => { stems.push(st); keepAlive(); }),
          host.onAutomixProgress((p) => { keepAlive(); onPhase("capturing", `${p.index + 1}/${p.count} ${p.name}`); }),
        ],
      );
    } finally {
      opts.signal?.removeEventListener("abort", onAbort);
    }
    if (summary.cancelled || opts.signal?.aborted) return cancelled();
    if (!summary.ok) return fail(summary.message || "stem capture failed");
    if (stems.length !== summary.count) return fail(`stem capture lost stems (${stems.length} of ${summary.count} arrived)`);

    onPhase("analysing", `${stems.length} stems`);
    const built = await build(toCapture(stems, summary), { profile: opts.profile, masterTargetLufs: opts.targetLufs });
    if (opts.signal?.aborted) return cancelled();   // last point before the mix changes

    const apply = (json: string) =>
      waitFor<AutomixResult>((cb) => host.onAutomixResult(cb), () => host.automixApplySession(json, built.bindings), timeoutMs, "applying the mix");

    onPhase("applying");
    let result = await apply(built.sessionJson);
    if (!result.ok) return fail(result.failed[0] ?? "the host could not apply the mix", built.notes, result);

    let measuredLufs: number | undefined;
    for (let pass = 0; pass <= MAX_CORRECTIONS; pass++) {
      onPhase("measuring");
      const m = await waitFor<AutomixMeasurement>((cb) => host.onAutomixMeasured(cb), () => host.automixMeasure(), timeoutMs, "measuring loudness");
      if (!m.ok || !Number.isFinite(m.lufs)) {
        return { ok: true, message: `Mix applied; loudness not measured (${m.message}).`, targetLufs: opts.targetLufs, notes: built.notes, result };
      }
      measuredLufs = m.lufs;
      if (Math.abs(m.lufs - opts.targetLufs) <= LOUDNESS_TOLERANCE_LU || pass === MAX_CORRECTIONS) break;

      onPhase("correcting", `${m.lufs.toFixed(1)} LUFS`);
      correctDrive(built.session, m.lufs, opts.targetLufs);
      result = await apply(serializeOverlaySession(built.session));
      if (!result.ok) return fail(result.failed[0] ?? "the loudness correction could not be applied", built.notes, result);
    }

    const hit = measuredLufs !== undefined && Math.abs(measuredLufs - opts.targetLufs) <= LOUDNESS_TOLERANCE_LU;
    return {
      ok: true,
      message: measuredLufs === undefined ? "Mix applied."
        : hit ? `Mix applied at ${measuredLufs.toFixed(1)} LUFS.`
        : `Mix applied at ${measuredLufs.toFixed(1)} LUFS (target ${opts.targetLufs}; the limiter could not get closer).`,
      targetLufs: opts.targetLufs,
      measuredLufs,
      notes: [...built.notes, ...result.warnings],
      result,
    };
  } catch (err) {
    return fail(err instanceof Error ? err.message : String(err));
  }
}
