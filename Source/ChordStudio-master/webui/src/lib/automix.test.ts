import { describe, expect, it, vi } from "vitest";
import { encodePcm16Base64 } from "../../../packages/automix/src/io/wav.ts";
import { automixProfiles, buildInline, runAutomix, type AutomixHost } from "./automix";
import type { AutomixBinding, AutomixCapturedEvent, AutomixMeasurement, AutomixResult, AutomixStemEvent } from "../types";

const FS = 24000;
const SECS = 4;

function tone(freq: number, peak: number, pulse = 0): Float32Array {
  const x = new Float32Array(FS * SECS);
  for (let i = 0; i < x.length; i++) {
    const env = pulse ? Math.exp(-((i % Math.round(FS * pulse)) / FS) * 18) : 1;
    x[i] = peak * env * Math.sin((2 * Math.PI * freq * i) / FS);
  }
  return x;
}

function stemEvents(): AutomixStemEvent[] {
  const raw: Omit<AutomixStemEvent, "index" | "count" | "sampleRate" | "frames" | "pcm16">[] = [
    { hostTrack: -100, isDrums: true, drumChannel: 0, name: "Kick", roleHint: "", gain: 1 },
    { hostTrack: 0, isDrums: false, drumChannel: -1, name: "Bass", roleHint: "bass", gain: 0.8 },
    { hostTrack: 1, isDrums: false, drumChannel: -1, name: "Piano", roleHint: "keys", gain: 1 },
  ];
  const audio = [tone(55, 0.9, 0.652), tone(49, 0.4), tone(330, 0.2)];
  return raw.map((r, i) => ({ ...r, index: i, count: raw.length, sampleRate: FS, frames: audio[i].length, pcm16: encodePcm16Base64([audio[i]]) }));
}

interface FakeOptions {
  captured?: Partial<AutomixCapturedEvent>;
  dropStem?: boolean;
  lufs?: number[];
  applyOk?: boolean;
  silentCapture?: boolean;
  /** Emit progress, then wait until automixCancelCapture (like a long render). */
  waitForCancel?: boolean;
  /** Emit this many progress events, `gapMs` apart, before the stems. */
  slowProgress?: { events: number; gapMs: number };
}

/** A host that answers every call on its event, like MainComponent_Automix.cpp. */
function fakeHost(o: FakeOptions = {}) {
  const on = new Map<string, Set<(v: unknown) => void>>();
  const sub = (id: string) => (cb: (v: never) => void) => {
    const set = on.get(id) ?? new Set();
    set.add(cb as (v: unknown) => void);
    on.set(id, set);
    return () => set.delete(cb as (v: unknown) => void);
  };
  const emit = (id: string, v: unknown) => queueMicrotask(() => on.get(id)?.forEach((cb) => cb(v)));
  const lufs = [...(o.lufs ?? [-14.1])];
  const applied: { json: string; bindings: AutomixBinding[] }[] = [];
  const host: AutomixHost & { applied: typeof applied; listeners: () => number } = {
    applied,
    listeners: () => [...on.values()].reduce((n, s) => n + s.size, 0),
    onAutomixStem: sub("stem"),
    onAutomixCaptured: sub("captured"),
    onAutomixResult: sub("result"),
    onAutomixMeasured: sub("measured"),
    onAutomixProgress: sub("progress"),
    automixCancelCapture: vi.fn(async () => {
      emit("captured", { ok: false, cancelled: true, message: "Automix cancelled.", count: 0, bpm: 92, hostSampleRate: 48000, masterGain: 1, seconds: 0, songSeconds: 0, windows: 0 });
      return true;
    }),
    automixCaptureStems: vi.fn(async () => {
      if (o.silentCapture) return true;
      if (o.waitForCancel) { emit("progress", { index: 0, count: 3, name: "Kick" }); return true; }
      if (o.slowProgress) {
        const { events, gapMs } = o.slowProgress;
        for (let i = 0; i < events; i++) setTimeout(() => on.get("progress")?.forEach((cb) => cb({ index: i, count: events, name: `s${i}` })), gapMs * (i + 1));
        await new Promise((r) => setTimeout(r, gapMs * (events + 1)));
      }
      const stems = stemEvents();
      stems.forEach((s, i) => { if (!(o.dropStem && i === 1)) emit("stem", s); });
      emit("captured", { ok: true, message: "Captured 3 stems", count: stems.length, bpm: 92, hostSampleRate: 48000, masterGain: 0.75, seconds: SECS, songSeconds: 90, windows: 3, ...o.captured });
      return true;
    }),
    automixApplySession: vi.fn(async (json: string, bindings: AutomixBinding[]) => {
      applied.push({ json, bindings });
      const r: AutomixResult = o.applyOk === false
        ? { ok: false, applied: [], failed: ["Overlay Reverb is not installed"], warnings: [], revertible: false }
        : { ok: true, applied: ["track 1: Overlay Channel Strip"], failed: [], warnings: [], revertible: true };
      emit("result", r);
      return true;
    }),
    automixMeasure: vi.fn(async () => {
      const m: AutomixMeasurement = { ok: true, lufs: lufs.length > 1 ? lufs.shift()! : lufs[0], message: "measured" };
      emit("measured", m);
      return true;
    }),
    automixRevert: vi.fn(async () => true),
  };
  return host;
}

describe("runAutomix", () => {
  it("captures, builds, applies with host bindings, and stops when loudness is on target", async () => {
    const host = fakeHost({ lufs: [-14.2] });
    const phases: string[] = [];
    const out = await runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline }, (p) => phases.push(p));

    expect(out.ok).toBe(true);
    expect(out.measuredLufs).toBeCloseTo(-14.2, 5);
    expect(phases).toEqual(["capturing", "analysing", "applying", "measuring"]);
    expect(host.automixCaptureStems).toHaveBeenCalledWith(60);
    expect(host.applied).toHaveLength(1);
    const { json, bindings } = host.applied[0];
    expect(bindings.map((b) => b.hostTrackIndex).sort()).toEqual([0, 1]);   // drum channels are set, not bound
    const wireSession = JSON.parse(json);
    expect(wireSession.drumChannels.map((d: { channel: number }) => d.channel)).toEqual([0]);
    const wire = JSON.parse(json);
    expect(wire.schema).toBe("chordstudio.overlay-session/v1");
    for (const f of wire.files) expect(typeof f.channels).toBe("number");
    expect(out.notes.some((n) => n.startsWith("Drum machine: 1 channel"))).toBe(true);
    expect(out.notes.some((n) => /Analysed 4 s of the 90 s song/.test(n))).toBe(true);
    expect(host.listeners()).toBe(0);   // every wait unsubscribed
  }, 60_000);

  it("closes the loudness loop: corrects the drive and re-applies until on target", async () => {
    const host = fakeHost({ lufs: [-18, -14.3] });
    const phases: string[] = [];
    const out = await runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline }, (p) => phases.push(p));

    expect(out.ok).toBe(true);
    expect(host.applied).toHaveLength(2);
    expect(phases).toContain("correcting");
    const drive = (json: string) => JSON.parse(json).master.inserts.find((i: { purpose: string }) => i.purpose.startsWith("master drive")).params.output;
    expect(drive(host.applied[1].json) - drive(host.applied[0].json)).toBeCloseTo(4, 1);
    expect(out.measuredLufs).toBeCloseTo(-14.3, 5);
  }, 60_000);

  it("reports a host that cannot apply the mix", async () => {
    const out = await runAutomix(fakeHost({ applyOk: false }), { profile: "guru", targetLufs: -14, build: buildInline });
    expect(out.ok).toBe(false);
    expect(out.message).toMatch(/Overlay Reverb is not installed/);
  }, 60_000);

  it("refuses a capture that lost a stem instead of mixing without it", async () => {
    const out = await runAutomix(fakeHost({ dropStem: true }), { profile: "guru", targetLufs: -14, build: buildInline });
    expect(out.ok).toBe(false);
    expect(out.message).toMatch(/lost stems/);
  });

  it("passes on the host's capture failure", async () => {
    const out = await runAutomix(fakeHost({ captured: { ok: false, message: "No audible stems to automix." } }), { profile: "guru", targetLufs: -14, build: buildInline });
    expect(out).toMatchObject({ ok: false, message: "No audible stems to automix." });
  });

  it("gives up on a host that never answers, and cleans up its listeners", async () => {
    const host = fakeHost({ silentCapture: true });
    const out = await runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline, timeoutMs: 50 });
    expect(out.ok).toBe(false);
    expect(out.message).toMatch(/timed out/);
    expect(host.listeners()).toBe(0);
  });

  it("reports which stem it is listening to", async () => {
    const phases: string[] = [];
    const host = fakeHost({ slowProgress: { events: 3, gapMs: 5 } });
    await runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline }, (p, d) => phases.push(d ? `${p}:${d}` : p));
    expect(phases).toContain("capturing:1/3 s0");
    expect(phases).toContain("capturing:3/3 s2");
  }, 60_000);

  it("treats progress as life: a slow capture that keeps reporting never times out", async () => {
    const host = fakeHost({ slowProgress: { events: 6, gapMs: 30 } });
    const out = await runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline, timeoutMs: 80 });
    expect(out.message).not.toMatch(/timed out/);
  }, 60_000);

  it("cancel during capture stops the host render and never applies anything", async () => {
    const host = fakeHost({ waitForCancel: true });
    const ctl = new AbortController();
    const running = runAutomix(host, { profile: "guru", targetLufs: -14, build: buildInline, signal: ctl.signal });
    await new Promise((r) => setTimeout(r, 10));
    ctl.abort();
    const out = await running;
    expect(out).toMatchObject({ ok: false, cancelled: true });
    expect(host.automixCancelCapture).toHaveBeenCalledOnce();
    expect(host.automixApplySession).not.toHaveBeenCalled();
    expect(host.listeners()).toBe(0);
  });

  it("an abort after the capture still stops before the mix changes", async () => {
    const host = fakeHost();
    const ctl = new AbortController();
    const out = await runAutomix(host, {
      profile: "guru", targetLufs: -14, signal: ctl.signal,
      build: async (c, o) => { const b = await buildInline(c, o); ctl.abort(); return b; },
    });
    expect(out.cancelled).toBe(true);
    expect(host.automixApplySession).not.toHaveBeenCalled();
  }, 60_000);

  it("lists every engine profile by name, none named after a person", () => {
    const p = automixProfiles();
    expect(p.length).toBeGreaterThanOrEqual(9);
    expect(p.map((x) => x.id)).toEqual(
      expect.arrayContaining(["vocal-forward", "club-submix", "record-glue", "tempo-fx-delay"]),
    );
    expect(p.every((x) => x.name.length > 0)).toBe(true);
    // Right-of-publicity guard: the retired person-derived ids must not be live,
    // and the display names must not carry a person's name. Regression fence for
    // a legal exposure, not a style preference.
    const retired = ["guru", "jaycen", "ali", "pensado", "maserati", "brathwaite", "forty", "nichols", "swedien"];
    expect(p.map((x) => x.id).filter((id) => retired.includes(id))).toEqual([]);
    const surnames = ["guru", "joshua", "pensado", "maserati", "brathwaite", "shebib", "nichols", "swedien", "derek"];
    for (const prof of p) {
      const n = prof.name.toLowerCase();
      expect(surnames.some((s) => n.includes(s)), `profile name "${prof.name}" names a person`).toBe(false);
    }
  });
});
