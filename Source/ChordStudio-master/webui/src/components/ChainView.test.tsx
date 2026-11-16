import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { ChainView, type ChainViewProps } from "./ChainView";
import type { ChainState, PluginCatalog } from "../types";

const chain: ChainState = {
  tracks: [
    {
      index: 0,
      instrument: { name: "Serum", bypass: false },
      inserts: [
        { name: "Pro-Q 4", identifier: "fabfilter.proq4", bypass: false, latency: 0 },
        { name: "Pro-C 3", identifier: "fabfilter.proc3", bypass: true },
      ],
      sourceChannel: -1,
      sourceBus: 0,
      outputBus: -1,
    },
  ],
  master: [],
  submixes: [{ index: 0, gain: 1, pan: 0.5, inserts: [] }],
  masterLatency: 0,
};

const catalog: PluginCatalog = {
  scanning: false,
  count: 1,
  plugins: [
    {
      id: "xfer.serum",
      name: "Serum",
      vendor: "Xfer Records",
      category: "Synth",
      isInstrument: true,
      format: "VST3",
      file: "Serum.vst3",
    },
  ],
};

function setup(extra: Partial<ChainViewProps> = {}) {
  const handlers = {
    onShow: vi.fn(),
    onBypass: vi.fn(),
    onRemove: vi.fn(),
    onMove: vi.fn(),
    onBrowse: vi.fn(),
    onRouting: vi.fn(),
    onSubmixLevel: vi.fn(),
    onSave: vi.fn(),
    onLoad: vi.fn(),
    onImportMpc: vi.fn(),
    onSelect: vi.fn(),
    onScan: vi.fn(),
    onClose: vi.fn(),
  };

  const props: ChainViewProps = {
    chain,
    selectedTrack: 0,
    catalog,
    scanning: false,
    scanLabel: "",
    scanProgress: 0,
    browserTarget: null,
    ...handlers,
    ...extra,
  };

  render(<ChainView {...props} />);
  return handlers;
}

describe("ChainView slots", () => {
  it("opens the plugin interface for the clicked slot", () => {
    const handlers = setup();

    const ui = screen.getAllByRole("button", { name: "Show plugin interface" });
    expect(ui).toHaveLength(3);

    fireEvent.click(ui[0]);
    expect(handlers.onShow).toHaveBeenCalledWith("instrument", 0, 0);
    fireEvent.click(ui[1]);
    expect(handlers.onShow).toHaveBeenCalledWith("insert", 0, 0);
  });

  it("reports the next bypass state for each slot", () => {
    const handlers = setup();

    const [instrumentBypass] = screen.getAllByRole("button", { name: "Bypass insert" });
    fireEvent.click(instrumentBypass);
    expect(handlers.onBypass).toHaveBeenCalledWith("instrument", 0, 0, true);

    fireEvent.click(screen.getByRole("button", { name: "Enable insert" }));
    expect(handlers.onBypass).toHaveBeenCalledWith("insert", 0, 1, false);
  });

  it("removes and reorders inserts", () => {
    const handlers = setup();

    fireEvent.click(screen.getAllByRole("button", { name: "Remove insert" })[0]);
    expect(handlers.onRemove).toHaveBeenCalledWith("instrument", 0, 0);

    const up = screen.getAllByRole("button", { name: "Move insert up" });
    expect(up[0]).toBeDisabled();
    fireEvent.click(up[1]);
    expect(handlers.onMove).toHaveBeenCalledWith("insert", 0, 1, 0);
  });
});

describe("ChainView routing and levels", () => {
  it("reroutes the output bus from the Output select", async () => {
    const handlers = setup();
    await userEvent.selectOptions(screen.getByLabelText("Output"), "0");
    expect(handlers.onRouting).toHaveBeenCalledWith(0, -1, 0, 0);
  });

  it("writes a submix gain change through onSubmixLevel", () => {
    const handlers = setup();
    const gain = screen.getByRole("slider", { name: "Sub 1 gain" });
    fireEvent.keyDown(gain, { key: "Home" });
    expect(handlers.onSubmixLevel).toHaveBeenCalledWith(0, 0, 0.5);
  });

  it("passes native 0..1 submix pan straight through (0.5 = centre)", () => {
    const handlers = setup();

    // Native centre is 0.5 and must display as a centred control, not off to
    // the right: the control value is the native pan, not a -1..1 remap.
    const pan = screen.getByRole("slider", { name: "Sub 1 pan" });
    expect(pan).toHaveAttribute("aria-valuetext", "C");

    fireEvent.keyDown(pan, { key: "End" });
    expect(handlers.onSubmixLevel).toHaveBeenCalledWith(0, 1, 1);

    fireEvent.keyDown(pan, { key: "Home" });
    expect(handlers.onSubmixLevel).toHaveBeenCalledWith(0, 1, 0);
  });
});

describe("ChainView plugin browser", () => {
  it("selects a plugin when the browser is targeted", () => {
    const handlers = setup({ browserTarget: { scope: "insert", target: 0 } });

    expect(screen.getByText("Plugin browser")).toBeInTheDocument();
    expect(screen.getByText("Channel 1 · insert")).toBeInTheDocument();

    fireEvent.click(screen.getByRole("button", { name: "Select Serum" }));
    expect(handlers.onSelect).toHaveBeenCalledWith("xfer.serum");
  });

  it("scans and closes from the browser", () => {
    const handlers = setup({ browserTarget: { scope: "instrument", target: 0 } });

    fireEvent.click(screen.getByRole("button", { name: "Scan VST3" }));
    expect(handlers.onScan).toHaveBeenCalled();

    fireEvent.click(screen.getByRole("button", { name: "Close" }));
    expect(handlers.onClose).toHaveBeenCalled();
  });

  it("filters the catalogue by query", () => {
    const two: PluginCatalog = {
      scanning: false,
      count: 2,
      plugins: [
        { id: "a", name: "Serum", vendor: "Xfer Records", category: "Synth", isInstrument: true, format: "VST3", file: "a.vst3" },
        { id: "b", name: "Pro-Q 3", vendor: "FabFilter", category: "EQ", isInstrument: false, format: "VST3", file: "b.vst3" },
      ],
    };
    setup({ catalog: two, browserTarget: { scope: "insert", target: 0 } });
    expect(screen.getByRole("button", { name: "Select Serum" })).toBeInTheDocument();
    expect(screen.getByRole("button", { name: "Select Pro-Q 3" })).toBeInTheDocument();

    fireEvent.change(screen.getByLabelText("Search plugins"), { target: { value: "pro" } });
    expect(screen.queryByRole("button", { name: "Select Serum" })).not.toBeInTheDocument();
    expect(screen.getByRole("button", { name: "Select Pro-Q 3" })).toBeInTheDocument();
  });

  it("defaults to instruments only when opening an instrument slot", () => {
    const two: PluginCatalog = {
      scanning: false,
      count: 2,
      plugins: [
        { id: "a", name: "Serum", vendor: "Xfer Records", category: "Synth", isInstrument: true, format: "VST3", file: "a.vst3" },
        { id: "b", name: "Pro-Q 3", vendor: "FabFilter", category: "EQ", isInstrument: false, format: "VST3", file: "b.vst3" },
      ],
    };
    setup({ catalog: two, browserTarget: { scope: "instrument", target: 0 } });
    expect(screen.getByRole("button", { name: "Select Serum" })).toBeInTheDocument();
    expect(screen.queryByRole("button", { name: "Select Pro-Q 3" })).not.toBeInTheDocument();
  });

  it("does not render the browser without a target", () => {
    setup();
    expect(screen.queryByText("Plugin browser")).not.toBeInTheDocument();
  });
});

describe("ChainView project actions", () => {
  it("disables Save and Open while exporting", () => {
    setup({ exporting: true });
    expect(screen.getByRole("button", { name: "Save" })).toBeDisabled();
    expect(screen.getByRole("button", { name: "Open" })).toBeDisabled();
  });

  it("marks Save when there are unsaved changes", () => {
    setup({ dirty: true });
    expect(screen.getByRole("button", { name: "Save*" })).toBeEnabled();
  });
});
