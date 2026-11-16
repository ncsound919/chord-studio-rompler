import { afterEach, describe, expect, it, vi } from "vitest";

import {
  abortPendingNativeCalls,
  addBackendEventListener,
  getNativeFunction,
  registeredFunctions,
} from "./juce";

afterEach(() => {
  abortPendingNativeCalls("test cleanup");
  delete (window as unknown as { __JUCE__?: unknown }).__JUCE__;
});

describe("addBackendEventListener", () => {
  it("forwards backend events until unsubscribed", () => {
    const listeners = new Map<string, Array<(data: unknown) => void>>();
    (window as unknown as { __JUCE__: unknown }).__JUCE__ = {
      backend: {
        addEventListener: (id: string, cb: (data: unknown) => void) => {
          listeners.set(id, [...(listeners.get(id) ?? []), cb]);
        },
        emitEvent: () => {},
      },
    };

    const cb = vi.fn();
    const off = addBackendEventListener("state", cb);
    for (const fn of listeners.get("state") ?? []) fn({ ok: true });
    expect(cb).toHaveBeenCalledWith({ ok: true });

    off();
    for (const fn of listeners.get("state") ?? []) fn({ ok: false });
    expect(cb).toHaveBeenCalledTimes(1);
  });

  it("is a no-op without a backend", () => {
    const off = addBackendEventListener("state", () => {});
    expect(off).toBeTypeOf("function");
    off();
  });
});

describe("registeredFunctions", () => {
  it("returns [] without initialisation data", () => {
    expect(registeredFunctions()).toEqual([]);
  });

  it("returns the host's function list when present", () => {
    (window as unknown as { __JUCE__: unknown }).__JUCE__ = {
      backend: { addEventListener: () => {}, emitEvent: () => {} },
      initialisationData: { __juce__functions: ["getState", "generate"] },
    };
    expect(registeredFunctions()).toEqual(["getState", "generate"]);
  });
});

describe("getNativeFunction emit failure", () => {
  it("rejects when emitEvent throws", async () => {
    (window as unknown as { __JUCE__: unknown }).__JUCE__ = {
      backend: {
        addEventListener: () => {},
        emitEvent: () => {
          throw new Error("transport down");
        },
      },
    };
    await expect(getNativeFunction("getState")()).rejects.toThrow("transport down");
  });
});
