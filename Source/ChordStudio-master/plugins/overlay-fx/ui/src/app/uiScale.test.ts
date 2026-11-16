import { afterEach, describe, expect, it } from "vitest";
import { act, cleanup, renderHook } from "@testing-library/react";
import { getUiScale, setUiScale, useUiScale } from "./uiScale";

afterEach(() => {
  cleanup();
  setUiScale(1);
});

describe("uiScale", () => {
  it("defaults to 1 (100%)", () => {
    expect(getUiScale()).toBe(1);
  });

  it("holds the value the toolbar scale control writes", () => {
    setUiScale(1.5);
    expect(getUiScale()).toBe(1.5);
  });

  it("notifies hook readers so canvas backing stores rescale", () => {
    const { result } = renderHook(() => useUiScale());
    expect(result.current).toBe(1);
    act(() => setUiScale(1.25));
    expect(result.current).toBe(1.25);
  });
});
