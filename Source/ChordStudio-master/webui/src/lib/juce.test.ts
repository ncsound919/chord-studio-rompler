import { afterEach, describe, expect, it, vi } from "vitest";

import {
  abortPendingNativeCalls,
  getNativeFunction,
  pendingNativeCallCount,
} from "./juce";

type Listener = (data: unknown) => void;

function installBackend() {
  const listeners = new Map<string, Listener[]>();
  const sent: Array<{ name: string; resultId: number }> = [];

  (window as unknown as { __JUCE__: unknown }).__JUCE__ = {
    backend: {
      addEventListener(eventId: string, cb: Listener) {
        const existing = listeners.get(eventId) ?? [];
        existing.push(cb);
        listeners.set(eventId, existing);
      },
      emitEvent(eventId: string, data: unknown) {
        if (eventId === "__juce__invoke") {
          sent.push(data as { name: string; resultId: number });
        }
      },
    },
  };

  const complete = (promiseId: number, result: unknown) => {
    for (const cb of listeners.get("__juce__complete") ?? []) {
      cb({ promiseId, result });
    }
  };

  return { sent, complete };
}

afterEach(() => {
  abortPendingNativeCalls("test cleanup");
  delete (window as unknown as { __JUCE__?: unknown }).__JUCE__;
  vi.useRealTimers();
});

describe("getNativeFunction", () => {
  it("resolves when the backend completes the call", async () => {
    const { sent, complete } = installBackend();

    const promise = getNativeFunction("getState")();
    expect(sent).toHaveLength(1);

    complete(sent[0].resultId, { ok: true });
    await expect(promise).resolves.toEqual({ ok: true });
  });

  it("does not leak a pending entry once a call settles", async () => {
    const { sent, complete } = installBackend();
    const before = pendingNativeCallCount();

    const promise = getNativeFunction("getState")();
    expect(pendingNativeCallCount()).toBe(before + 1);

    complete(sent[0].resultId, null);
    await promise;
    expect(pendingNativeCallCount()).toBe(before);
  });

  it("rejects, rather than hanging forever, when no completion arrives", async () => {
    vi.useFakeTimers();
    installBackend();

    const promise = getNativeFunction("renderWav", 50)();
    const settled = expect(promise).rejects.toThrow(/timed out/);

    vi.advanceTimersByTime(51);
    await settled;
    expect(pendingNativeCallCount()).toBe(0);
  });

  it("rejects in-flight calls when the backend goes away", async () => {
    installBackend();

    const promise = getNativeFunction("getState")();
    abortPendingNativeCalls("gone");

    await expect(promise).rejects.toThrow("gone");
    expect(pendingNativeCallCount()).toBe(0);
  });

  it("rejects stale calls and rebinds when the backend is replaced", async () => {
    installBackend();
    const call = getNativeFunction("getState");
    const stale = call();
    const staleSettled = expect(stale).rejects.toThrow(/replaced/);

    const next = installBackend();
    const fresh = call();
    await staleSettled;

    expect(next.sent).toHaveLength(1);
    next.complete(next.sent[0].resultId, "ok");
    await expect(fresh).resolves.toBe("ok");
    expect(pendingNativeCallCount()).toBe(0);
  });

  it("rejects pending calls promptly if the backend is replaced while idle", async () => {
    vi.useFakeTimers();
    installBackend();

    const pending = getNativeFunction("getState")();
    const rejected = expect(pending).rejects.toThrow(/replaced/);
    installBackend();

    await vi.advanceTimersByTimeAsync(50);
    await rejected;
    expect(pendingNativeCallCount()).toBe(0);
  });

  it("rejects when there is no backend at all", async () => {
    delete (window as unknown as { __JUCE__?: unknown }).__JUCE__;
    await expect(getNativeFunction("getState")()).rejects.toThrow(/Not running inside JUCE/);
  });
});
