// In-app automix: turns the host's stem capture (ChordStudio `automixCaptureStems`
// -> `automixStem` events) into the session + bindings `automixApplySession`
// takes. Pure and synchronous, so the webui can run it on a worker or inline
// and vitest can pin every number.
//
// Host facts that shape this:
//  * Stems are post-fader and post-master (they are what the user hears), so
//    the plan's per-track gain is relative to the fader the stem was made at,
//    and host inserts (pre-fader) need an input trim to see the stem level.
//  * The drum machine mixes its own output channels: automix sets each
//    channel's volume/pan (DrumChannel), but cannot host inserts on them, so a
//    drum channel's EQ/compression is reported, not applied.
//  * Ducking: a host track can duck under a drum channel (Track::setDuck, the
//    twin of the reference `duck` stage). An 808/bass keyed by a drum-channel
//    kick is realised; any other key stays a reported gap.
//  * A capture with one combined drum stem (older hosts) cannot set drum
//    levels: the drums become the anchor instead and keep their level.

import { automix } from "../../engine/automix.js";
import type { AutomixResult, TrackRole } from "../../plan/schema.js";
import { decodePcm16Base64 } from "../../io/wav.js";
import { designHighpass, designLowpass, processBiquad } from "../../dsp/biquad.js";
import { DETECTION_BLOCK } from "../../render/chain.js";
import { mapToOverlay, serializeOverlaySession, type OverlaySession } from "./overlay.js";

/** One `automixStem` event from the host (MainComponent_Automix.cpp). */
export interface HostStem {
  hostTrack: number;
  isDrums: boolean;
  /** Drum-machine output channel 0..23 (settable level, can key a duck); absent = one combined drum stem. */
  drumChannel?: number;
  name: string;
  roleHint: string;
  /** The fader the stem was made at: track gain, or the drum channel's volume. */
  gain: number;
  sampleRate: number;
  frames: number;
  /** Mono signed 16-bit LE, base64. */
  pcm16: string;
}

/** The `automixCaptured` summary plus the stems that preceded it. */
export interface HostCapture {
  bpm: number;
  hostSampleRate: number;
  /** Master gain baked into every stem (1 on current hosts: stems skip the master). */
  masterGain: number;
  /** The master fader when captured (current hosts). */
  userMasterGain?: number;
  /** Seconds analysed (representative windows, joined). */
  seconds: number;
  /** Length of the whole song, when the host reports it. */
  songSeconds?: number;
  windows?: number;
  stems: HostStem[];
}

export interface HostBinding { trackId: string; hostTrackIndex: number; hostName: string }

export interface HostSessionOptions {
  profile: string;
  masterTargetLufs?: number;
}

export interface HostSession {
  session: OverlaySession;
  /** What `automixApplySession` takes. Re-serialize after correctDrive(). */
  sessionJson: string;
  bindings: HostBinding[];
  result: AutomixResult;
  /** Plain-language notes for the user: what was kept, clamped or skipped. */
  notes: string[];
}

const HOST_TRACK_GAIN_MAX = 1.5;   // Track::gain clamp (OverlayApplier.cpp; +3.52 dB)
const HOST_MASTER_GAIN_MAX = 2.0;
const HOST_MAX_INSERTS = 12;       // Track::kMaxInserts
const HOST_SUBMIXES = 8;           // AudioEngine::kNumSubmixes
const DRUM_SEND_SUBMIXES = [0, 1]; // pad sends feed these; never park drum processing here
const DRUM_CHANNEL_GAIN_MAX = 2.0; // DrumChannel::volume (+6 dB)
const DRUM_CHANNELS = 24;          // cs::kDrumChannelCount
const DRUMS_ID = "drums";

const ROLES: ReadonlySet<string> = new Set<TrackRole>([
  "leadVocal", "rapVocal", "bgVocal", "adlib", "kick", "snare", "hats", "perc",
  "808", "bass", "keys", "pad", "sample", "guitar", "fx", "other",
]);

export const trackIdFor = (s: Pick<HostStem, "hostTrack" | "isDrums" | "drumChannel">): string =>
  s.isDrums ? (s.drumChannel !== undefined && s.drumChannel >= 0 ? `d${s.drumChannel}` : DRUMS_ID) : `t${s.hostTrack}`;

const dbOf = (g: number) => 20 * Math.log10(Math.max(g, 1e-9));

/**
 * The reference duck's threshold (render/chain.ts): the median of the key's
 * 40-150 Hz block peaks, in dBFS of the signal it was measured on.
 */
export function duckKeyThresholdDb(key: Float32Array, fs: number, band: [number, number]): number {
  let x = processBiquad(key, designHighpass(fs, band[0]));
  x = processBiquad(x, designLowpass(fs, band[1]), new Float64Array(x.length));
  const peaks: number[] = [];
  for (let b = 0; b * DETECTION_BLOCK < x.length; b++) {
    let peak = 0;
    const end = Math.min(x.length, (b + 1) * DETECTION_BLOCK);
    for (let i = b * DETECTION_BLOCK; i < end; i++) peak = Math.max(peak, Math.abs(x[i]));
    peaks.push(dbOf(peak));
  }
  peaks.sort((a, b) => a - b);
  return peaks[Math.floor(peaks.length / 2)] ?? -40;
}

export function buildHostSession(capture: HostCapture, opts: HostSessionOptions): HostSession {
  const notes: string[] = [];
  const stems = capture.stems.filter((s) => s.frames > 0 && s.pcm16.length > 0);
  if (stems.length === 0) throw new Error("no audible stems to automix");
  const fs = stems[0].sampleRate;
  if (!(fs > 0) || stems.some((s) => s.sampleRate !== fs)) throw new Error("stems must share one sample rate");
  if (!(capture.bpm > 0)) throw new Error("capture has no tempo");
  const combined = stems.filter((s) => s.isDrums && !(s.drumChannel !== undefined && s.drumChannel >= 0));
  if (combined.length > 1) throw new Error("more than one drum-machine stem");
  if (combined.length === 1 && stems.some((s) => s.isDrums && s.drumChannel !== undefined && s.drumChannel >= 0)) {
    throw new Error("a combined drum stem and per-channel drum stems in one capture");
  }
  const seenTracks = new Set<number>();
  const seenDrum = new Set<number>();
  for (const s of stems) {
    if (s.isDrums) {
      if (s.drumChannel === undefined || s.drumChannel < 0) continue;
      if (!Number.isInteger(s.drumChannel) || s.drumChannel >= DRUM_CHANNELS) throw new Error(`stem "${s.name}" has an invalid drum channel`);
      if (seenDrum.has(s.drumChannel)) throw new Error(`drum channel ${s.drumChannel} captured twice`);
      seenDrum.add(s.drumChannel);
      continue;
    }
    if (!Number.isInteger(s.hostTrack) || s.hostTrack < 0) throw new Error(`stem "${s.name}" has no host track`);
    if (seenTracks.has(s.hostTrack)) throw new Error(`host track ${s.hostTrack} captured twice`);
    seenTracks.add(s.hostTrack);
  }

  const tracks = stems.map((s) => ({
    id: trackIdFor(s),
    name: s.name,
    roleHint: ROLES.has(s.roleHint) ? (s.roleHint as TrackRole) : undefined,
    channels: decodePcm16Base64(s.pcm16, 1),
    sampleRate: fs,
  }));

  const result = automix({ tracks, bpm: capture.bpm, sampleRate: fs },
    { profile: opts.profile, masterTargetLufs: opts.masterTargetLufs });
  const sources = new Map(tracks.map((t) => [t.id, t.channels] as [string, Float32Array[]]));
  const session = mapToOverlay(result, sources, { irSampleRate: capture.hostSampleRate > 0 ? capture.hostSampleRate : undefined });

  // Anchor on the drums (see header). Work in dB off the plan's own faders,
  // not the adapter's host gains: those are already split at the host's
  // +3.52 dB fader limit, with the rest moved into a Channel Strip output.
  const planFader = new Map(result.plan.tracks.map((t) => [t.trackId, t.faderDb.value]));
  const drumChannel = session.channels.find((c) => c.trackId === DRUMS_ID);
  const anchorDb = drumChannel ? (planFader.get(DRUMS_ID) ?? 0) : 0;
  if (drumChannel) {
    const skipped = drumChannel.inserts.length;
    session.channels = session.channels.filter((c) => c !== drumChannel);
    notes.push(`Drum machine: level kept where you set it (everything else is balanced against it)${skipped ? `; its ${skipped} processor(s) were not applied, because the drum machine has no mixer channel` : ""}.`);
  }

  const stemById = new Map(stems.map((s) => [trackIdFor(s), s]));
  const masterDb = 20 * Math.log10(Math.max(capture.masterGain, 1e-6));

  // Drum-machine channels: volume/pan, plus processing. Stem = raw x volume x
  // master; the plan wants stem x g before the master, and the host's master
  // gain becomes master x plan master below, so new volume = volume x g. A
  // channel carrying processors renders through a dedicated submix (its chain
  // is calibrated on the stem, so it gets the same input trim tracks get);
  // submixes 0/1 carry the pad sends and every bus already owns one, so a
  // channel with nowhere to go keeps reporting its processors as a gap.
  const usedSubmix = new Set<number>([...DRUM_SEND_SUBMIXES, ...session.submixes.map((s) => s.index)]);
  const takeSubmix = (): number => {
    for (let s = 0; s < HOST_SUBMIXES; s++) if (!usedSubmix.has(s)) { usedSubmix.add(s); return s; }
    return -1;
  };
  const drumChannels: NonNullable<OverlaySession["drumChannels"]> = [];
  const drumVolumeRatio = new Map<string, number>();   // trackId -> new volume / captured volume
  let droppedDrumInserts = 0;
  let routedDrumChannels = 0;
  for (const c of session.channels.filter((x) => /^d\d+$/.test(x.trackId))) {
    const stem = stemById.get(c.trackId)!;
    const g = Math.pow(10, (planFader.get(c.trackId) ?? 0) / 20);
    const wanted = stem.gain * g;
    const volume = Math.min(DRUM_CHANNEL_GAIN_MAX, wanted);
    if (wanted > DRUM_CHANNEL_GAIN_MAX + 1e-9) notes.push(`${stem.name}: wanted ${dbOf(wanted).toFixed(1)} dB of drum-channel volume, the drum mixer tops out at +6 dB; it will sit ${dbOf(wanted / DRUM_CHANNEL_GAIN_MAX).toFixed(1)} dB low.`);
    let outputSubmix = -1;
    if (c.inserts.length > 0) {
      const sub = takeSubmix();
      if (sub < 0) {
        droppedDrumInserts += c.inserts.length;
        notes.push(`${stem.name}: ${c.inserts.length} drum-channel processor(s) not applied (no free submix: 0/1 carry pad sends and the rest are taken).`);
      } else {
        // Chain input wants stem x g; it sees raw x new volume.
        const wantDb = dbOf(Math.max(stem.gain, 1e-9)) + (planFader.get(c.trackId) ?? 0) + masterDb;
        const trimDb = wantDb - dbOf(Math.max(volume, 1e-9));
        const inserts = [...c.inserts];
        const first = inserts[0];
        let trimmed: string | null = null;
        if (first.plugin === "OverlayChannelStrip") {
          const input = ((first.params["input"] as number) ?? 0) + trimDb;
          first.params["input"] = Math.round(Math.max(-24, Math.min(24, input)) * 100) / 100;
          if (Math.abs(input - (first.params["input"] as number)) > 0.05) {
            trimmed = `its fader was ${trimDb.toFixed(1)} dB from unity when captured, beyond the Channel Strip's ±24 dB input trim; its compression will not match the plan exactly`;
          }
        } else if (inserts.length < HOST_MAX_INSERTS) {
          inserts.unshift({ plugin: "OverlayChannelStrip", purpose: `drum:${c.trackId} input trim`, fromStages: [], params: { input: Math.round(Math.max(-24, Math.min(24, trimDb)) * 100) / 100 } });
          if (Math.abs(trimDb) > 24.05) {
            trimmed = `its fader was ${trimDb.toFixed(1)} dB from unity when captured, beyond the Channel Strip's ±24 dB input trim; its compression will not match the plan exactly`;
          }
        } else if (Math.abs(trimDb) > 0.05) {
          droppedDrumInserts += inserts.length;
          notes.push(`${stem.name}: ${inserts.length} drum-channel processor(s) not applied (no free insert slot for an input trim; the chain would run ${(-trimDb).toFixed(1)} dB hotter than the plan assumed).`);
          drumChannels.push({ channel: stem.drumChannel!, gainLinear: Math.round(volume * 10000) / 10000, pan01: c.pan01, outputSubmix });
          drumVolumeRatio.set(c.trackId, stem.gain > 0 ? volume / stem.gain : 1);
          continue;
        }
        if (trimmed) notes.push(`${stem.name}: ${trimmed}.`);
        // The submix fader carries sqrt(2): a unity submix at centre pan is
        // -3 dB per side (the host's constant-power pan law), and this submix
        // is dedicated 1:1, so the compensation restores unity exactly.
        session.submixes.push({ index: sub, bus: "drum", name: stem.name, gainLinear: Math.SQRT2, pan01: 0.5, inserts });
        outputSubmix = sub;
        routedDrumChannels++;
        notes.push(`${stem.name}: drum-channel processing runs on submix ${sub + 1} (its fader sits at +3 dB to undo the submix pan law; the chain itself sees the stem level).`);
      }
    }
    drumChannels.push({ channel: stem.drumChannel!, gainLinear: Math.round(volume * 10000) / 10000, pan01: c.pan01, outputSubmix });
    drumVolumeRatio.set(c.trackId, stem.gain > 0 ? volume / stem.gain : 1);
  }
  session.channels = session.channels.filter((x) => !/^d\d+$/.test(x.trackId));
  if (drumChannels.length > 0) {
    session.drumChannels = drumChannels;
    notes.push(`Drum machine: ${drumChannels.length} channel level(s) and pan(s) set${routedDrumChannels ? `, ${routedDrumChannels} channel(s) processed on dedicated submix(es)` : ""}${droppedDrumInserts ? `; ${droppedDrumInserts} drum-channel processor(s) not applied (no room)` : ""}.`);
  }

  const bindings: HostBinding[] = [];
  const hostMaxDb = 20 * Math.log10(HOST_TRACK_GAIN_MAX);
  // Per track, for duck-key thresholds below: the trim the stem was measured
  // under (fader x master at capture), and the static gain from raw audio to
  // the duck-key tap (trims, fader, strip output). Compression on the key
  // track still shifts its envelope; that residual is disclosed per duck.
  const trimDbOf = new Map<string, number>();
  const staticDbOf = new Map<string, number>();
  for (const c of session.channels) {
    const stem = stemById.get(c.trackId);
    if (!stem) throw new Error(`session channel ${c.trackId} has no captured stem`);
    // Host path: source -> inserts -> fader -> (sum with the untouched drums) -> master chain -> master gain.
    // The stem the plan was made from is source x fader x master, and every threshold in the chain is
    // calibrated on that level, but host inserts see the source BEFORE the fader. So:
    //  1. trim the chain input by fader x master (first Channel Strip "input"), so the chain sees the stem;
    //  2. new fader = g / (master x anchor): the balance against the drums the plan chose;
    //  3. new master = master x anchor x plan master (below), which puts the drums where the plan put them.
    const trimDb = 20 * Math.log10(Math.max(stem.gain, 1e-6)) + masterDb;
    trimDbOf.set(c.trackId, trimDb);
    let faderExtraDb = 0;
    let trimAppliedDb = 0;   // static gain actually added at the chain input
    const first = c.inserts[0];
    if (!first) {
      faderExtraDb = trimDb;                        // no chain: the trim is just gain
    } else if (first.plugin === "OverlayChannelStrip") {
      const before = (first.params["input"] as number) ?? 0;
      const input = before + trimDb;
      first.params["input"] = Math.round(Math.max(-24, Math.min(24, input)) * 100) / 100;
      trimAppliedDb = (first.params["input"] as number) - before;
      if (Math.abs(input - (first.params["input"] as number)) > 0.05) {
        notes.push(`${stem.name}: its fader was ${trimDb.toFixed(1)} dB from unity when captured, beyond the Channel Strip's ±24 dB input trim; its compression will not match the plan exactly.`);
      }
    } else if (c.inserts.length < HOST_MAX_INSERTS) {
      const applied = Math.round(Math.max(-24, Math.min(24, trimDb)) * 100) / 100;
      c.inserts.unshift({ plugin: "OverlayChannelStrip", purpose: `track:${c.trackId} input trim`, fromStages: [], params: { input: applied } });
      trimAppliedDb = applied;
    } else {
      faderExtraDb = trimDb;
      notes.push(`${stem.name}: no free insert slot for an input trim; its chain runs ${(-trimDb).toFixed(1)} dB hotter than the plan assumed.`);
    }

    const fader = planFader.get(c.trackId) ?? 20 * Math.log10(Math.max(c.gainLinear, 1e-12));
    const inStripDb = fader - Math.min(fader, hostMaxDb);          // what the adapter already moved
    const wantedDb = fader - anchorDb - masterDb + faderExtraDb;
    const onFaderDb = wantedDb - inStripDb;
    const hostDb = Math.min(onFaderDb, hostMaxDb);
    c.gainLinear = Math.round(Math.pow(10, hostDb / 20) * 10000) / 10000;
    const overflow = onFaderDb - hostDb;
    let stripOutDb = 0;
    if (overflow > 1e-6) {
      let strip = [...c.inserts].reverse().find((i) => i.plugin === "OverlayChannelStrip");
      if (!strip) {
        strip = { plugin: "OverlayChannelStrip", purpose: `track:${c.trackId} gain`, fromStages: [], params: {} };
        c.inserts.push(strip);
      }
      const before = (strip.params["output"] as number) ?? 0;
      const out = before + overflow;
      strip.params["output"] = Math.round(Math.min(24, out) * 100) / 100;
      stripOutDb = (strip.params["output"] as number) - before;
      if (out > 24) notes.push(`${stem.name}: needs ${(out - 24).toFixed(1)} dB more gain than the fader and Channel Strip output can give; it will sit that much low.`);
    }
    // Static gain from raw audio to the duck-key tap (chain trims, fader,
    // strip output). The tap is post-insert, so compression on this track
    // still shifts a duck keyed by it; that residual is disclosed per duck.
    staticDbOf.set(c.trackId, trimAppliedDb + 20 * Math.log10(Math.max(c.gainLinear, 1e-12)) + stripOutDb);
    bindings.push({ trackId: c.trackId, hostTrackIndex: stem.hostTrack, hostName: stem.name });
  }

  // Ducking, after trims and faders are final: the threshold has to move from
  // the stem it was measured on into the host's key domain.
  const masterDbForKey = dbOf(capture.masterGain);
  for (const c of session.channels) {
    const duck = result.plan.tracks.find((t) => t.trackId === c.trackId)?.chain.find((st) => st.type === "duck");
    if (!duck || duck.type !== "duck") continue;
    const key = stemById.get(duck.keyTrackId);
    if (!key) continue;
    const keyAudio = sources.get(duck.keyTrackId)![0];
    const thrStem = duckKeyThresholdDb(keyAudio, fs, duck.keyBand);
    if (key.isDrums && key.drumChannel !== undefined && key.drumChannel >= 0) {
      // Threshold where the reference measured it (the key stem), moved into
      // the host's key domain: the key tap is the drum channel after its NEW
      // volume and before the master, i.e. stem x (new/old volume) / master.
      const thresholdDb = thrStem + dbOf(drumVolumeRatio.get(duck.keyTrackId) ?? 1) - masterDbForKey;
      c.duck = {
        keyDrumChannel: key.drumChannel,
        depthDb: Math.round(duck.depthDb.value * 100) / 100,
        thresholdDb: Math.round(Math.max(-90, Math.min(0, thresholdDb)) * 100) / 100,
        attackMs: duck.attackMs.value,
        releaseMs: Math.round(duck.releaseMs.value * 10) / 10,
      };
      session.gaps = session.gaps.filter((gp) => !(gp.where === `track:${c.trackId}` && gp.stage.endsWith(":duck")));
      notes.push(`${stemById.get(c.trackId)!.name}: ducks ${c.duck.depthDb} dB under ${key.name} (${c.duck.attackMs} ms in, ${c.duck.releaseMs} ms out).`);
    } else if (!key.isDrums) {
      // Track key: the tap is the key track post-insert, so the threshold
      // moves by that chain's static gain. Its compression is not mirrored.
      const thresholdDb = thrStem + (staticDbOf.get(duck.keyTrackId) ?? 0) - (trimDbOf.get(duck.keyTrackId) ?? 0);
      c.duck = {
        keyTrack: key.hostTrack,
        depthDb: Math.round(duck.depthDb.value * 100) / 100,
        thresholdDb: Math.round(Math.max(-90, Math.min(0, thresholdDb)) * 100) / 100,
        attackMs: duck.attackMs.value,
        releaseMs: Math.round(duck.releaseMs.value * 10) / 10,
      };
      session.gaps = session.gaps.filter((gp) => !(gp.where === `track:${c.trackId}` && gp.stage.endsWith(":duck")));
      notes.push(`${stemById.get(c.trackId)!.name}: ducks ${c.duck.depthDb} dB under ${key.name} (${c.duck.attackMs} ms in, ${c.duck.releaseMs} ms out; key-track compression not mirrored in the threshold).`);
    }
    // Anything else (a combined-drum-stem key, an unknown stem): the gap stays.
  }

  const anchor = Math.pow(10, anchorDb / 20);
  const master = capture.masterGain * anchor * session.master.hostMasterGain;
  session.master.hostMasterGain = Math.min(HOST_MASTER_GAIN_MAX, master);
  if (master > HOST_MASTER_GAIN_MAX + 1e-9) notes.push("Master gain hit the host's +6 dB limit; the loudness pass will make up the rest with the limiter drive.");
  if (capture.userMasterGain !== undefined && Math.abs(dbOf(session.master.hostMasterGain) - dbOf(capture.userMasterGain)) >= 0.1) {
    notes.push(`Master fader ${dbOf(capture.userMasterGain).toFixed(1)} → ${dbOf(session.master.hostMasterGain).toFixed(1)} dB: the automix limiter now sets the ceiling.`);
  }
  if (capture.seconds > 0) {
    notes.push(capture.songSeconds && capture.songSeconds > capture.seconds + 0.5
      ? `Analysed ${Math.round(capture.seconds)} s of the ${Math.round(capture.songSeconds)} s song (${capture.windows ?? 1} representative excerpt(s) covering every part).`
      : `Analysed the whole song (${Math.round(capture.seconds)} s).`);
  }

  return { session, sessionJson: serializeOverlaySession(session), bindings, result, notes };
}
