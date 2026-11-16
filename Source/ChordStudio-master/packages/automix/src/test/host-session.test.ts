import { describe, expect, it } from "vitest";
import { buildHostSession, duckKeyThresholdDb, trackIdFor, type HostCapture, type HostStem } from "../adapters/overlay/host.js";
import { correctDrive, mapToOverlay, type OverlayInstance } from "../adapters/overlay/overlay.js";
import { decodePcm16Base64, encodePcm16Base64 } from "../io/wav.js";
import { bass808, kickLike, sine, vocalLike } from "./synth.js";

const FS = 24000;        // what the host captures at (MainComponent_Automix.cpp kStemRate)
const HOST_FS = 48000;
const BPM = 92;
const SECS = 8;

function stem(hostTrack: number, name: string, roleHint: string, audio: Float32Array, gain = 1, isDrums = false): HostStem {
  return { hostTrack, isDrums, name, roleHint, gain, sampleRate: FS, frames: audio.length, pcm16: encodePcm16Base64([audio]) };
}

function capture(overrides: Partial<HostCapture> = {}, stems?: HostStem[]): HostCapture {
  return {
    bpm: BPM, hostSampleRate: HOST_FS, masterGain: 0.85, seconds: SECS,
    stems: stems ?? [
      stem(-2, "Drums", "kick", kickLike(BPM, SECS, FS), 1, true),
      stem(0, "Bass", "bass", bass808(BPM, SECS, FS, 0.4), 0.8),
      stem(1, "Piano", "keys", sine(330, SECS, FS, 0.2), 1.0),
      stem(6, "Lead", "sample", vocalLike(SECS, FS, 0.3), 0.5),
    ],
    ...overrides,
  };
}

const db = (g: number) => 20 * Math.log10(g);

describe("buildHostSession (in-app automix)", () => {
  const cap = capture();
  const built = buildHostSession(cap, { profile: "pensado", masterTargetLufs: -14 });
  const fader = new Map(built.result.plan.tracks.map((t) => [t.trackId, t.faderDb.value]));
  const anchorDb = fader.get("drums")!;

  it("binds every channel to its host track and drops the drum machine's channel", () => {
    expect(built.session.channels.map((c) => c.trackId).sort()).toEqual(["t0", "t1", "t6"]);
    expect(built.bindings).toEqual(expect.arrayContaining([
      { trackId: "t0", hostTrackIndex: 0, hostName: "Bass" },
      { trackId: "t1", hostTrackIndex: 1, hostName: "Piano" },
      { trackId: "t6", hostTrackIndex: 6, hostName: "Lead" },
    ]));
    expect(built.notes.some((n) => n.startsWith("Drum machine"))).toBe(true);
  });

  it("uses the host's role hints", () => {
    const roles = Object.fromEntries(built.result.plan.tracks.map((t) => [t.trackId, t.role]));
    expect(roles).toMatchObject({ drums: "kick", t0: "bass", t1: "keys", t6: "sample" });
  });

  // The adapter's own mapping of the same plan: what buildHostSession started from.
  const tracksIn = cap.stems.map((s) => ({ id: trackIdFor(s), name: s.name, channels: decodePcm16Base64(s.pcm16, 1), sampleRate: FS }));
  const plain = mapToOverlay(built.result, new Map(tracksIn.map((t) => [t.id, t.channels])), { irSampleRate: HOST_FS });
  const stripOut = (ins: OverlayInstance[]) => ((([...ins].reverse().find((i) => i.plugin === "OverlayChannelStrip")?.params.output) as number) ?? 0);

  it("trims each chain's input to the stem level it was calibrated on (host inserts are pre-fader)", () => {
    for (const c of built.session.channels) {
      const s = cap.stems.find((x) => trackIdFor(x) === c.trackId)!;
      const before = plain.channels.find((p) => p.trackId === c.trackId)!;
      const trim = db(s.gain) + db(cap.masterGain);
      expect(c.inserts[0].plugin).toBe("OverlayChannelStrip");
      const was = before.inserts[0]?.plugin === "OverlayChannelStrip" ? ((before.inserts[0].params.input as number) ?? 0) : 0;
      expect(c.inserts[0].params.input as number).toBeCloseTo(Math.max(-24, Math.min(24, was + trim)), 1);
    }
  });

  it("keeps the plan's balance against the untouched drums", () => {
    for (const c of built.session.channels) {
      const before = plain.channels.find((p) => p.trackId === c.trackId)!;
      const f = fader.get(c.trackId)!;
      // Post-chain gain = fader + whatever moved into the last strip output beyond the adapter's own split.
      const postChainDb = db(c.gainLinear) + (stripOut(c.inserts) - stripOut(before.inserts)) + (f - Math.min(f, db(1.5)));
      expect(postChainDb).toBeCloseTo(f - anchorDb - db(cap.masterGain), 1);
    }
  });

  it("sets master so the drums land where the plan put them", () => {
    const expected = cap.masterGain * Math.pow(10, anchorDb / 20);
    // session.master.hostMasterGain = captured master x anchor x plan master (plan master is 1 in v1)
    expect(built.session.master.hostMasterGain).toBeCloseTo(Math.min(2, expected), 3);
  });

  it("without drums the anchor is unity and master only carries the captured gain", () => {
    const noDrums = capture({}, cap.stems.filter((s) => !s.isDrums));
    const b = buildHostSession(noDrums, { profile: "pensado", masterTargetLufs: -14 });
    expect(b.session.master.hostMasterGain).toBeCloseTo(0.85, 3);
    expect(b.notes.some((n) => n.startsWith("Drum machine"))).toBe(false);
  });

  it("moves fader gain past the host's +3.5 dB limit into a Channel Strip output", () => {
    // Captured with the master pulled down 20 dB: the faders must come up 20 dB to keep the balance.
    const b = buildHostSession(capture({ masterGain: 0.1 }), { profile: "pensado", masterTargetLufs: -14 });
    const plainLow = mapToOverlay(b.result, new Map(tracksIn.map((t) => [t.id, t.channels])), { irSampleRate: HOST_FS });
    let moved = 0;
    for (const c of b.session.channels) {
      const before = plainLow.channels.find((p) => p.trackId === c.trackId)!;
      const f = b.result.plan.tracks.find((t) => t.trackId === c.trackId)!.faderDb.value;
      const want = f - b.result.plan.tracks.find((t) => t.trackId === "drums")!.faderDb.value + 20;
      if (want - (f - Math.min(f, db(1.5))) > db(1.5)) {
        expect(c.gainLinear).toBeCloseTo(1.5, 4);
        moved++;
      }
      const postChainDb = db(c.gainLinear) + (stripOut(c.inserts) - stripOut(before.inserts)) + (f - Math.min(f, db(1.5)));
      expect(postChainDb).toBeCloseTo(want, 1);
    }
    expect(moved).toBeGreaterThan(0);
  });

  it("generates the reverb IR at the host rate and serializes the host wire form", () => {
    const wire = JSON.parse(built.sessionJson);
    expect(wire.files.length).toBeGreaterThan(0);
    for (const f of wire.files) {
      expect(f.sampleRate).toBe(HOST_FS);
      expect(typeof f.channels).toBe("number");
    }
    expect(wire.channels.map((c: { trackId: string }) => c.trackId).sort()).toEqual(["t0", "t1", "t6"]);
  });

  it("the drive loop re-serializes cleanly", () => {
    const b = buildHostSession(cap, { profile: "pensado", masterTargetLufs: -14 });
    correctDrive(b.session, -17, -14);
    expect(() => JSON.parse(JSON.stringify(b.session.master))).not.toThrow();
  });

  it("rejects captures it cannot map", () => {
    expect(() => buildHostSession(capture({}, []), { profile: "guru" })).toThrow(/no audible stems/);
    const dup = [stem(0, "Bass", "bass", sine(60, 2, FS)), stem(0, "Bass 2", "bass", sine(60, 2, FS))];
    expect(() => buildHostSession(capture({}, dup), { profile: "guru" })).toThrow(/twice/);
    const odd = [stem(0, "Bass", "bass", sine(60, 2, FS)), { ...stem(1, "Keys", "keys", sine(300, 2, FS)), sampleRate: 22050 }];
    expect(() => buildHostSession(capture({}, odd), { profile: "guru" })).toThrow(/sample rate/);
    expect(() => buildHostSession(capture({ bpm: 0 }), { profile: "guru" })).toThrow(/tempo/);
  });
});

describe("buildHostSession with per-channel drums (current hosts)", () => {
  const drumStem = (ch: number, name: string, audio: Float32Array, gain = 1): HostStem =>
    ({ ...stem(-100 - ch, name, "", audio, gain, true), drumChannel: ch });
  const cap: HostCapture = {
    bpm: BPM, hostSampleRate: HOST_FS, masterGain: 0.75, seconds: SECS, songSeconds: 120, windows: 5,
    stems: [
      drumStem(0, "Kick", kickLike(BPM, SECS, FS), 0.9),
      drumStem(1, "Snare", vocalLike(SECS, FS, 0.2), 1.0),
      stem(0, "Bass", "bass", bass808(BPM, SECS, FS, 0.5), 0.8),
      stem(1, "Piano", "keys", sine(330, SECS, FS, 0.2), 1.0),
    ],
  };
  const built = buildHostSession(cap, { profile: "guru", masterTargetLufs: -14 });
  const fader = new Map(built.result.plan.tracks.map((t) => [t.trackId, t.faderDb.value]));

  it("sets each drum channel's volume from the plan, and binds only host tracks", () => {
    expect(built.session.drumChannels?.map((d) => d.channel).sort()).toEqual([0, 1]);
    for (const d of built.session.drumChannels!) {
      const s = cap.stems.find((x) => x.drumChannel === d.channel)!;
      const want = Math.min(2, s.gain * Math.pow(10, fader.get(`d${d.channel}`)! / 20));
      expect(d.gainLinear).toBeCloseTo(want, 3);
    }
    expect(built.bindings.map((b) => b.hostTrackIndex).sort()).toEqual([0, 1]);
    expect(built.session.channels.some((c) => c.trackId.startsWith("d"))).toBe(false);
  });

  it("master carries only the captured master (no anchor when drum levels are settable)", () => {
    expect(built.session.master.hostMasterGain).toBeCloseTo(0.75, 3);
  });

  it("classifies drum channels by their pad names", () => {
    const roles = Object.fromEntries(built.result.plan.tracks.map((t) => [t.trackId, t.role]));
    expect(roles.d0).toBe("kick");
  });

  it("realises the 808/bass duck under the kick channel and drops the gap", () => {
    const planDuck = built.result.plan.tracks.find((t) => t.trackId === "t0")!.chain.find((s) => s.type === "duck");
    expect(planDuck, "the engine asked for a duck").toBeTruthy();
    const bass = built.session.channels.find((c) => c.trackId === "t0")!;
    expect(bass.duck?.keyDrumChannel).toBe(0);
    expect(bass.duck!.depthDb).toBeGreaterThan(0);
    expect(bass.duck!.thresholdDb).toBeLessThan(0);
    expect(built.session.gaps.some((g) => g.where === "track:t0" && g.stage.endsWith(":duck"))).toBe(false);
    const wire = JSON.parse(built.sessionJson);
    expect(wire.drumChannels).toHaveLength(2);
    expect(wire.channels.find((c: { trackId: string }) => c.trackId === "t0").duck.keyDrumChannel).toBe(0);
  });

  it("moves the duck threshold into the host key domain (new volume, before the master)", () => {
    const bass = built.session.channels.find((c) => c.trackId === "t0")!;
    const kick = cap.stems.find((s) => s.drumChannel === 0)!;
    const vol = built.session.drumChannels!.find((d) => d.channel === 0)!.gainLinear;
    const planDuck = built.result.plan.tracks.find((t) => t.trackId === "t0")!.chain.find((s) => s.type === "duck")!;
    const keyBand = (planDuck as { keyBand: [number, number] }).keyBand;
    const thrStem = duckKeyThresholdDb(decodePcm16Base64(kick.pcm16, 1)[0], FS, keyBand);
    expect(bass.duck!.thresholdDb).toBeCloseTo(Math.min(0, thrStem + db(vol / kick.gain) - db(0.75)), 1);
  });

  it("says how much of the song it heard", () => {
    expect(built.notes.some((n) => /Analysed 8 s of the 120 s song \(5 representative/.test(n))).toBe(true);
  });

  it("current hosts (stems skip the master): master fader goes to the plan's unity and says so", () => {
    const b = buildHostSession({ ...cap, masterGain: 1, userMasterGain: 0.75 }, { profile: "guru", masterTargetLufs: -14 });
    expect(b.session.master.hostMasterGain).toBeCloseTo(1, 6);
    expect(b.notes.some((n) => /Master fader -2\.5 → 0\.0 dB/.test(n))).toBe(true);
  });

  it("rejects a capture that mixes a combined drum stem with per-channel ones", () => {
    const bad = { ...cap, stems: [...cap.stems, stem(-2, "Drums", "kick", kickLike(BPM, SECS, FS), 1, true)] };
    expect(() => buildHostSession(bad, { profile: "guru" })).toThrow(/combined drum stem/);
  });

  it("routes drum channels carrying processors through dedicated submixes", () => {
    const tracksIn = cap.stems.map((s) => ({ id: trackIdFor(s), name: s.name, channels: decodePcm16Base64(s.pcm16, 1), sampleRate: FS }));
    const plain = mapToOverlay(built.result, new Map(tracksIn.map((t) => [t.id, t.channels])), { irSampleRate: HOST_FS });
    const withInserts = plain.channels.filter((c) => /^d\d+$/.test(c.trackId) && c.inserts.length > 0);
    expect(withInserts.length, "the fixture needs drum channels with processors").toBeGreaterThan(0);
    // Bus submixes from the pre-drum mapping: the drum entries below must not collide with these.
    const busTaken = new Set(plain.submixes.map((s) => s.index));
    for (const c of withInserts) {
      const dc = built.session.drumChannels!.find((d) => d.channel === Number(c.trackId.slice(1)))!;
      expect(dc.outputSubmix, `${c.trackId} renders off the drum bus`).toBeGreaterThanOrEqual(0);
      expect([0, 1], `${c.trackId} stays clear of the pad-send submixes`).not.toContain(dc.outputSubmix);
      expect(busTaken.has(dc.outputSubmix), `${c.trackId} gets its own submix`).toBe(false);
      const sub = built.session.submixes.find((s) => s.index === dc.outputSubmix)!;
      expect(sub.bus).toBe("drum");
      expect(sub.inserts.length).toBe(c.inserts.length);
      // Unity restored after the host's constant-power submix pan law.
      expect(sub.gainLinear).toBeCloseTo(Math.SQRT2, 6);
      expect(sub.pan01).toBe(0.5);
    }
    // One submix per routed channel: no sharing, no collisions with buses.
    const routes = built.session.drumChannels!.map((d) => d.outputSubmix).filter((s) => s >= 0);
    expect(new Set(routes).size).toBe(routes.length);
    expect(routes.every((s) => !busTaken.has(s) && s !== 0 && s !== 1)).toBe(true);
    const wire = JSON.parse(built.sessionJson);
    for (const d of wire.drumChannels) {
      expect(typeof d.outputSubmix).toBe("number");
    }
    expect(built.notes.some((n) => /dedicated submix/.test(n))).toBe(true);
  });

  it("reports drum processors as a gap only when no submix is free", () => {
    // Six kick-like drum channels plus the four bus submixes: three channels
    // fit in the free submixes (2, 6, 7), the rest stay reported, not applied.
    const many = Array.from({ length: 6 }, (_, ch) =>
      ({ ...stem(-100 - ch, `Kick${ch}`, "kick", kickLike(BPM, 2, FS), 1, true), drumChannel: ch }));
    const b = buildHostSession(capture({}, [...many, stem(0, "Bass", "bass", bass808(BPM, 2, FS, 0.5), 0.8)]),
      { profile: "guru", masterTargetLufs: -14 });
    const routed = b.session.drumChannels!.filter((d) => d.outputSubmix >= 0);
    const busTaken = new Set(b.session.submixes.filter((s) => s.bus !== "drum").map((s) => s.index));
    const free = [0, 1, 2, 3, 4, 5, 6, 7].filter((s) => !busTaken.has(s) && s !== 0 && s !== 1);
    expect(routed.length).toBeLessThanOrEqual(free.length);
    expect(b.session.drumChannels).toHaveLength(6);
    if (routed.length < 6) {
      expect(b.notes.some((n) => /no free submix/.test(n))).toBe(true);
    }
  });
});

describe("buildHostSession with a track as the duck key (no drums)", () => {
  const cap: HostCapture = {
    bpm: BPM, hostSampleRate: HOST_FS, masterGain: 0.9, seconds: SECS,
    stems: [
      stem(5, "Kick", "kick", kickLike(BPM, SECS, FS), 1.0),
      stem(0, "Bass", "bass", bass808(BPM, SECS, FS, 0.5), 0.8),
      stem(1, "Piano", "keys", sine(330, SECS, FS, 0.2), 1.0),
    ],
  };
  const built = buildHostSession(cap, { profile: "guru", masterTargetLufs: -14 });

  it("keys the duck by the host track, with the threshold moved into the key chain's domain", () => {
    const planDuck = built.result.plan.tracks.find((t) => t.trackId === "t0")!.chain.find((s) => s.type === "duck");
    expect(planDuck, "the engine asked for a duck").toBeTruthy();
    const bass = built.session.channels.find((c) => c.trackId === "t0")!;
    expect(bass.duck?.keyTrack, "the duck names the host track").toBe(5);
    expect(bass.duck?.keyDrumChannel, "no drum key beside it").toBeUndefined();
    expect(bass.duck!.depthDb).toBeGreaterThan(0);
    // Threshold: measured on the key stem, moved by the key chain's static
    // gain (trims, fader, strip output) back out of the capture trim.
    const keyStem = cap.stems.find((s) => s.hostTrack === 5)!;
    const keyCh = built.session.channels.find((c) => c.trackId === "t5")!;
    const tracksIn = cap.stems.map((s) => ({ id: trackIdFor(s), name: s.name, channels: decodePcm16Base64(s.pcm16, 1), sampleRate: FS }));
    const plain = mapToOverlay(built.result, new Map(tracksIn.map((t) => [t.id, t.channels])), { irSampleRate: HOST_FS });
    const before = plain.channels.find((p) => p.trackId === "t5")!;
    const trimDb = db(keyStem.gain) + db(cap.masterGain);
    const firstBefore = before.inserts[0]?.plugin === "OverlayChannelStrip" ? ((before.inserts[0].params.input as number) ?? 0) : 0;
    const firstAfter = keyCh.inserts[0]?.plugin === "OverlayChannelStrip" ? ((keyCh.inserts[0].params.input as number) ?? 0) : 0;
    const stripOut = (outs: OverlayInstance[]) => ((([...outs].reverse().find((i) => i.plugin === "OverlayChannelStrip")?.params.output) as number) ?? 0);
    const staticDb = (firstAfter - firstBefore) + db(keyCh.gainLinear) + (stripOut(keyCh.inserts) - stripOut(before.inserts));
    const keyAudio = decodePcm16Base64(keyStem.pcm16, 1)[0];
    const duck = built.result.plan.tracks.find((t) => t.trackId === "t0")!.chain.find((s) => s.type === "duck")!;
    const keyBand = (duck as { keyBand: [number, number] }).keyBand;
    const want = duckKeyThresholdDb(keyAudio, FS, keyBand) + staticDb - trimDb;
    expect(bass.duck!.thresholdDb).toBeCloseTo(Math.max(-90, Math.min(0, want)), 1);
    expect(built.session.gaps.some((g) => g.where === "track:t0" && g.stage.endsWith(":duck"))).toBe(false);
    const wire = JSON.parse(built.sessionJson);
    expect(wire.channels.find((c: { trackId: string }) => c.trackId === "t0").duck.keyTrack).toBe(5);
    expect(built.notes.some((n) => /ducks .* under Kick/.test(n))).toBe(true);
  });
});
