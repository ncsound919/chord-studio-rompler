import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { act, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { mockState } from "./lib/mock";

// onnxruntime-web pulls a wasm backend in at import time, which jsdom has no
// use for. SketchPanel only needs the module to exist.
vi.mock("./lib/chordseq", () => ({
  predictNext: vi.fn(async () => []),
  symbolToToken: vi.fn(() => 0),
  tokenToSymbol: vi.fn(() => "C"),
}));

type Handler<T> = (value: T) => void;

const listeners = {
  exportBusy: [] as Handler<boolean>[],
  notify: [] as Handler<{ success: boolean; message: string }>[],
};

const getState = vi.fn();
const exportStems = vi.fn();

function subscribe<K extends keyof typeof listeners>(key: K) {
  return (cb: (typeof listeners)[K][number]) => {
    (listeners[key] as unknown[]).push(cb);
    return () => {
      const list = listeners[key] as unknown[];
      list.splice(list.indexOf(cb), 1);
    };
  };
}

vi.mock("./lib/bridge", () => {
  const noopSub = () => () => {};
  return {
    backend: new Proxy(
      {
        embedded: true,
        getState: (...a: unknown[]) => getState(...a),
        exportStems: (...a: unknown[]) => exportStems(...a),
        onExportBusy: subscribe("exportBusy"),
        onNotify: subscribe("notify"),
      } as Record<string, unknown>,
      {
        get(target, prop: string) {
          if (prop in target) return target[prop];
          // Every other bridge method: a subscription returns an unsubscribe,
          // anything else resolves empty. Keeps this test about App's wiring.
          if (prop.startsWith("on")) return noopSub;
          return () => Promise.resolve(undefined);
        },
      },
    ),
  };
});

function emit<K extends keyof typeof listeners>(
  key: K,
  value: Parameters<(typeof listeners)[K][number]>[0],
) {
  act(() => {
    for (const cb of [...listeners[key]]) (cb as (v: unknown) => void)(value);
  });
}

// Imported after the mocks so App picks them up.
const { default: App } = await import("./App");

beforeEach(() => {
  listeners.exportBusy.length = 0;
  listeners.notify.length = 0;
  getState.mockReset();
  exportStems.mockReset();
  getState.mockResolvedValue(mockState);
  exportStems.mockResolvedValue(undefined);
});

afterEach(() => {
  vi.useRealTimers();
});

describe("connecting to the engine", () => {
  it("shows a loading status until state arrives", async () => {
    let resolveState: (value: unknown) => void = () => {};
    getState.mockReturnValue(new Promise((r) => (resolveState = r)));

    render(<App />);
    expect(screen.getByRole("status")).toHaveTextContent("Connecting to engine");

    await act(async () => {
      resolveState(mockState);
    });
    await waitFor(() =>
      expect(screen.getByRole("button", { name: "Generate" })).toBeInTheDocument(),
    );
  });

  it("stops waiting forever and offers a retry when the host never answers", async () => {
    vi.useFakeTimers();
    getState.mockReturnValue(new Promise(() => {}));

    render(<App />);
    expect(screen.getByRole("status")).toHaveTextContent("Connecting to engine");

    // Previously this sat on "Connecting..." indefinitely with nothing to do.
    await act(async () => {
      vi.advanceTimersByTime(15_000);
    });

    expect(screen.getByText("Could not reach the audio engine.")).toBeInTheDocument();
    expect(screen.getByRole("button", { name: "Try again" })).toBeInTheDocument();
  });

  it("recovers when the retry succeeds", async () => {
    vi.useFakeTimers();
    getState.mockReturnValueOnce(new Promise(() => {}));

    render(<App />);
    await act(async () => {
      vi.advanceTimersByTime(15_000);
    });

    getState.mockResolvedValue(mockState);
    vi.useRealTimers();

    await userEvent.click(screen.getByRole("button", { name: "Try again" }));
    await waitFor(() =>
      expect(screen.getByRole("button", { name: "Generate" })).toBeInTheDocument(),
    );
  });
});

describe("export state", () => {
  it("disables bounce exports while the host reports one running", async () => {
    render(<App />);
    await screen.findByRole("button", { name: "Generate" });

    expect(screen.getByRole("button", { name: "Stems" })).toBeEnabled();

    emit("exportBusy", true);
    expect(screen.getByRole("button", { name: "Stems" })).toBeDisabled();
    expect(screen.getByRole("button", { name: "MIDI" })).toBeEnabled();

    emit("exportBusy", false);
    expect(screen.getByRole("button", { name: "Stems" })).toBeEnabled();
  });

  it("picks up an export already running when state arrives", async () => {
    // exportBusy is emitted with emitEventIfBrowserIsVisible, so a bounce that
    // started while the UI was hidden is only visible in the state payload.
    getState.mockResolvedValue({ ...mockState, exporting: true });

    render(<App />);
    await screen.findByRole("button", { name: "Generate" });

    expect(screen.getByRole("button", { name: "Stems" })).toBeDisabled();
  });

  it("surfaces a failed export instead of dropping it", async () => {
    // The old code called `void backend.exportStems()`, so a rejection was
    // swallowed and the user saw nothing happen at all.
    exportStems.mockRejectedValue(new Error("ffmpeg not found"));

    render(<App />);
    await screen.findByRole("button", { name: "Generate" });

    await userEvent.click(screen.getByRole("button", { name: "Stems" }));

    expect(await screen.findByRole("alert")).toHaveTextContent("ffmpeg not found");
  });

  it("surfaces an unhandled native rejection a child panel dropped", async () => {
    // Panels call `void backend.x()` with no handler. The embedded WebView has no
    // console, so App's unhandledrejection listener must turn the failure into
    // visible feedback instead of letting it vanish.
    render(<App />);
    await screen.findByRole("button", { name: "Generate" });

    const event = new Event("unhandledrejection") as Event & { reason?: unknown };
    event.reason = new Error('Native call "playPad" timed out after 180000ms');

    await act(async () => {
      window.dispatchEvent(event);
    });

    expect(await screen.findByRole("alert")).toHaveTextContent(/timed out/);
  });
});
