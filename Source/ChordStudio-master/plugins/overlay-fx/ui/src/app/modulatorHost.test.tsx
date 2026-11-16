import { afterEach, beforeAll, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import type { ParamDef, PluginState } from "../types";
import { backend } from "../lib/bridge";
import { NativePanelHost } from "./NativePanelHost";
import { panelFrame } from "./nativePanel";

beforeAll(() => {
  HTMLCanvasElement.prototype.getContext = (() => null) as never;
  if (typeof ResizeObserver === "undefined")
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class { observe() {} disconnect() {} };
});

const bool = (id: string, v: number): ParamDef => ({ id, name: id, group: "G", type: "bool", min: 0, max: 1, value: v, default: 0 });
const state = (embeddedCurves: Record<string, string> | undefined) => ({
  plugin: "modulator", title: "M", subtitle: "", viz: "scope",
  params: [bool("shVolOn", 1), bool("shFltOn", 0)],
  panel: "modulator", panelMap: { shVolOn: "shVolOn", shFltOn: "shFltOn" }, panelActions: ["resetCurves"],
  ...(embeddedCurves ? { extra: { curves: embeddedCurves } } : {}),
}) as unknown as PluginState;
const peaks = { current: { in: 0, outL: 0, outR: 0, gr: 0 } };
const original = backend.embedded;
afterEach(() => { cleanup(); (backend as { embedded: boolean }).embedded = original; vi.restoreAllMocks(); });

describe("NativePanelHost <-> Modulator curves", () => {
  it("in a host: curve edits call the native setExtra, Undo/Redo call the plugin's history", () => {
    (backend as { embedded: boolean }).embedded = true;
    const setExtra = vi.spyOn(backend, "setExtra").mockResolvedValue({} as PluginState);
    const undo = vi.spyOn(backend, "undo").mockResolvedValue({} as PluginState);
    const redo = vi.spyOn(backend, "redo").mockResolvedValue({} as PluginState);
    vi.spyOn(backend, "panelAction").mockResolvedValue({} as PluginState);
    render(<NativePanelHost state={state({ volume: "CV1|2|0,0,0|0.5,1,0" })} peaks={peaks} onChange={() => {}} onPresetIndex={() => {}} />);
    expect(screen.getByRole("application").getAttribute("aria-label")).toMatch(/2 points/);   // the host's curve, not the default
    fireEvent.click(screen.getByRole("button", { name: "Replace with Square" }));
    expect(setExtra).toHaveBeenCalledWith("curve", { shaper: "volume", text: "CV1|4|0,1,0|0.4999,1,0|0.5,0,0|0.9999,0,0" });
    fireEvent.click(screen.getByRole("button", { name: "Undo" }));
    fireEvent.click(screen.getByRole("button", { name: "Redo" }));
    expect(undo).toHaveBeenCalledTimes(1);
    expect(redo).toHaveBeenCalledTimes(1);
    expect(screen.getByRole("button", { name: "Reset curves" })).toBeTruthy();
    // Unmapped shaper tabs are not drawn.
    expect(screen.queryByRole("tab", { name: /^Pan shaper/ })).toBeNull();
  });

  it("outside a host: no setExtra, no Undo/Redo (nothing it could not honour)", () => {
    (backend as { embedded: boolean }).embedded = false;
    const setExtra = vi.spyOn(backend, "setExtra");
    render(<NativePanelHost state={state(undefined)} peaks={peaks} onChange={() => {}} onPresetIndex={() => {}} />);
    fireEvent.click(screen.getByRole("button", { name: "Replace with Square" }));
    expect(setExtra).not.toHaveBeenCalled();
    expect(screen.queryByRole("button", { name: "Undo" })).toBeNull();
  });

  it("shaper viz passes through to the panel frame untouched", () => {
    const f = panelFrame({ shaperPhase: [0.5], shaperValue: [0.2], shaperLevel: [0.1, 0.2], shaperLevelBins: 2 });
    expect(f).toMatchObject({ shaperPhase: [0.5], shaperValue: [0.2], shaperLevel: [0.1, 0.2], shaperLevelBins: 2 });
    expect(panelFrame(undefined).shaperPhase).toBeUndefined();
  });
});
