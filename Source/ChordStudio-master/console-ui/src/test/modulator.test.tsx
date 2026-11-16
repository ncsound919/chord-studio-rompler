import { act, fireEvent, render, screen } from "@testing-library/react";
import { createMemoryStore } from "../store";
import { panels, previewBinding } from "../panels";
import { SHAPER_DEFAULT_CURVES, SHAPER_RATES, SHAPERS } from "../panels/ModulatorPanel";
import { parseCurve } from "../curve";

beforeAll(() => {
  HTMLCanvasElement.prototype.getContext = (() => null) as never;
  if (!("PointerEvent" in window)) {
    class PE extends MouseEvent { pointerId: number; constructor(type: string, init: PointerEventInit = {}) { super(type, init); this.pointerId = init.pointerId ?? 1; } }
    (window as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
    (globalThis as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
  }
});

// Editor geometry (ModulatorPanel): plot x 64..1260, y 60..342. jsdom reports a
// zero-size rect, so client coordinates map 1:1 onto the SVG.
const X = (x: number) => 64 + x * 1196;
const Y = (y: number) => 60 + (1 - y) * 282;

function mount(opts: { only?: string[]; set?: Record<string, number>; host?: boolean; curves?: Record<string, string>; frame?: unknown; undo?: boolean } = {}) {
  const e = panels.modulator;
  const b = previewBinding(e.schema, { ...e.preview, ...opts.set });
  const map = opts.only ? Object.fromEntries(Object.entries(b.map).filter(([k]) => opts.only!.includes(k))) : b.map;
  const store = createMemoryStore(b.values, e.actions);
  const setExtra = vi.fn();
  const onUndo = vi.fn(), onRedo = vi.fn();
  const props = {
    store, map, presetName: "T",
    ...(opts.host ? { setExtra, extra: { curves: opts.curves ?? { ...SHAPER_DEFAULT_CURVES } } } : {}),
    ...(opts.frame ? { getFrame: () => opts.frame } : {}),
    ...(opts.undo ? { onUndo, onRedo } : {}),
  };
  const r = render(<e.Panel {...props} />);
  return { store, setExtra, onUndo, onRedo, r, props, Panel: e.Panel };
}
const editor = () => screen.getByRole("application");
const pointCount = () => Number(/(\d+) points/.exec(editor().getAttribute("aria-label") ?? "")?.[1]);

describe("modulator panel", () => {
  it("rate options match the plugin's 20 divisions and the default curves parse", () => {
    expect(SHAPER_RATES.length).toBe(20);
    for (const s of SHAPERS) expect(parseCurve(SHAPER_DEFAULT_CURVES[s.id]).length).toBeGreaterThanOrEqual(2);
  });

  it("shows a tab per mapped shaper and hides unmapped ones", () => {
    mount({ only: ["shVolOn", "shVolRate", "shVolDepth", "shFltOn", "shFltDepth"] });
    const tabs = screen.getAllByRole("tab").filter((t) => /shaper/.test(t.getAttribute("aria-label") ?? ""));
    expect(tabs.map((t) => t.getAttribute("aria-label")?.split(" ")[0])).toEqual(["Volume", "Filter"]);
    expect(screen.queryByRole("region", { name: "Trigger" })).toBeNull();
  });

  it("click adds a point, drag moves it on the grid, Shift places it freely (preview keeps curves locally)", () => {
    mount();
    expect(screen.getByRole("region", { name: "Trigger" })).toBeTruthy();
    expect(pointCount()).toBe(3);
    const svg = editor();
    fireEvent.pointerDown(svg, { clientX: X(0.2), clientY: Y(0.3), button: 0, pointerId: 1 });
    fireEvent.pointerMove(svg, { clientX: X(0.33), clientY: Y(0.8), pointerId: 1 });
    fireEvent.pointerUp(svg, { pointerId: 1 });
    expect(pointCount()).toBe(4);
    expect(screen.getByText(/PT 2\/4 · 31\.3% · 80/)).toBeTruthy();   // 0.33 snapped to 1/16 = 0.3125
    fireEvent.pointerDown(svg, { clientX: X(0.3125), clientY: Y(0.8), button: 0, pointerId: 1 });
    fireEvent.pointerMove(svg, { clientX: X(0.33), clientY: Y(0.8), pointerId: 1, shiftKey: true });
    fireEvent.pointerUp(svg, { pointerId: 1 });
    expect(screen.getByText(/PT 2\/4 · 33\.0% · 80/)).toBeTruthy();
  });

  it("keyboard: Delete removes the selected point, W cycles its weight, never below two points", () => {
    mount();
    const svg = editor();
    fireEvent.keyDown(svg, { key: "w" });
    expect(screen.getByRole("button", { name: "Hard" }).getAttribute("aria-pressed")).toBe("true");   // point 1 was soft
    fireEvent.keyDown(svg, { key: "Delete" });
    expect(pointCount()).toBe(2);
    fireEvent.keyDown(svg, { key: "Delete" });
    expect(pointCount()).toBe(2);
  });

  it("host mode: edits go to setExtra as CV1 text for the selected shaper; the draft shows at once", () => {
    const { setExtra } = mount({ host: true });
    fireEvent.click(screen.getByRole("tab", { name: /^Filter shaper/ }));
    fireEvent.click(screen.getByRole("button", { name: "Replace with Square" }));
    expect(setExtra).toHaveBeenCalledWith("curve", { shaper: "filter", text: "CV1|4|0,1,0|0.4999,1,0|0.5,0,0|0.9999,0,0" });
    expect(pointCount()).toBe(4);
  });

  it("host mode: a drag is throttled but always ends with the final curve", () => {
    vi.useFakeTimers();
    try {
      const { setExtra } = mount({ host: true });
      const svg = editor();
      fireEvent.pointerDown(svg, { clientX: X(0.45), clientY: Y(1), button: 0, pointerId: 1 });
      for (let i = 1; i <= 10; i++) fireEvent.pointerMove(svg, { clientX: X(0.45 + i * 0.01), clientY: Y(1 - i * 0.05), pointerId: 1, shiftKey: true });
      fireEvent.pointerUp(svg, { pointerId: 1 });
      const calls = setExtra.mock.calls.map((c) => (c[1] as { text: string }).text);
      expect(calls.length).toBeLessThan(11);
      expect(parseCurve(calls[calls.length - 1]).some((p) => Math.abs(p.x - 0.55) < 1e-6 && Math.abs(p.y - 0.5) < 1e-6)).toBe(true);
    } finally { vi.useRealTimers(); }
  });

  it("host mode: the host's curve wins once the draft has expired (undo, preset, recall)", () => {
    vi.useFakeTimers();
    try {
      const m = mount({ host: true });
      fireEvent.click(screen.getByRole("button", { name: "Replace with Tri" }));
      expect(pointCount()).toBe(2);
      m.r.rerender(<m.Panel {...m.props} extra={{ curves: { ...SHAPER_DEFAULT_CURVES, volume: "CV1|5|0,0,0|0.2,1,0|0.4,0,0|0.6,1,0|0.8,0,0" } }} />);
      act(() => { vi.advanceTimersByTime(700); });
      expect(pointCount()).toBe(5);
    } finally { vi.useRealTimers(); }
  });

  it("a host that reports no curves gets no editor (nothing to edit is shown as such)", () => {
    const e = panels.modulator;
    const b = previewBinding(e.schema, e.preview);
    render(<e.Panel store={createMemoryStore(b.values, [])} map={b.map} setExtra={vi.fn()} extra={{}} />);
    expect(screen.queryByRole("application")).toBeNull();
    expect(screen.getByText(/DOES NOT REPORT CURVES/)).toBeTruthy();
  });

  it("playhead and value dot come from the host frame only", () => {
    const raf = vi.spyOn(window, "requestAnimationFrame").mockImplementationOnce((cb) => { cb(0); return 1; }).mockImplementation(() => 2);
    try {
      mount({ frame: { shaperPhase: [0.5, 0, 0, 0, 0, 0], shaperValue: [0.25, 0, 0, 0, 0, 0], shaperLevel: new Array(384).fill(0.5), shaperLevelBins: 64 } });
      const svg = editor();
      const head = svg.querySelector("line[stroke='#fff3dc']") as SVGLineElement;
      expect(head.getAttribute("x1")).toBe(String(X(0.5)));
      expect(head.style.opacity).toBe("1");
      const bars = svg.querySelector("path[fill='rgba(255,243,220,.10)']")!;
      expect((bars.getAttribute("d") ?? "").split("M").length - 1).toBe(64);
    } finally { raf.mockRestore(); }
  });

  it("without a frame nothing moves", () => {
    mount();
    const head = editor().querySelector("line[stroke='#fff3dc']") as SVGLineElement;
    expect(head.style.opacity).toBe("0");
  });

  it("Undo/Redo keys and Ctrl+Z only exist when the host provides them", () => {
    mount();
    expect(screen.queryByRole("button", { name: "Undo" })).toBeNull();
    document.body.innerHTML = "";
    const m = mount({ undo: true });
    fireEvent.click(screen.getByRole("button", { name: "Undo" }));
    fireEvent.keyDown(editor(), { key: "z", ctrlKey: true });
    fireEvent.keyDown(editor(), { key: "Z", ctrlKey: true, shiftKey: true });
    expect(m.onUndo).toHaveBeenCalledTimes(2);
    expect(m.onRedo).toHaveBeenCalledTimes(1);
  });

  it("the Classic page shows the original effects and the signal order", () => {
    mount();
    fireEvent.click(screen.getByRole("tab", { name: "Classic" }));
    for (const t of ["Ring mod", "Filter mod", "Chorus", "Flanger", "Phaser", "Tremolo", "Auto-pan", "Rotary"]) expect(screen.getByText(t)).toBeTruthy();
    expect(screen.getByLabelText("Signal flow").textContent).toMatch(/IN →\s*SHAPERS \(3\) →/);
    expect(screen.queryByRole("application")).toBeNull();
  });
});
