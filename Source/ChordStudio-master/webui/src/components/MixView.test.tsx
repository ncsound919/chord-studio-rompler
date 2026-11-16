import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, within } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { MixView, type MixViewProps } from "./MixView";
import { mockState } from "../lib/mock";
import type { MidiMap, Settings } from "../types";

/**
 * The legacy TrackStrip/MpdPanel were two components; MixView unifies them
 * behind one prop surface. These tests exercise the same behaviour contract:
 * track selection, mute/solo, the master fader, role-parameter edits and the
 * MPD learn controls — now through the Console kit.
 */
const midiMap: MidiMap = {
  channel: 0,
  velocityCurve: 1,
  learning: false,
  pads: Array.from({ length: 64 }, (_, i) => 36 + i),
  faders: [20, 21, 22, 23, 28, 29, 30, 31],
  knobs: [3, 9, 14, 15],
  switches: [36, 37, 38, 39],
  transport: [118, 117, 119],
  functions: Array.from({ length: 6 }, () => 0),
  functionNotes: Array.from({ length: 6 }, () => -1),
  devices: [{ name: "MPD226", identifier: "mpd226", enabled: true }],
  monitor: {
    lastDevice: "MPD226",
    count: 3,
    recent: [{ t: 1, device: "MPD226", text: "Note On  C2  vel 100  ch1", mapped: true }],
  },
  outputs: [{ name: "MPD226", identifier: "mpd226-out", enabled: true }],
  ledFeedback: false,
  output: "",
};

// onMix is optional on the component (older hosts omit it), so keep the mock's
// own type in the returned props: tests read `.mock.calls` off it.
function makeProps(): MixViewProps & { onMix: ReturnType<typeof vi.fn> } {
  return {
    tracks: mockState.tracks,
    roles: mockState.options.roles,
    selectedTrack: 0,
    onSelect: vi.fn(),
    onLoad: vi.fn(),
    onShowUI: vi.fn(),
    onClear: vi.fn(),
    onParam: vi.fn(),
    onMix: vi.fn(),
    masterLevel: 0.85,
    onMasterLevel: vi.fn(),
    midiMap,
    settings: mockState.settings,
    knobBank: 0,
    onSelectKnobBank: vi.fn(),
    padMode: 0,
    noteRepeat: false,
    fullLevel: false,
    sixteenLevel: false,
    noteRepeatDivision: 2,
    sixteenLevelsMode: 1,
    onSetSixteenLevelsMode: vi.fn(),
    onSetPadMode: vi.fn(),
    onSetNoteRepeatDivision: vi.fn(),
    onLearn: vi.fn(),
    onCancelLearn: vi.fn(),
    onResetMap: vi.fn(),
    onSetInputEnabled: vi.fn(),
    onSetMapPatch: vi.fn(),
    onSetMidiOutput: vi.fn(),
    onSetLedFeedback: vi.fn(),
  };
}

describe("MixView tracks", () => {
  it("selects a track from its role-name key", async () => {
    const props = makeProps();
    render(<MixView {...props} />);

    expect(screen.getByRole("button", { name: "Bass" })).toHaveAttribute("aria-pressed", "true");
    await userEvent.click(screen.getByRole("button", { name: "Guitar" }));
    expect(props.onSelect).toHaveBeenCalledWith(2);
  });

  it("toggles mute through onMix without selecting the track", async () => {
    const props = makeProps();
    render(<MixView {...props} />);

    const mute = screen.getByRole("button", { name: "Mute Piano" });
    expect(mute).toHaveAttribute("aria-pressed", "false");
    await userEvent.click(mute);
    expect(props.onMix).toHaveBeenCalledWith(1, { mute: true });
    expect(props.onSelect).not.toHaveBeenCalled();
  });

  it("moves the master fader", () => {
    const props = makeProps();
    render(<MixView {...props} />);

    fireEvent.keyDown(screen.getByRole("slider", { name: "Master" }), { key: "ArrowRight" });
    expect(props.onMasterLevel).toHaveBeenCalled();
    expect(props.onMasterLevel).toHaveBeenCalledWith(expect.any(Number));
  });

  it("edits a role parameter through onParam", () => {
    const props = makeProps();
    render(<MixView {...props} />);

    fireEvent.change(screen.getAllByLabelText("Mode")[0], { target: { value: "0" } });
    expect(props.onParam).toHaveBeenCalledWith(0, "mode", 0);
  });

  it("snaps a stepped role control to its lattice", () => {
    const props = makeProps();
    const base = mockState.options.roles[0];
    props.roles = [
      {
        ...base,
        index: 0,
        controls: [{ id: "oct", label: "Octave", type: "range", value: 5, min: 0, max: 10, step: 1 }],
      },
    ];
    render(<MixView {...props} />);

    const slider = screen.getByRole("slider", { name: "Octave" });
    fireEvent.focus(slider);
    fireEvent.keyDown(slider, { key: "ArrowUp" });

    const spy = vi.mocked(props.onParam);
    expect(spy).toHaveBeenCalled();
    const last = spy.mock.calls[spy.mock.calls.length - 1];
    expect(last[1]).toBe("oct");
    expect(Number.isInteger(last[2])).toBe(true);
  });

  it("disables Clear until the selected track is loaded", () => {
    const props = makeProps();
    props.selectedTrack = 1;
    render(<MixView {...props} />);

    expect(screen.getByRole("button", { name: "Clear" })).toBeDisabled();
  });
});

describe("MixView MPD", () => {
  it("requests learn for the specific control", async () => {
    const props = makeProps();
    render(<MixView {...props} />);

    await userEvent.click(screen.getByRole("button", { name: "Learn K1" }));
    expect(props.onLearn).toHaveBeenCalledWith("knob0");
  });

  it("switches pad mode", async () => {
    const props = makeProps();
    render(<MixView {...props} />);

    await userEvent.click(screen.getByRole("button", { name: "Drums" }));
    expect(props.onSetPadMode).toHaveBeenCalledWith(1);
  });

  it("cancels a pending learn", async () => {
    const props = makeProps();
    props.midiMap = { ...midiMap, learning: true };
    render(<MixView {...props} />);

    await userEvent.click(screen.getByRole("button", { name: "Cancel learn" }));
    expect(props.onCancelLearn).toHaveBeenCalled();
  });
});

describe("MixView knob banks", () => {
  it("writes a transport knob edit back through onChange", () => {
    const onChange = vi.fn<(patch: Partial<Settings>) => void>();
    render(<MixView {...makeProps()} onChange={onChange} />);

    fireEvent.keyDown(screen.getByRole("slider", { name: "Tempo" }), { key: "Home" });

    expect(onChange).toHaveBeenCalled();
    const patch = onChange.mock.calls.at(-1)?.[0];
    expect(typeof patch?.tempo).toBe("number");
    expect(patch?.tempo).toBeGreaterThanOrEqual(50);
    expect(patch?.tempo).toBeLessThanOrEqual(180);
  });

  it("writes a groove knob edit back as a groove object", () => {
    const onChange = vi.fn<(patch: Partial<Settings>) => void>();
    render(<MixView {...makeProps()} knobBank={1} onChange={onChange} />);

    fireEvent.keyDown(screen.getByRole("slider", { name: "Density" }), { key: "ArrowUp" });

    expect(onChange).toHaveBeenCalled();
    const patch = onChange.mock.calls.at(-1)?.[0];
    expect(patch?.groove).toBeDefined();
    expect(typeof patch?.groove?.density).toBe("number");
  });

  it("writes a voicing-mix knob edit back as voicingWeights", () => {
    const onChange = vi.fn<(patch: Partial<Settings>) => void>();
    render(<MixView {...makeProps()} knobBank={2} onChange={onChange} />);

    fireEvent.keyDown(screen.getByRole("slider", { name: "Close" }), { key: "Home" });

    expect(onChange).toHaveBeenCalled();
    const patch = onChange.mock.calls.at(-1)?.[0];
    expect(patch?.voicingWeights).toBeDefined();
    expect(patch?.voicingWeights?.close).toBe(0);
  });

  it("renders the knobs read-only without onChange", () => {
    render(<MixView {...makeProps()} />);

    const knob = screen.getByRole("slider", { name: "Tempo" });
    expect(knob.parentElement).toHaveClass("cs-off");
    fireEvent.keyDown(knob, { key: "ArrowUp" });
    expect(knob).toBeInTheDocument();
  });
});

describe("MixView ducking", () => {
  const duck = {
    keyDrumChannel: 3,
    keyTrack: -1,
    depthDb: 4.5,
    thresholdDb: -28,
    attackMs: 5,
    releaseMs: 98,
  };

  function duckProps() {
    const props = makeProps();
    props.tracks = mockState.tracks.map((t, i) => (i === 0 ? { ...t, duck } : t));
    return props;
  }

  it("shows the duck group only where the host publishes duck state", () => {
    render(<MixView {...duckProps()} />);

    expect(screen.getByLabelText("Duck")).toBeInTheDocument();
    expect(screen.getByText("Drum 4")).toBeInTheDocument();
    // Seven other cards have no duck state: exactly one Duck group.
    expect(screen.getAllByLabelText("Duck")).toHaveLength(1);
  });

  it("hides the duck group when the host publishes no duck state", () => {
    render(<MixView {...makeProps()} />);

    expect(screen.queryByLabelText("Duck")).not.toBeInTheDocument();
  });

  it("switches the key source through onMix", async () => {
    const props = duckProps();
    render(<MixView {...props} />);
    const group = within(screen.getByLabelText("Duck"));

    await userEvent.click(group.getByRole("button", { name: "Track" }));
    expect(props.onMix).toHaveBeenCalledWith(0, {
      duck: { ...duck, keyDrumChannel: -1, keyTrack: 0 },
    });
  });

  it("steps the key channel through onMix", async () => {
    const props = duckProps();
    render(<MixView {...props} />);
    const group = within(screen.getByLabelText("Duck"));

    await userEvent.click(group.getByRole("button", { name: "Next drum key channel" }));
    expect(props.onMix).toHaveBeenCalledWith(0, {
      duck: { ...duck, keyDrumChannel: 4 },
    });
  });

  it("turns the key off through onMix", async () => {
    const props = duckProps();
    render(<MixView {...props} />);
    const group = within(screen.getByLabelText("Duck"));

    await userEvent.click(group.getByRole("button", { name: "Off" }));
    expect(props.onMix).toHaveBeenCalledWith(0, {
      duck: { ...duck, keyDrumChannel: -1, keyTrack: -1 },
    });
  });

  it("writes a depth edit back through onMix", () => {
    const props = duckProps();
    render(<MixView {...props} />);
    const group = within(screen.getByLabelText("Duck"));

    fireEvent.keyDown(group.getByRole("slider", { name: "Depth" }), { key: "ArrowUp" });
    expect(props.onMix).toHaveBeenCalled();
    const patch = props.onMix.mock.calls.at(-1)?.[1];
    expect(patch?.duck?.depthDb).toBeGreaterThan(duck.depthDb);
    expect(patch?.duck?.depthDb).toBeLessThanOrEqual(24);
  });
});
