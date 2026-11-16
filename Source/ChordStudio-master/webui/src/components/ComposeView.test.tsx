import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { ComposeView, type ComposeViewProps } from "./ComposeView";
import { mockState } from "../lib/mock";

const LOCKS = {
  key: false,
  scale: false,
  style: false,
  writer: false,
  complexity: false,
  reharm: false,
  tempo: false,
  form: false,
  facets: false,
};

function makeProps(overrides: Partial<ComposeViewProps> = {}): ComposeViewProps {
  return {
    options: mockState.options,
    settings: mockState.settings,
    onChange: vi.fn(),
    locks: { ...LOCKS },
    onToggleLock: vi.fn(),
    onRandomize: vi.fn(),
    onOpenRandomize: vi.fn(),
    onChangeGenre: vi.fn(),
    onOpenBlend: vi.fn(),
    onOpenRecipes: vi.fn(),
    llm: mockState.llm,
    prompt: "",
    busy: false,
    onPromptChange: vi.fn(),
    onSubmit: vi.fn(),
    chords: mockState.composition.flat,
    selectedIndex: 0,
    flashIndex: null,
    onSelect: vi.fn(),
    onPlay: vi.fn(),
    chord: mockState.composition.flat[0],
    trackLabel: "1",
    sequence: mockState.sequence,
    onPluginUI: vi.fn(),
    ...overrides,
  };
}

describe("ComposeView", () => {
  it("submits the prompt from the LCD input", async () => {
    const props = makeProps({ prompt: "soul ballad" });
    render(<ComposeView {...props} />);

    const input = screen.getByLabelText("Describe the music you want");
    fireEvent.change(input, { target: { value: "melancholy F# minor soul ballad" } });
    expect(props.onPromptChange).toHaveBeenCalledWith("melancholy F# minor soul ballad");

    await userEvent.click(screen.getByRole("button", { name: /Interpret/ }));
    expect(props.onSubmit).toHaveBeenCalledTimes(1);
  });

  it("toggles a randomize lock from its chip", () => {
    const props = makeProps();
    render(<ComposeView {...props} />);

    fireEvent.click(screen.getByRole("button", { name: "Key" }));
    expect(props.onToggleLock).toHaveBeenCalledWith("key");
  });

  it("selects and auditions a chord pad", () => {
    const props = makeProps();
    render(<ComposeView {...props} />);

    const pads = screen.getAllByRole("button", { name: /Cmaj7/ });
    fireEvent.click(pads[0]);

    expect(props.onSelect).toHaveBeenCalledWith(0);
    expect(props.onPlay).toHaveBeenCalledWith(0);
  });

  it("changes the key through the key select", () => {
    const props = makeProps();
    render(<ComposeView {...props} />);

    fireEvent.change(screen.getByRole("combobox", { name: "Key" }), { target: { value: "2" } });
    expect(props.onChange).toHaveBeenCalledWith({ keyPc: 2 });
  });

  it("explains an empty progression instead of a blank grid", () => {
    render(<ComposeView {...makeProps({ chords: [], chord: undefined })} />);

    expect(screen.getByText(/No progression yet/)).toBeInTheDocument();
    expect(screen.getByText(/Press Generate/)).toBeInTheDocument();
  });
});
