import { describe, expect, it, vi } from "vitest";
import { render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { AutomixPanel } from "./AutomixPanel";
import type { AutomixHost, SessionBuilder } from "../lib/automix";

function host(overrides: Partial<AutomixHost> = {}): AutomixHost {
  const noop = () => () => {};
  return {
    automixCaptureStems: vi.fn(async () => true),
    automixCancelCapture: vi.fn(async () => true),
    onAutomixProgress: noop,
    onAutomixStem: noop,
    onAutomixCaptured: (cb) => {
      queueMicrotask(() => cb({ ok: false, message: "No audible stems to automix.", count: 0, bpm: 90, hostSampleRate: 48000, masterGain: 1, seconds: 0, songSeconds: 0, windows: 0 }));
      return () => {};
    },
    automixApplySession: vi.fn(async () => true),
    onAutomixResult: noop,
    automixMeasure: vi.fn(async () => true),
    onAutomixMeasured: noop,
    automixRevert: vi.fn(async () => true),
    ...overrides,
  };
}

const neverBuild: SessionBuilder = () => Promise.reject(new Error("should not build"));

describe("AutomixPanel", () => {
  it("offers every profile and the loudness targets", () => {
    render(<AutomixPanel host={host()} build={neverBuild} />);
    const select = screen.getByRole("combobox", { name: "Automix profile" });
    expect(select.querySelectorAll("option").length).toBeGreaterThanOrEqual(9);
    expect(screen.getByRole("group", { name: "Loudness target" })).toBeTruthy();
  });

  // Leaving the Mix tab unmounts this panel mid-capture. Without aborting on
  // unmount the host keeps rendering stems and then applies the mix from a
  // component that no longer exists -- a silent change to the user's mix.
  it("cancels the capture when it unmounts mid-run", async () => {
    const h = host({
      // Never completes: the run is still capturing when the panel goes away.
      onAutomixCaptured: () => () => {},
    });
    const { unmount } = render(<AutomixPanel host={h} build={neverBuild} />);

    await userEvent.click(screen.getByRole("button", { name: /Run automix/i }));
    await waitFor(() => expect(h.automixCaptureStems).toHaveBeenCalled());

    unmount();

    await waitFor(() => expect(h.automixCancelCapture).toHaveBeenCalled());
    expect(h.automixApplySession).not.toHaveBeenCalled();
  });

  it("runs, and shows the host's answer when there is nothing to mix", async () => {
    const h = host();
    render(<AutomixPanel host={h} build={neverBuild} />);
    await userEvent.click(screen.getByRole("button", { name: "Run automix" }));
    await waitFor(() => expect(screen.getByRole("status").textContent).toMatch(/No audible stems/));
    expect(h.automixCaptureStems).toHaveBeenCalledOnce();
  });

  it("offers Cancel while it listens, and cancelling asks the host to stop", async () => {
    let answer: ((v: import("../types").AutomixCapturedEvent) => void) | null = null;
    const h = host({
      onAutomixCaptured: (cb) => { answer = cb; return () => {}; },
      automixCancelCapture: vi.fn(async () => {
        answer?.({ ok: false, cancelled: true, message: "Automix cancelled.", count: 0, bpm: 90, hostSampleRate: 48000, masterGain: 1, seconds: 0, songSeconds: 0, windows: 0 });
        return true;
      }),
    });
    render(<AutomixPanel host={h} build={neverBuild} />);
    await userEvent.click(screen.getByRole("button", { name: "Run automix" }));
    const cancel = await screen.findByRole("button", { name: "Cancel automix" });
    await userEvent.click(cancel);
    await waitFor(() => expect(screen.getByRole("status").textContent).toMatch(/cancelled/i));
    expect(h.automixCancelCapture).toHaveBeenCalledOnce();
  });

  it("keeps Revert off until a mix has been applied", () => {
    render(<AutomixPanel host={host()} build={neverBuild} />);
    expect((screen.getByRole("button", { name: "Revert automix" }) as HTMLButtonElement).disabled).toBe(true);
  });
});
