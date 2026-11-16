import { describe, expect, it, vi, beforeEach } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";

const mocks = vi.hoisted(() => ({
  transportPlay: vi.fn(async () => ({}) as never),
  transportStop: vi.fn(async () => ({}) as never),
  transportLocate: vi.fn(async () => ({}) as never),
  transportSetLoop: vi.fn(async () => ({}) as never),
  transportRecord: vi.fn(async () => ({}) as never),
  onTransportTick: vi.fn(() => () => undefined),
}));

vi.mock("../lib/bridge", () => ({
  backend: { embedded: true, ...mocks },
}));

import { TransportBar } from "./TransportBar";
import type { TransportState } from "../types";

const base: TransportState = {
  playing: false, looping: false, songEnded: false, recording: false, ppq: 0, bpm: 120, barCount: 0,
  timeSigNumerator: 4, timeSigDenominator: 4, loopStartBeats: 0, loopEndBeats: -1,
  metronome: false, metronomeRate: 4, metronomeGain: 0.5, countInBars: 0, countInRunning: false,
  punch: false, punchIn: 0, punchOut: 0,
};

describe("TransportBar", () => {
  beforeEach(() => vi.clearAllMocks());

  it("plays, locates by bar, toggles loop and reads the position", () => {
    render(<TransportBar transport={base} embedded onError={() => {}} />);
    expect(screen.getByText(/BAR 1 · BEAT 1\.00 · 120\.0 BPM · 4\/4/)).toBeTruthy();

    fireEvent.click(screen.getByRole("button", { name: "Play" }));
    expect(mocks.transportPlay).toHaveBeenCalled();

    fireEvent.click(screen.getByRole("button", { name: "Bar +" }));
    expect(mocks.transportLocate).toHaveBeenCalledWith(4);

    fireEvent.click(screen.getByRole("button", { name: "Loop" }));
    expect(mocks.transportSetLoop).toHaveBeenCalledWith(true);

    fireEvent.click(screen.getByRole("button", { name: "Rec" }));
    expect(mocks.transportRecord).toHaveBeenCalledWith(true);
  });

  it("shows Stop while playing and an END marker at the song end", () => {
    render(<TransportBar transport={{ ...base, playing: true, songEnded: true, ppq: 6 }} embedded onError={() => {}} />);
    expect(screen.getByRole("button", { name: "Stop" })).toBeTruthy();
    expect(screen.getByText(/END/)).toBeTruthy();
    expect(screen.getByText(/BAR 2 · BEAT 3\.00/)).toBeTruthy();
  });
});
