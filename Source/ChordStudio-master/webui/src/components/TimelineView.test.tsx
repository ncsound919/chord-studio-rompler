import { describe, expect, it, vi, beforeEach } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/react";
import type { TimelineState } from "../types";

const fixture: TimelineState = {
  beatsPerBar: 4, totalBars: 4, tempo: 92, canUndo: true, canRedo: false,
  trackNames: ["Bass", "Piano"],
  clips: [{ id: 7, channel: 1, start: 4, length: 4, muted: false, name: "Take", notes: [[0, 1, 60, 100]] }],
  drumClips: [],
  generated: [[0, 0, 2, 40]],
  audioClips: [[9, 2, 8, 4, false, "/music/loop one.wav", 0, -3, 0, 0, false, 2, 92]],
  audioArmed: false,
  audioInput: 0,
  audioStereo: true,
};

const mocks = vi.hoisted(() => ({
  getTimeline: vi.fn(),
  addTimelineClip: vi.fn(),
  moveTimelineClip: vi.fn(),
  resizeTimelineClip: vi.fn(),
  setTimelineClipChannel: vi.fn(),
  setTimelineClipMuted: vi.fn(),
  deleteTimelineClip: vi.fn(),
  addTimelineNote: vi.fn(),
  removeTimelineNote: vi.fn(),
  updateTimelineNote: vi.fn(),
  duplicateTimelineClip: vi.fn(),
  splitTimelineClip: vi.fn(),
  addTimelineDrumClip: vi.fn(),
  setTimelineDrumPattern: vi.fn(),
  transportSetLoop: vi.fn(),
  addTimelineAudioClip: vi.fn(),
  setTimelineAudioClip: vi.fn(),
  trimTimelineAudioStart: vi.fn(),
  getTimelineAudioPeaks: vi.fn(),
  setTimelineAudioWarp: vi.fn(),
  setTimelineAudioArm: vi.fn(),
  undoTimeline: vi.fn(),
  redoTimeline: vi.fn(),
  transportLocate: vi.fn(),
  onTransportTick: vi.fn(() => () => undefined),
}));

const uploadTimelineAudio = vi.hoisted(() => vi.fn());
vi.mock("../lib/bridge", () => ({ backend: { embedded: true, ...mocks }, uploadTimelineAudio }));

import { TimelineView } from "./TimelineView";
import type { TransportState } from "../types";

const transport: TransportState = {
  playing: false, looping: false, songEnded: false, recording: false, ppq: 0, bpm: 92, barCount: 0,
  timeSigNumerator: 4, timeSigDenominator: 4, loopStartBeats: 0, loopEndBeats: -1,
  metronome: false, metronomeRate: 4, metronomeGain: 0.5, countInBars: 0, countInRunning: false,
  punch: false, punchIn: 0, punchOut: 0,
};

describe("TimelineView", () => {
  beforeEach(() => {
    vi.clearAllMocks();
    for (const key of Object.keys(mocks) as (keyof typeof mocks)[]) {
      if (key !== "onTransportTick") mocks[key].mockResolvedValue(fixture);
    }
    uploadTimelineAudio.mockResolvedValue(fixture);
  });

  it("loads the timeline and shows a lane per channel with the clip", async () => {
    render(<TimelineView transport={transport} embedded revision="a" selectedTrack={0} drumPattern={0} onSelectTrack={() => {}} onError={() => {}} />);
    await waitFor(() => expect(mocks.getTimeline).toHaveBeenCalled());
    expect(await screen.findByRole("button", { name: "Clip Take" })).toBeTruthy();
    // 16 mixer channels + the drum lane.
    expect(screen.getAllByRole("group", { name: /^Lane / })).toHaveLength(17);
  });

  it("selects a clip, adds a note in the piano roll and deletes the clip", async () => {
    render(<TimelineView transport={transport} embedded revision="a" selectedTrack={0} drumPattern={0} onSelectTrack={() => {}} onError={() => {}} />);
    fireEvent.pointerDown(await screen.findByRole("button", { name: "Clip Take" }));
    fireEvent.pointerUp(screen.getByRole("button", { name: "Clip Take" }));

    fireEvent.pointerDown(await screen.findByRole("group", { name: "Piano roll" }));
    await waitFor(() => expect(mocks.addTimelineNote).toHaveBeenCalled());
    expect(mocks.addTimelineNote.mock.calls[0][0]).toBe(7);

    fireEvent.click(screen.getByRole("button", { name: "Delete clip" }));
    expect(mocks.deleteTimelineClip).toHaveBeenCalledWith(7);
  });

  it("shows audio clips with their file name and adds audio on the armed channel", async () => {
    render(<TimelineView transport={transport} embedded revision="a" selectedTrack={2} drumPattern={0} onSelectTrack={() => {}} onError={() => {}} />);
    const clip = await screen.findByRole("button", { name: "Clip loop one.wav" });
    fireEvent.pointerDown(clip);
    fireEvent.pointerUp(clip);
    expect(await screen.findByRole("slider", { name: "Audio clip gain" })).toBeTruthy();
    expect(screen.getByLabelText("Trim clip start")).toBeTruthy();
    fireEvent.click(screen.getByRole("button", { name: /^Add audio/ }));
    expect(mocks.addTimelineAudioClip).toHaveBeenCalledWith(2, 0);
    fireEvent.click(screen.getByRole("button", { name: "Repitch" }));
    expect(mocks.setTimelineAudioWarp).toHaveBeenCalledWith(9, 1, 92);
    fireEvent.click(screen.getByRole("button", { name: "Rec audio" }));
    expect(mocks.setTimelineAudioArm).toHaveBeenCalledWith(true, 0, true);
  });

  it("uploads audio files dropped on a channel lane", async () => {
    render(<TimelineView transport={transport} embedded revision="a" selectedTrack={0} drumPattern={0} onSelectTrack={() => {}} onError={() => {}} />);
    await screen.findByRole("button", { name: "Clip Take" });
    const lane = screen.getByRole("group", { name: /^Lane 4 / });
    const file = new File(["RIFF"], "kick.wav", { type: "audio/wav" });
    fireEvent.drop(lane, { dataTransfer: { files: [file] }, clientX: 0 });
    await waitFor(() => expect(uploadTimelineAudio).toHaveBeenCalledWith(file, 3, 0));
  });

  it("undoes through the engine", async () => {
    render(<TimelineView transport={transport} embedded revision="a" selectedTrack={0} drumPattern={0} onSelectTrack={() => {}} onError={() => {}} />);
    await screen.findByRole("button", { name: "Clip Take" });
    fireEvent.click(screen.getByRole("button", { name: "Undo" }));
    expect(mocks.undoTimeline).toHaveBeenCalled();
  });
});
