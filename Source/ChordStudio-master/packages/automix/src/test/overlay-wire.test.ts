import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import { mapToOverlay, serializeOverlaySession } from "../adapters/overlay/overlay.js";
import { decodePcm16Base64 } from "../io/wav.js";
import { kickLike, vocalLike } from "./synth.js";

const FS = 22050;
const BPM = 140;

// The host contract (Source/audio/OverlaySession.cpp parseOverlaySession): each file carries a
// NUMERIC `channels` count, a sampleRate, and interleaved 16-bit `pcm16`. The C++ tests hand-write
// that shape, so only this test notices when the TypeScript side stops producing it.
describe("serializeOverlaySession (host wire form)", () => {
  const tracks = [
    { id: "kick", name: "Kick", channels: [kickLike(BPM, 3, FS)], sampleRate: FS },
    { id: "vox", name: "Lead Vocal", channels: [vocalLike(3, FS)], sampleRate: FS },
  ];
  const session = mapToOverlay(automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: "pensado", masterTargetLufs: -14 }), null);

  it("has a reverb whose irPath is one of the session's files", () => {
    expect(session.files.length).toBeGreaterThan(0);
    const irPaths = [...session.channels, ...session.submixes, { inserts: session.master.inserts }]
      .flatMap((s) => s.inserts).filter((i) => i.plugin === "OverlayReverb").map((i) => i.state?.irPath);
    expect(irPaths.length).toBeGreaterThan(0);
    for (const p of irPaths) expect(session.files.map((f) => f.path)).toContain(p);
  });

  it("sends each IR with a numeric channel count that matches its pcm16 audio", () => {
    const wire = JSON.parse(serializeOverlaySession(session));
    expect(wire.files).toHaveLength(session.files.length);
    wire.files.forEach((f: Record<string, unknown>, i: number) => {
      const src = session.files[i];
      expect(typeof f.channels).toBe("number");
      expect(f.channels).toBe(src.channels.length);
      expect(f.sampleRate).toBe(FS);
      expect(f.kind).toBe("impulse-response");
      const back = decodePcm16Base64(f.pcm16 as string, f.channels as number);
      expect(back).toHaveLength(src.channels.length);
      expect(back[0].length).toBe(src.channels[0].length);
    });
  });

  it("a plain JSON.stringify does not satisfy the host (why the serializer exists)", () => {
    const naive = JSON.parse(JSON.stringify(session));
    expect(typeof naive.files[0].channels).not.toBe("number");
  });
});

describe("IR file names", () => {
  it("are named by content: same IR, same name; the name is a plain file name", () => {
    const tracks = [{ id: "vox", name: "Lead Vocal", channels: [vocalLike(2, FS)], sampleRate: FS }];
    const r = automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: "pensado", masterTargetLufs: -14 });
    const a = mapToOverlay(r, null, { irSampleRate: 48000 });
    const b = mapToOverlay(r, null, { irSampleRate: 48000 });
    const c = mapToOverlay(r, null, { irSampleRate: 44100 });
    expect(a.files[0].path).toMatch(/^[A-Za-z0-9_-]+-[0-9a-f]{8}\.wav$/);
    expect(b.files[0].path).toBe(a.files[0].path);
    expect(c.files[0].path).not.toBe(a.files[0].path);   // different IR, different file
    const reverb = [...a.channels, ...a.submixes].flatMap((x) => x.inserts).find((i) => i.plugin === "OverlayReverb")!;
    expect(reverb.state?.irPath).toBe(a.files[0].path);
  });
});
