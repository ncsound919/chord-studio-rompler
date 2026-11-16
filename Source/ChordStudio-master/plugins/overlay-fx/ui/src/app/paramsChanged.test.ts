import { describe, expect, it } from "vitest";
import type { ParamDef, PluginState } from "../types";
import { mergeParamsChanged } from "./usePluginState";

const param = (id: string, value: number): ParamDef => ({
  id, name: id, group: "EQ", type: "float", min: 0, max: 10, value,
});

const state = (params: ParamDef[], presetIndex = 0): PluginState => ({
  plugin: "channel_strip", title: "T", subtitle: "S", viz: "spectrum", params, presetIndex,
});

describe("mergeParamsChanged", () => {
  it("adopts incoming values for params that are not being dragged", () => {
    const current = state([param("a", 1), param("b", 2)]);
    const incoming = state([param("a", 10), param("b", 20)], 3);
    const merged = mergeParamsChanged(current, incoming, new Set());
    expect(merged.params.map((p) => p.value)).toEqual([10, 20]);
    expect(merged.presetIndex).toBe(3);
  });

  it("does not clobber a param with an in-progress drag", () => {
    const current = state([param("a", 1), param("b", 2)]);
    const incoming = state([param("a", 10), param("b", 20)]);
    const merged = mergeParamsChanged(current, incoming, new Set(["a"]));
    expect(merged.params.find((p) => p.id === "a")?.value).toBe(1);
    expect(merged.params.find((p) => p.id === "b")?.value).toBe(20);
  });

  it("keeps the local object for a dragged param and the incoming object otherwise", () => {
    const localA = param("a", 1);
    const current = state([localA, param("b", 2)]);
    const incomingA = param("a", 10);
    const incomingB = param("b", 20);
    const incoming = state([incomingA, incomingB]);
    const merged = mergeParamsChanged(current, incoming, new Set(["a"]));
    expect(merged.params.find((p) => p.id === "a")).toBe(localA);
    expect(merged.params.find((p) => p.id === "b")).toBe(incomingB);
  });

  it("falls back to the incoming param when a dragged id has no local value", () => {
    const current = state([param("a", 1)]);
    const incoming = state([param("a", 10), param("ghost", 5)]);
    const merged = mergeParamsChanged(current, incoming, new Set(["ghost"]));
    expect(merged.params.find((p) => p.id === "ghost")?.value).toBe(5);
  });

  it("does not mutate the current state's param list", () => {
    const current = state([param("a", 1)]);
    const snapshot = current.params.map((p) => ({ ...p }));
    mergeParamsChanged(current, state([param("a", 99)]), new Set());
    expect(current.params).toEqual(snapshot);
  });
});
