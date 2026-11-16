import { describe, expect, it } from "vitest";
import type { ParamDef } from "../types";
import { freqToX, gainToY } from "./curve";
import { channelStripBands, nearestBand } from "./eq";

const mk = (id: string, value: number): ParamDef =>
  ({ id, name: id, group: "EQ", type: "float", min: -18, max: 18000, value });

const mkChoice = (id: string, value: number, choices: string[]): ParamDef =>
  ({ id, name: id, group: "EQ", type: "choice", min: 0, max: choices.length - 1, value, choices });

const PARAMS: ParamDef[] = [
  mk("eqOn", 1),
  mk("hpfOn", 1),
  mk("hpfFreq", 80),
  mk("lowFreq", 350), mk("lowGain", -3),
  mk("lmfFreq", 700), mk("lmfGain", 0),
  mk("hmfFreq", 4000), mk("hmfGain", 2.5),
  mk("highFreq", 12000), mk("highGain", 2),
];

const W = 800;
const H = 400;

describe("EQ band hit-testing", () => {
  for (const range of [3, 6, 12, 18, 30]) {
    it(`resolves every band to itself at range ${range}`, () => {
      const bands = channelStripBands(PARAMS);
      for (const band of bands) {
        const px = freqToX(band.freq, W);
        const py = gainToY(band.gain, H, range);
        const hit = nearestBand(bands, px, py, W, H, range);
        expect(hit.best?.id).toBe(band.id);
      }
    });
  }
});

describe("flexible bands + per-band dynamics", () => {
  const shapes = ["Bell", "Low Shelf", "High Shelf", "Notch", "Band Pass", "All Pass"];
  const slopes = ["12", "24", "36", "48"];
  const rich: ParamDef[] = [
    ...PARAMS,
    mkChoice("lowShape", 3, shapes),        // notch
    mkChoice("lmfShape", 5, shapes),        // all-pass
    mkChoice("highShape", 0, shapes),       // bell
    mkChoice("hmfSlope", 3, slopes),        // 48 dB/oct -> order 4
    mkChoice("hpfSlope", 1, slopes),        // 24 dB/oct -> order 2
    mk("lowDynOn", 1), mk("lowDynThresh", -30), mk("lowDynRange", -6),
  ];

  it("maps the shape choice to the drawn band kind", () => {
    const bands = channelStripBands(rich);
    expect(bands.find((b) => b.id === "low")?.kind).toBe("notch");
    expect(bands.find((b) => b.id === "lm")?.kind).toBe("allPass");
    expect(bands.find((b) => b.id === "high")?.kind).toBe("peak");
  });

  it("maps the slope choice to the cascade order", () => {
    const bands = channelStripBands(rich);
    expect(bands.find((b) => b.id === "hm")?.order).toBe(4);
    expect(bands.find((b) => b.id === "hpf")?.order).toBe(2);
  });

  it("exposes per-band dynamics when present", () => {
    const low = channelStripBands(rich).find((b) => b.id === "low");
    expect(low?.dynOn).toBe(true);
    expect(low?.dynThresh).toBe(-30);
    expect(low?.dynRange).toBe(-6);
  });
});
