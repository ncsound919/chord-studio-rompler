import { fireEvent, render, screen } from "@testing-library/react";
import { createMemoryStore } from "../store";
import { panels, previewBinding } from "../panels";
import { rhythmShapeGain } from "../panels/RhythmEditor";

beforeAll(() => {
  HTMLCanvasElement.prototype.getContext = (() => null) as never;
  if (!("PointerEvent" in window)) {
    class PE extends MouseEvent { pointerId: number; constructor(type: string, init: PointerEventInit = {}) { super(type, init); this.pointerId = init.pointerId ?? 1; } }
    (window as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
    (globalThis as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
  }
});

function mountRhythm(extra: Record<string, number> = {}, only?: string[]) {
  const e = panels.delay;
  const b = previewBinding(e.schema, { topology: 1, ...extra });
  const map = only ? Object.fromEntries(Object.entries(b.map).filter(([k]) => only.includes(k))) : b.map;
  const store = createMemoryStore(b.values, e.actions);
  render(<e.Panel store={store} map={map} presetName="T" />);
  return store;
}

describe("Rhythm Echo editor", () => {
  it("shows one bar per sounding tap plus the One", () => {
    mountRhythm({ rhythmTaps: 3 / 7 });   // 4 taps
    expect(screen.getAllByRole("slider", { name: /^Tap \d$/ }).length).toBe(4);
    expect(screen.getByRole("slider", { name: /The One/ })).toBeTruthy();
  });

  it("arrow keys move a tap one grid step and change its level, as undoable gestures", () => {
    const store = mountRhythm();   // 2 beats, 1/16 grid -> 8 steps
    const tap = screen.getByRole("slider", { name: "Tap 1" });
    fireEvent.keyDown(tap, { key: "ArrowRight" });
    expect(store.get("rhythmPos1")).toBeCloseTo(0.5, 6);          // 3/8 -> 4/8
    fireEvent.keyDown(tap, { key: "ArrowDown" });
    expect(store.get("rhythmLvl1")).toBeCloseTo(0.95, 6);
    expect(store.log.filter((l) => l.includes("rhythmPos1")).some((l) => l.includes("start"))).toBe(true);
  });

  it("dragging snaps the time to the grid", () => {
    const store = mountRhythm();
    const tap = screen.getByRole("slider", { name: "Tap 2" });
    fireEvent.pointerDown(tap, { pointerId: 1, clientX: 0, clientY: 0 });
    fireEvent.pointerMove(tap, { pointerId: 1, clientX: -140, clientY: 0 });   // ~0.11 of the plot to the left
    fireEvent.pointerUp(tap, { pointerId: 1 });
    const v = store.get("rhythmPos2")!;
    expect(Math.abs(v * 8 - Math.round(v * 8))).toBeLessThan(1e-9);    // on a 1/16 step
    expect(v).toBeLessThan(0.75);
  });

  it("no rhythm params from the host -> the normal echo display, no editor", () => {
    mountRhythm({}, ["topology", "feedback", "mix"]);
    expect(screen.queryByRole("slider", { name: /^Tap \d$/ })).toBeNull();
  });

  it("shape curves match the native rhythmPattern()", () => {
    expect(rhythmShapeGain(1, 0, 4)).toBe(1);
    expect(rhythmShapeGain(1, 3, 4)).toBeCloseTo(0.25);
    expect(rhythmShapeGain(2, 0, 4)).toBeCloseTo(0.25);
    expect(rhythmShapeGain(3, 0, 5)).toBeCloseTo(0.25);
    expect(rhythmShapeGain(3, 2, 5)).toBeCloseTo(1);
    expect(rhythmShapeGain(4, 2, 5)).toBeCloseTo(0.25);
    expect(rhythmShapeGain(0, 2, 5)).toBe(1);
  });
});
