import { render, screen } from "@testing-library/react";
import { createMemoryStore } from "../store";
import { panels, previewBinding } from "../panels";
import { lofiShape } from "../renderers";

beforeAll(() => { HTMLCanvasElement.prototype.getContext = (() => null) as never; });

describe("Lo-Fi panel", () => {
  it("distortion curves match the native LoFiDsp.h shape() (values dumped from the C++)", () => {
    const xs = [-3, -1, -0.4, 0, 0.3, 0.9, 2.5];
    const cpp = [
      [-0.995055, -0.761594, -0.379949, 0, 0.291313, 0.716298, 0.986614],
      [-0.924624, -0.652707, -0.328191, 0, 0.273645, 0.719786, 0.995055],
      [1, -1, -0.4, 0, 0.3, 0.9, -0.5],
      [-1, -1, -0.56, 0, 0.42, 1, 1],
      [-0.6, -0.6, -0.6, 0, 0.882, 1, 1],
      [-0.595957, -0.486675, -0.29195, 0, 0.259182, 0.59343, 0.917915],
    ];
    cpp.forEach((row, mode) => row.forEach((v, i) => expect(lofiShape(xs[i], mode)).toBeCloseTo(v, 4)));
  });

  it("keys are the native parameter ids, so the host can map them 1:1", () => {
    const keys = Object.keys(panels.lofi.schema);
    for (const k of ["noiseType", "wobbleMix", "digitalCut", "magneticDropouts", "magneticStereo", "inputGain", "toneMode", "cutSlope"]) expect(keys).toContain(k);
  });

  it("no sample loader from the host = no Load key and no sample name", () => {
    const e = panels.lofi;
    const b = previewBinding(e.schema);
    render(<e.Panel store={createMemoryStore(b.values, ["loadNoise"])} map={b.map} presetName="T" />);
    expect(screen.queryByRole("button", { name: "Load" })).toBeNull();
  });

  it("Load appears only with a loader and a supported action", () => {
    const e = panels.lofi;
    const b = previewBinding(e.schema);
    const { unmount } = render(<e.Panel store={createMemoryStore(b.values, [])} map={b.map} presetName="T" noiseSampleName="" />);
    expect(screen.queryByRole("button", { name: "Load" })).toBeNull();
    unmount();
    render(<e.Panel store={createMemoryStore(b.values, ["loadNoise"])} map={b.map} presetName="T" noiseSampleName="crackle.wav" />);
    expect(screen.getByRole("button", { name: "Load" })).toBeTruthy();
    expect(screen.getByText("crackle.wav")).toBeTruthy();
  });
});
