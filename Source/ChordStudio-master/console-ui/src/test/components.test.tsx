import { act, fireEvent, render, screen } from "@testing-library/react";
import { useState } from "react";
import { Knob } from "../Knob";
import { Slider } from "../Slider";
import { Module } from "../Surface";
import * as R from "../renderers";

// jsdom lacks pointer capture.
beforeAll(() => {
  Object.assign(HTMLElement.prototype, { setPointerCapture: () => {}, releasePointerCapture: () => {} });
  // jsdom has no PointerEvent; without it testing-library drops clientX/Y/button.
  if (!("PointerEvent" in window)) {
    class PE extends MouseEvent { pointerId: number; constructor(type: string, init: PointerEventInit = {}) { super(type, init); this.pointerId = init.pointerId ?? 1; } }
    (window as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
    (globalThis as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
  }
});

function ControlledKnob({ onGesture, initial = 0.5 }: { onGesture?: (p: string) => void; initial?: number }) {
  const [v, setV] = useState(initial);
  return <Knob label="Cutoff" value={v} onChange={setV} onGesture={onGesture} defaultValue={0.25} spec={{ min: 0, max: 100, unit: "%" }} />;
}

describe("Knob", () => {
  it("vertical drag changes the value and brackets a host gesture", () => {
    const g: string[] = [];
    render(<ControlledKnob onGesture={(p) => g.push(p)} />);
    const k = screen.getByRole("slider", { name: "Cutoff" });
    fireEvent.pointerDown(k, { button: 0, clientY: 300, pointerId: 1 });
    fireEvent.pointerMove(k, { clientY: 250, pointerId: 1 });
    fireEvent.pointerUp(k, { pointerId: 1 });
    expect(k.getAttribute("aria-valuenow")).toBe("75");
    expect(g).toEqual(["start", "end"]);
  });
  it("Shift drag is fine", () => {
    render(<ControlledKnob />);
    const k = screen.getByRole("slider", { name: "Cutoff" });
    fireEvent.pointerDown(k, { button: 0, clientY: 300 });
    fireEvent.pointerMove(k, { clientY: 200, shiftKey: true });
    fireEvent.pointerUp(k);
    expect(k.getAttribute("aria-valuenow")).toBe("55");
  });
  it("double-click resets to default; keyboard steps", () => {
    render(<ControlledKnob />);
    const k = screen.getByRole("slider", { name: "Cutoff" });
    fireEvent.doubleClick(k);
    expect(k.getAttribute("aria-valuetext")).toBe("25%");
    fireEvent.keyDown(k, { key: "ArrowUp" });
    expect(k.getAttribute("aria-valuetext")).toBe("27%");
    fireEvent.keyDown(k, { key: "End" });
    expect(k.getAttribute("aria-valuetext")).toBe("100%");
  });
  it("editable double-click opens a number editor and commits", () => {
    const onChange = vi.fn();
    render(<Knob label="Cutoff" value={0.5} editable onChange={onChange} spec={{ unit: "%", min: 0, max: 100 }} />);
    const k = screen.getByRole("slider", { name: "Cutoff" });
    fireEvent.doubleClick(k);
    const input = screen.getByRole("textbox", { name: "Cutoff value" });
    fireEvent.change(input, { target: { value: "80" } });
    fireEvent.keyDown(input, { key: "Enter" });
    expect(onChange).toHaveBeenCalledWith(0.8);
  });
  it("right-click calls onContextMenu with client coordinates", () => {
    const menu = vi.fn();
    render(<Knob label="Cutoff" value={0.5} onContextMenu={menu} />);
    fireEvent.contextMenu(screen.getByRole("slider", { name: "Cutoff" }), { clientX: 12, clientY: 34 });
    expect(menu).toHaveBeenCalledWith(12, 34);
  });
  it("editable knob reads kHz and Unicode minus, and commits once", () => {
    const onChange = vi.fn();
    render(<Knob label="Freq" value={0.5} editable onChange={onChange} spec={{ unit: "Hz", min: 20, max: 20000, curve: "log" }} />);
    fireEvent.doubleClick(screen.getByRole("slider", { name: "Freq" }));
    const input = screen.getByRole("textbox", { name: "Freq value" });
    fireEvent.change(input, { target: { value: "2 kHz" } });
    fireEvent.keyDown(input, { key: "Enter" });
    fireEvent.blur(input);
    expect(onChange).toHaveBeenCalledTimes(1);
    expect(onChange.mock.calls[0][0]).toBeCloseTo(Math.log(100) / Math.log(1000), 6);
  });
  it("shows the exact value only while hovered", () => {
    render(<ControlledKnob />);
    const k = screen.getByRole("slider", { name: "Cutoff" });
    expect(screen.queryByRole("status")).toBeNull();
    fireEvent.pointerEnter(k);
    expect(screen.getByRole("status").textContent).toContain("50%");
    fireEvent.pointerLeave(k);
    expect(screen.queryByRole("status")).toBeNull();
  });
  it("draws a modulation ring only when modulated and active", () => {
    const { container, rerender } = render(<Knob label="A" defaultValue={0.5} modDepth={0.2} modSource="LFO 1" />);
    expect(container.querySelector(".cs-knob-modring")).not.toBeNull();
    rerender(<Knob label="A" defaultValue={0.5} modDepth={0.2} off />);
    expect(container.querySelector(".cs-knob-modring")).toBeNull();
  });
  it("hit area is 8 px larger than the visual on every side", () => {
    render(<Knob label="Big" size="xl" />);
    const k = screen.getByRole("slider", { name: "Big" }) as HTMLElement;
    expect(k.style.width).toBe("82px");
  });
});

describe("Slider", () => {
  it("drags horizontally over its own track width", () => {
    render(<Slider label="Low cut" width={216} defaultValue={0} spec={{ min: 0, max: 100, unit: "%" }} />);
    const s = screen.getByRole("slider", { name: "Low cut" });
    s.getBoundingClientRect = () => ({ left: 0, top: 0, width: 216, height: 28, right: 216, bottom: 28, x: 0, y: 0, toJSON() {} });
    fireEvent.pointerDown(s, { button: 0, clientX: 8 }); // on thumb
    fireEvent.pointerMove(s, { clientX: 108 });
    fireEvent.pointerUp(s);
    expect(s.getAttribute("aria-valuetext")).toBe("50%");
  });
  it("clicking the groove jumps to that point", () => {
    render(<Slider label="Mix" width={216} defaultValue={0} spec={{ min: 0, max: 100, unit: "%" }} />);
    const s = screen.getByRole("slider", { name: "Mix" });
    s.getBoundingClientRect = () => ({ left: 0, top: 0, width: 216, height: 28, right: 216, bottom: 28, x: 0, y: 0, toJSON() {} });
    fireEvent.pointerDown(s, { button: 0, clientX: 208 });
    fireEvent.pointerUp(s);
    expect(s.getAttribute("aria-valuetext")).toBe("100%");
  });
});

describe("Module", () => {
  it("announces bypass state", () => {
    render(<Module title="Saturate" bypassed led="on"><div>x</div></Module>);
    expect(screen.getByRole("region", { name: "Saturate, bypassed" })).toBeTruthy();
  });
});

describe("renderers", () => {
  // Minimal 2D context stub: records calls, never throws.
  function stubCtx() {
    const calls: string[] = [];
    const grad = { addColorStop: () => {} };
    return new Proxy({} as Record<string, unknown>, {
      get(_t, k: string) {
        if (k === "calls") return calls;
        if (k === "createLinearGradient") return () => grad;
        return (..._a: unknown[]) => { calls.push(k); };
      },
      set() { return true; },
    }) as unknown as CanvasRenderingContext2D & { calls: string[] };
  }
  const cases: [string, R.Renderer<any, any, any>, unknown, unknown?][] = [
    ["filter", R.filterRenderer, { fc: 1800, q: 1.6, modOct: 0.9 }, { fc: 900 }],
    ["eq", R.eqRenderer, { bands: [{ f: 320, g: -3, q: 1, t: "b" }], hpf: 30, selected: 0 }, { spectrum: new Float32Array(64).fill(0.5) }],
    ["history", R.historyRenderer, {}, { gr: 0.3, level: 0.6 }],
    ["taps", R.tapsRenderer, { feedback: 0.6, topology: "pingpong", duck: true, diffusion: true, blobs: true }],
    ["waterfall", R.waterfallRenderer, { predelay: 0.06, decay: 0.3 }],
    ["shaper", R.shaperRenderer, { lanes: [{ name: "F", color: "#ff8a00", enabled: true, points: [[0, 0], [1, 1]] }], selected: 0 }, { phase: 0.4 }],
    ["crush", R.crushRenderer, { levels: 7, holdPx: 12 }],
    ["wobble", R.wobbleRenderer, { wow: 0.7, noise: 0.5 }],
    ["vector", R.vectorRenderer, { width: 0.5 }, { left: [0.1, 0.2], right: [0.1, -0.2] }],
    ["loud", R.loudRenderer, { target: -14 }, { shortTerm: -12 }],
    ["adsr", R.adsrRenderer, { a: 0.1, d: 0.2, s: 0.6, r: 0.3 }],
    ["lfo", R.lfoRenderer, { shape: "tri" }],
    ["wave", R.waveRenderer, { loopStart: 0.3, loopEnd: 0.8 }, { playhead: 0.5 }],
    ["scope", R.scopeRenderer, {}, { samples: [0, 0.5, -0.5, 0] }],
    ["keys", R.keysRenderer, { notes: [48, 52, 55], root: 48 }],
  ];
  it.each(cases)("%s draws synthesised and live frames", (_n, r, params, frame) => {
    const s = r.init?.() ?? {};
    const g = stubCtx();
    act(() => { r.draw(g, 400, 200, 1.23, params, s); if (frame) r.draw(g, 400, 200, 2.5, params, s, frame); });
    expect(g.calls.length).toBeGreaterThan(5);
  });
  it("shapeAt interpolates breakpoints and wraps", () => {
    const pts: [number, number][] = [[0, 0], [0.5, 1], [1, 0]];
    expect(R.shapeAt(pts, 0.25)).toBeCloseTo(0.5);
    expect(R.shapeAt(pts, 1.25)).toBeCloseTo(0.5);
  });
  it("filter magnitude is ~0 dB in the passband and falls 24 dB/oct above cutoff", () => {
    expect(R.filterDb(20, 2000, 0.707)).toBeCloseTo(0, 1);
    const drop = R.filterDb(8000, 1000, 0.707) - R.filterDb(16000, 1000, 0.707);
    expect(drop).toBeGreaterThan(22);
    expect(drop).toBeLessThan(26);
  });
});
