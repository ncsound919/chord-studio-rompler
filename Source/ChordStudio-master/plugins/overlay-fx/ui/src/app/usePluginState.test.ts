import { act, renderHook, waitFor } from "@testing-library/react";
import { beforeEach, describe, expect, it, vi } from "vitest";
import type { ParamDef, PluginState } from "../types";

const { mockBackend } = vi.hoisted(() => ({
  mockBackend: {
    embedded: true,
    getState: vi.fn(),
    setParam: vi.fn(),
    getViz: vi.fn(),
    setPreset: vi.fn(),
    loadSample: vi.fn(),
    undo: vi.fn(),
    redo: vi.fn(),
    setChainOrder: vi.fn(),
  },
}));

vi.mock("../lib/bridge", () => ({
  backend: mockBackend,
  subscribeParamsChanged: vi.fn(() => () => {}),
}));

import { usePluginState } from "./usePluginState";

const PARAMS: ParamDef[] = [
  { id: "eqOn", name: "EQ", group: "EQ", type: "bool", min: 0, max: 1, value: 1 },
  { id: "lowGain", name: "Low Gain", group: "EQ", type: "float", min: -18, max: 18, value: 0 },
];

function state(over: Partial<PluginState> = {}): PluginState {
  return {
    plugin: "channel_strip",
    title: "Overlay Channel Strip",
    subtitle: "EQ",
    viz: "spectrum",
    params: PARAMS.map((p) => ({ ...p })),
    presets: [{ name: "Init", category: "Utility", tags: [] }],
    presetIndex: 0,
    ...over,
  };
}

async function ready() {
  const utils = renderHook(() => usePluginState());
  await waitFor(() => expect(utils.result.current.status).toBe("ready"));
  return utils;
}

beforeEach(() => {
  vi.clearAllMocks();
  mockBackend.embedded = true;
  mockBackend.getState.mockResolvedValue(state());
  mockBackend.setParam.mockResolvedValue(undefined);
});

describe("usePluginState · preset recall", () => {
  it("delegates to backend.setPreset when embedded and adopts the returned state", async () => {
    mockBackend.setPreset.mockResolvedValue(state({ presetIndex: 3 }));
    const { result } = await ready();

    act(() => result.current.setPresetIndex(3));

    expect(mockBackend.setPreset).toHaveBeenCalledWith(3);
    await waitFor(() => expect(result.current.state?.presetIndex).toBe(3));
  });
});

describe("usePluginState · undo/redo", () => {
  it("delegates undo/redo to the backend and adopts the returned state", async () => {
    mockBackend.undo.mockResolvedValue(state({ presetIndex: 1 }));
    mockBackend.redo.mockResolvedValue(state({ presetIndex: 2 }));
    const { result } = await ready();

    expect(result.current.canUndo).toBe(false);
    expect(result.current.canRedo).toBe(false);

    act(() => result.current.onChange("lowGain", 6));
    await waitFor(() => expect(result.current.canUndo).toBe(true));
    expect(mockBackend.setParam).toHaveBeenCalledWith("lowGain", 6);

    act(() => result.current.undo());
    expect(mockBackend.undo).toHaveBeenCalledTimes(1);
    await waitFor(() => expect(result.current.state?.presetIndex).toBe(1));
    await waitFor(() => expect(result.current.canRedo).toBe(true));

    act(() => result.current.redo());
    expect(mockBackend.redo).toHaveBeenCalledTimes(1);
    await waitFor(() => expect(result.current.state?.presetIndex).toBe(2));
  });
});

describe("usePluginState · chain order", () => {
  it("pushes the new order through backend.setChainOrder and adopts the result", async () => {
    mockBackend.setChainOrder.mockResolvedValue(state({ chainOrder: ["Dynamics", "EQ"] }));
    const { result } = await ready();

    act(() => result.current.setChainOrder(["Dynamics", "EQ"]));

    expect(mockBackend.setChainOrder).toHaveBeenCalledWith(["Dynamics", "EQ"]);
    await waitFor(() => expect(result.current.state?.chainOrder).toEqual(["Dynamics", "EQ"]));
  });
});
