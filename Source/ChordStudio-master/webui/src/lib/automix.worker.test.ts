import { afterEach, describe, expect, it, vi } from "vitest";

import { buildInWorker } from "./automix";

// buildInWorker was never exercised by any test, which is why its missing
// timeout went unnoticed: a worker that dies without firing onmessage/onerror
// left the promise pending forever and the Automix panel stuck on "Analysing…".
// Worker is stubbed here because jsdom has no module workers.

class FakeWorker {
  static last: FakeWorker | null = null;
  onmessage: ((e: MessageEvent) => void) | null = null;
  onerror: ((e: ErrorEvent) => void) | null = null;
  terminated = false;
  posted: unknown = null;

  constructor() {
    FakeWorker.last = this;
  }

  postMessage(data: unknown) {
    this.posted = data;
  }

  terminate() {
    this.terminated = true;
  }

  /** Simulate the worker reporting a successful build. */
  succeed(built: unknown) {
    this.onmessage?.({ data: { ok: true, built } } as MessageEvent);
  }

  /** Simulate the worker reporting a failure. */
  failWith(error: string) {
    this.onmessage?.({ data: { ok: false, error } } as MessageEvent);
  }

  /** Simulate a silent death: nothing is ever posted back. */
  vanish() {}
}

afterEach(() => {
  FakeWorker.last = null;
  vi.useRealTimers();
  vi.unstubAllGlobals();
});

describe("buildInWorker", () => {
  it("resolves with the built session and terminates the worker", async () => {
    vi.stubGlobal("Worker", FakeWorker);
    const promise = buildInWorker({ stems: [] } as never, { profile: "guru", masterTargetLufs: -14 } as never);

    const worker = FakeWorker.last!;
    expect(worker.posted).toBeTruthy();
    const built = { session: {}, sessionJson: "{}", bindings: [], notes: [] };
    worker.succeed(built);

    await expect(promise).resolves.toEqual(built);
    expect(worker.terminated).toBe(true);
  });

  it("rejects with the worker's error message", async () => {
    vi.stubGlobal("Worker", FakeWorker);
    const promise = buildInWorker({ stems: [] } as never, { profile: "guru", masterTargetLufs: -14 } as never);

    FakeWorker.last!.failWith("capture had no stems");

    await expect(promise).rejects.toThrow("capture had no stems");
  });

  it("rejects when the worker errors instead of hanging", async () => {
    vi.stubGlobal("Worker", FakeWorker);
    const promise = buildInWorker({ stems: [] } as never, { profile: "guru", masterTargetLufs: -14 } as never);

    FakeWorker.last!.onerror?.({ message: "boom" } as ErrorEvent);

    await expect(promise).rejects.toThrow("boom");
  });

  // The regression this whole file exists for.
  it("rejects on a timeout when the worker never answers", async () => {
    vi.stubGlobal("Worker", FakeWorker);
    vi.useFakeTimers();

    const promise = buildInWorker({ stems: [] } as never, { profile: "guru", masterTargetLufs: -14 } as never);
    const worker = FakeWorker.last!;

    // Attach the handler BEFORE advancing the clock. Otherwise the timer fires
    // while nothing is awaiting, and the rejection is reported as unhandled.
    const settled = promise.then(() => null, (e: Error) => e);

    // A worker that dies silently: no onmessage, no onerror, ever.
    worker.vanish();

    await vi.advanceTimersByTimeAsync(130_000);

    const error = await settled;
    expect(error).toBeInstanceOf(Error);
    expect((error as Error).message).toMatch(/timed out/i);
    expect(worker.terminated).toBe(true);
  });
});