import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { dragStep, keyStep, knobAngles, modRange, wheelStep } from "../interaction";
import { formatValue, parseValue, toNorm, toValue } from "../param";
import { createStateStore } from "../store";
import { color, keySize, knobSize } from "../tokens";

describe("param mapping", () => {
  it("round-trips linear and log curves", () => {
    const lin = { min: -24, max: 24 };
    const log = { min: 20, max: 20000, curve: "log" as const };
    for (const n of [0, 0.25, 0.5, 0.9, 1]) {
      expect(toNorm(toValue(n, lin), lin)).toBeCloseTo(n, 9);
      expect(toNorm(toValue(n, log), log)).toBeCloseTo(n, 9);
    }
    expect(toValue(0.5, log)).toBeCloseTo(632.46, 1);
  });
  it("snaps option lists", () => {
    const spec = { options: ["1/8", "1/8D", "1/4"] };
    expect(formatValue(0, spec)).toBe("1/8");
    expect(formatValue(0.49, spec)).toBe("1/8D");
    expect(formatValue(1, spec)).toBe("1/4");
    expect(toNorm(2, spec)).toBe(1);
  });
  it("formats units the way the Console readouts expect", () => {
    expect(formatValue(1, { min: 20, max: 20000, curve: "log", unit: "Hz" })).toBe("20.0 kHz");
    expect(formatValue(0, { min: 20, max: 20000, curve: "log", unit: "Hz" })).toBe("20 Hz");
    expect(formatValue(0.75, { min: -24, max: 24, unit: "dB" })).toBe("+12.0 dB");
    expect(formatValue(0.25, { min: -24, max: 24, unit: "dB" })).toBe("−12.0 dB");
    expect(formatValue(0.5, { min: -24, max: 24, unit: "dB" })).toBe("0.0 dB");
    expect(formatValue(1, { min: 0, max: 2000, unit: "ms" })).toBe("2.00 s");
    expect(formatValue(0.5, { min: -50, max: 50, unit: "pan" })).toBe("C");
    expect(formatValue(0, { min: -50, max: 50, unit: "pan" })).toBe("L50");
    expect(formatValue(0.3, { min: 1, max: 20, unit: "ratio" })).toBe("6.7:1");
  });
  it("rejects a log curve with a non-positive minimum", () => {
    expect(() => toValue(0.5, { min: 0, max: 10, curve: "log" })).toThrow();
  });
});

describe("gestures", () => {
  it("drags 200 px for a full sweep and clamps", () => {
    expect(dragStep(0, 200, false)).toBe(1);
    expect(dragStep(0.5, 50, false)).toBeCloseTo(0.75);
    expect(dragStep(0.9, 500, false)).toBe(1);
    expect(dragStep(0.1, -500, false)).toBe(0);
  });
  it("Shift is 10x finer and accumulates without jumps", () => {
    let v = 0.5;
    v = dragStep(v, 20, false); // +0.1
    v = dragStep(v, 20, true); // +0.01
    v = dragStep(v, 20, false); // +0.1
    expect(v).toBeCloseTo(0.71, 9);
  });
  it("wheel and keys step by 2% (0.2% fine)", () => {
    expect(wheelStep(0.5, -100, false)).toBeCloseTo(0.52);
    expect(wheelStep(0.5, 100, true)).toBeCloseTo(0.498);
    expect(wheelStep(0.5, 0, false)).toBe(0.5);
    expect(keyStep(0.5, "ArrowUp", false, 0)).toBeCloseTo(0.52);
    expect(keyStep(0.5, "Home", false, 0)).toBe(0);
    expect(keyStep(0.5, "End", false, 0)).toBe(1);
    expect(keyStep(0.5, "Delete", false, 0.3)).toBe(0.3);
    expect(keyStep(0.5, "a", false, 0)).toBeNull();
  });
  it("draws unipolar and bipolar arcs over a 270° sweep", () => {
    expect(knobAngles(0, false)).toEqual({ pointerDeg: -135, fillFrom: 0, fillTo: 0 });
    expect(knobAngles(1, false).fillTo).toBe(270);
    expect(knobAngles(0.25, true)).toMatchObject({ fillFrom: 67.5, fillTo: 135 });
    expect(knobAngles(0.75, true)).toMatchObject({ fillFrom: 135, fillTo: 202.5 });
  });
  it("modulation ring is symmetric and clamped", () => {
    const r = modRange(0.9, 0.2);
    expect(r.fromDeg).toBeCloseTo(270 * 0.7);
    expect(r.toDeg).toBe(270);
  });
});

describe("JUCE skew", () => {
  const cutoff = { unit: "Hz" as const, min: 20, max: 20000, skew: 0.25 };
  it("matches NormalisableRange convertFrom0to1 / convertTo0to1", () => {
    // JUCE: 20 + 19980 * 0.5^(1/0.25) = 1268.75
    expect(toValue(0.5, cutoff)).toBeCloseTo(1268.75, 2);
    expect(toNorm(1268.75, cutoff)).toBeCloseTo(0.5, 6);
    expect(toValue(0, cutoff)).toBe(20);
    expect(toValue(1, cutoff)).toBeCloseTo(20000, 6);
  });
  it("round-trips defaults so resets land on the host default", () => {
    const glide = { unit: "ms" as const, min: 0, max: 2000, skew: 0.5 };
    expect(toValue(toNorm(120, glide), glide)).toBeCloseTo(120, 6);
    expect(formatValue(toNorm(120, glide), glide)).toBe("120 ms");
  });
  it("skew 1 is linear and wins over curve", () => {
    expect(toValue(0.5, { min: 0, max: 10, skew: 1 })).toBe(5);
    expect(toValue(0.5, { min: 20, max: 20000, curve: "log", skew: 0.5 })).toBeCloseTo(20 + 19980 * 0.25, 6);
  });
});

describe("note unit", () => {
  const note = { unit: "note" as const, min: 0, max: 127, decimals: 0 };
  it("prints MPC note names (36 = C1) and parses them back", () => {
    expect(formatValue(toNorm(36, note), note)).toBe("C1 · 36");
    expect(formatValue(toNorm(61, note), note)).toBe("C#3 · 61");
    expect(parseValue("C1", note)).toBe(36);
    expect(parseValue("f#2", note)).toBe(54);
    expect(parseValue("60", note)).toBe(60);
  });
});

describe("parseValue", () => {
  it("reads what formatValue prints", () => {
    const hz = { unit: "Hz" as const, min: 20, max: 20000, curve: "log" as const };
    expect(parseValue("1.20 kHz", hz)).toBeCloseTo(1200);
    expect(parseValue("1.2k", hz)).toBeCloseTo(1200);
    expect(parseValue("\u22123.0 dB", { unit: "dB", min: -24, max: 24 })).toBe(-3);
    expect(parseValue("1.50 s", { unit: "ms", min: 0, max: 5000 })).toBe(1500);
    expect(parseValue("4.0:1", { unit: "ratio", min: 1, max: 20 })).toBe(4);
    expect(parseValue("\u00d71.50", { unit: "x", min: 0, max: 4 })).toBe(1.5);
    expect(parseValue("L20", { unit: "pan", min: -100, max: 100 })).toBe(-20);
    expect(parseValue("C", { unit: "pan", min: -100, max: 100 })).toBe(0);
    expect(parseValue("tube", { options: ["Tape", "Tube"] })).toBe(1);
    expect(Number.isNaN(parseValue("loud", { unit: "dB" }))).toBe(true);
  });
});

describe("state store", () => {
  it("keeps subscribe/version stable and reads the latest source", () => {
    const store = createStateStore<{ v: number }>({
      read: (s, id) => (id === "x" ? s.v : undefined),
      write: () => {},
    });
    const hits: number[] = [];
    const unsub = store.subscribe(() => hits.push(store.version()));
    expect(store.get("x")).toBeUndefined();
    store.update({ v: 0.4 });
    expect(store.get("x")).toBe(0.4);
    store.update({ v: 0.9 });
    expect(store.get("x")).toBe(0.9);
    expect(hits.length).toBe(2);
    unsub();
    store.update({ v: 0.1 });
    expect(hits.length).toBe(2);
  });

  it("shows the value just set until the host echoes, and holds it through a gesture", () => {
    let host = 0.2;
    const store = createStateStore<{ v: number }>({
      read: (s, id) => (id === "x" ? s.v : undefined),
      write: (_id, value) => { host = value; },
    });
    store.update({ v: 0.2 });
    store.set("x", 0.7);
    expect(store.get("x")).toBe(0.7);            // optimistic, before any push
    store.update({ v: 0.2 });                      // unrelated/stale push
    expect(store.get("x")).toBe(0.2);              // no gesture open: host wins
    store.gesture?.("x", "start");
    store.set("x", 0.9);
    store.update({ v: 0.3 });                      // stale push mid-drag
    expect(store.get("x")).toBe(0.9);              // held
    store.gesture?.("x", "end");
    store.update({ v: host });
    expect(store.get("x")).toBe(0.9);
    expect(store.get("nope")).toBeUndefined();
  });

  it("routes writes to the current source and reports actions", () => {
    const writes: [string, number, number][] = [];
    const store = createStateStore<{ v: number }>({
      read: (s, id) => (id === "x" ? s.v : undefined),
      write: (id, value, s) => writes.push([id, value, s.v]),
      actions: () => ["reset"],
    });
    store.update({ v: 0.2 });
    store.set("x", 0.8);
    expect(writes).toEqual([["x", 0.8, 0.2]]);
    expect(store.hasAction?.("reset")).toBe(true);
    expect(store.hasAction?.("nope")).toBe(false);
  });
});

describe("tokens", () => {
  it("button geometry in console.css matches keySize (no cramped keys)", () => {
    const css = readFileSync(resolve(__dirname, "../console.css"), "utf8");
    expect(css).toMatch(new RegExp(`\\.cs-key \\{ min-height: ${keySize.h}px; min-width: ${keySize.minW}px`));
    expect(css).toMatch(new RegExp(`\\.cs-key-lg \\{ min-height: ${keySize.hLg}px`));
    expect(css).toMatch(new RegExp(`\\.cs-seg > button \\{[^}]*min-height: ${keySize.seg}px; min-width: ${keySize.minW}px`));
  });
  it("retires the small knob: S renders at M", () => {
    expect(knobSize.s).toBe(knobSize.m);
    expect(knobSize.l / knobSize.m).toBeCloseTo(4 / 3, 1);
    expect(knobSize.xl / knobSize.l).toBeCloseTo(4 / 3, 1);
    expect(knobSize.xxl / knobSize.xl).toBeCloseTo(4 / 3, 1);
  });
  it("console.css custom properties match tokens.ts", () => {
    const css = readFileSync(resolve(__dirname, "../console.css"), "utf8");
    const pairs: [string, string][] = [
      ["--cs-bg", color.bg], ["--cs-panel", color.panel], ["--cs-text", color.text], ["--cs-label", color.label],
      ["--cs-muted", color.muted], ["--cs-value", color.value], ["--cs-lcd-text", color.lcdText], ["--cs-mod", color.mod], ["--cs-danger", color.danger],
    ];
    for (const [name, hex] of pairs) expect(css).toContain(`${name}: ${hex};`);
  });
  it("text colours pass WCAG AA on the panel", () => {
    const lum = (hex: string) => {
      const c = [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16) / 255).map((x) => (x <= 0.03928 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4));
      return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    };
    const ratio = (a: string, b: string) => { const [x, y] = [lum(a), lum(b)].sort((m, n) => n - m); return (x + 0.05) / (y + 0.05); };
    for (const fg of [color.text, color.label, color.muted, color.value, color.mod]) expect(ratio(fg, color.panel)).toBeGreaterThanOrEqual(4.5);
    expect(ratio(color.lcdText, color.lcdBg)).toBeGreaterThanOrEqual(4.5);
  });
});
