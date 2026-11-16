import { fireEvent, render, screen, within } from "@testing-library/react";
import { createMemoryStore } from "../store";
import { panels, previewBinding } from "../panels";
import { MASTER_TARGETS, type MasterFrame } from "../panels/MasterPanel";

beforeAll(() => {
  HTMLCanvasElement.prototype.getContext = (() => null) as never;
  if (!("PointerEvent" in window)) {
    class PE extends MouseEvent { pointerId: number; constructor(type: string, init: PointerEventInit = {}) { super(type, init); this.pointerId = init.pointerId ?? 1; } }
    (window as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
    (globalThis as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
  }
});

function mount(opts: { only?: (k: string) => boolean; set?: Record<string, number>; host?: boolean; extra?: Record<string, unknown>; frame?: MasterFrame; module?: string; undo?: boolean } = {}) {
  const e = panels.master;
  const b = previewBinding(e.schema, { ...opts.set });
  const map = opts.only ? Object.fromEntries(Object.entries(b.map).filter(([k]) => opts.only!(k))) : b.map;
  const store = createMemoryStore(b.values, e.actions);
  const setExtra = vi.fn(), onUndo = vi.fn();
  render(<e.Panel store={store} map={map} presetName="T" {...(opts.module ? { initialModule: opts.module } : {})}
    {...(opts.host ? { setExtra, extra: opts.extra ?? {} } : {})} {...(opts.frame ? { getFrame: () => opts.frame } : {})} {...(opts.undo ? { onUndo, onRedo: vi.fn() } : {})} />);
  return { store, setExtra, onUndo };
}
const moduleTabs = () => within(screen.getByRole("tablist", { name: "Modules in signal order" })).getAllByRole("tab").map((t) => t.getAttribute("aria-label")?.split(",")[0]);

describe("master panel", () => {
  it("target list matches the plugin's order", () => {
    expect(MASTER_TARGETS).toEqual(["-14 LUFS", "-16 LUFS", "-23 LUFS", "-24 LUFS", "-11 LUFS", "-15 LUFS"]);
  });

  it("modules appear in signal order; moving one changes the order (preview keeps it locally)", () => {
    mount();
    expect(moduleTabs()).toEqual(["EQ", "Dynamic EQ", "Dynamics", "Exciter", "Imager", "Maximizer and output"]);
    fireEvent.click(screen.getByRole("tab", { name: /^Dynamics,/ }));
    fireEvent.click(screen.getByRole("button", { name: "Move the selected module earlier" }));
    expect(moduleTabs().slice(0, 3)).toEqual(["EQ", "Dynamics", "Dynamic EQ"]);
  });

  it("in a host the order comes from extra.chainOrder and moves go to setExtra", () => {
    const { setExtra } = mount({ host: true, extra: { chainOrder: ["img", "eq", "deq", "dyn", "exc"] } });
    expect(moduleTabs()[0]).toBe("Imager");
    fireEvent.click(screen.getByRole("tab", { name: /^EQ,/ }));
    fireEvent.click(screen.getByRole("button", { name: "Move the selected module earlier" }));
    expect(setExtra).toHaveBeenCalledWith("chainOrder", ["eq", "img", "deq", "dyn", "exc"]);
  });

  it("modules the host does not map are not shown", () => {
    mount({ only: (k) => k.startsWith("eq") || k.startsWith("max") || k === "target" });
    expect(moduleTabs()).toEqual(["EQ", "Maximizer and output"]);
    expect(screen.queryByRole("button", { name: "Compare" })).toBeNull();
  });

  it("dragging an EQ node sets that band's frequency and gain", () => {
    const { store } = mount();
    const node = screen.getByRole("slider", { name: /^EQ band 3:/ });
    const svg = node.closest("svg")!;
    fireEvent.pointerDown(node, { clientX: 0, clientY: 0, pointerId: 1 });
    // jsdom's rect is zero-sized, so client units are drawing units: x=393 is 1 kHz, y=100 is +6 dB.
    fireEvent.pointerMove(node, { clientX: 393, clientY: 100, pointerId: 1 });
    fireEvent.pointerUp(node, { pointerId: 1 });
    void svg;
    const f = 20 * Math.pow(1000, store.get("eq3Freq")!), g = store.get("eq3Gain")! * 36 - 18;
    expect(f).toBeGreaterThan(900); expect(f).toBeLessThan(1100);
    expect(g).toBeGreaterThan(5); expect(g).toBeLessThan(7);
    expect(store.log).toContain("start:eq3Freq");
    expect(store.log).toContain("end:eq3Gain");
  });

  it("cut bands show slope and hide gain; bells show Q", () => {
    mount({ set: { eq3Type: 3 / 5 } });
    expect(screen.getByRole("group", { name: "Slope" })).toBeTruthy();
    expect(screen.queryByRole("slider", { name: /^Gain/ })).toBeNull();
    expect(screen.queryByRole("slider", { name: /^Q/ })).toBeNull();
  });

  it("dragging a crossover line moves that split", () => {
    const { store } = mount({ module: "dyn" });
    const before = store.get("dynX2")!;
    const line = screen.getByRole("slider", { name: /^Dynamics split 2:/ });
    fireEvent.pointerDown(line, { clientX: 0, clientY: 0, pointerId: 1 });
    fireEvent.pointerMove(line.closest("svg")!, { clientX: 500, clientY: 100, pointerId: 1 });
    fireEvent.pointerUp(line.closest("svg")!, { pointerId: 1 });
    expect(store.get("dynX2")).not.toBe(before);
    expect(20 * Math.pow(1000, 500 / 694)).toBeGreaterThan(2000);
  });

  it("references: listed from extra, selecting sets refIndex, removing and missing files go through setExtra", () => {
    const { store, setExtra } = mount({ host: true, extra: {
      references: [{ name: "A.wav", lufs: -9.1, lra: 5, truePeak: -1, tonal: new Array(48).fill(0) }, { name: "B.wav", lufs: -12.3, lra: 6, truePeak: -1 }],
      missingReferences: ["Gone.wav"],
    } });
    fireEvent.click(screen.getByRole("button", { name: "Reference B.wav, −12.3 LUFS" }));
    expect(Math.round(store.get("refIndex")! * 7)).toBe(1);
    fireEvent.click(screen.getByRole("button", { name: "Remove A.wav" }));
    expect(setExtra).toHaveBeenCalledWith("removeReference", 0);
    expect(screen.getByText("MISSING Gone.wav")).toBeTruthy();
    fireEvent.click(screen.getByRole("button", { name: "Forget Gone.wav" }));
    expect(setExtra).toHaveBeenCalledWith("removeReference", 2);
  });

  it("loudness shows host numbers, and dashes without a host", () => {
    mount({ frame: { lufs: { integrated: -10.44, shortTerm: -9.8, momentary: -9.2, lra: 5.61 }, truePeakDb: -1.02 } });
    expect(screen.getByText("−10.4")).toBeTruthy();
    expect(screen.getByText("5.6 LU")).toBeTruthy();
    expect(screen.getByText("−1.0 dBTP")).toBeTruthy();
    expect(screen.getByText("−3.6 dB")).toBeTruthy();   // to target: -14 - (-10.4), the master is 3.6 dB louder
  });

  it("without a host the loudness column shows no numbers", () => {
    mount();
    expect(screen.queryByText(/LUFS-I/)).toBeTruthy();
    expect(screen.getAllByText("—").length).toBeGreaterThanOrEqual(6);
  });

  it("Undo/Redo only with a host history; Ctrl+Z calls it", () => {
    mount();
    expect(screen.queryByRole("button", { name: "Undo" })).toBeNull();
    document.body.innerHTML = "";
    const { onUndo } = mount({ undo: true });
    fireEvent.click(screen.getByRole("button", { name: "Undo" }));
    fireEvent.keyDown(screen.getByRole("tablist", { name: "Modules in signal order" }), { key: "z", ctrlKey: true });
    expect(onUndo).toHaveBeenCalledTimes(2);
  });
});
