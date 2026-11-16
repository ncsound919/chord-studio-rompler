/// <reference types="node" />
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { describe, expect, it } from "vitest";
import { amberA, amberLineA, colors, spacing, type, whiteA } from "./tokens";
import { color } from "../console-ui";

// Component/canvas sources that must read colour from tokens.ts instead of
// hardcoding it. tokens.ts itself and index.css (comment-locked @theme
// mapping) are the only places hex literals may live.
const TOKEN_CONSUMERS = [
  "src/components/Knob.tsx",
  "src/components/ui.tsx",
  "src/components/IconButton.tsx",
  "src/components/SlimMeter.tsx",
  "src/components/Hero.tsx",
  "src/components/Graph/canvasDraw.ts",
  "src/components/Graph/useCanvas.ts",
  "src/components/Graph/useSpectrum.ts",
  "src/components/Graph/EqBandControls.tsx",
  "src/components/Graph/EqGraph.tsx",
  "src/components/Graph/CompGraph.tsx",
  "src/components/Graph/GonioGraph.tsx",
  "src/components/Graph/SatGraph.tsx",
  "src/components/Graph/ScopeGraph.tsx",
  "src/components/Graph/SpectrumGraph.tsx",
  "src/components/Graph/LoudnessGraph.tsx",
  "src/components/panels/Toolbar.tsx",
  "src/components/panels/ModuleRow.tsx",
  "src/components/panels/GraphPanel.tsx",
  "src/components/panels/ContextStrip.tsx",
  "src/components/panels/Footer.tsx",
  "src/components/overlays/PresetBrowser.tsx",
  "src/components/overlays/HelpPanel.tsx",
  "src/components/overlays/ContextMenu.tsx",
  "src/components/overlays/ErrorBoundary.tsx",
];

const HEX = /#[0-9a-fA-F]{3,8}\b/;
const AMBER_RGBA = /rgba\(\s*255\s*,\s*138\s*,\s*0/;

describe("tokens", () => {
  it("exports the shared Console B chrome ramp and amber accents", () => {
    expect(colors.studio[950]).toBe("#0b0b0d");
    expect(colors.amber.glow).toBe("#ff8a00");
    expect(colors.amber.light).toBe("#ffcf8a");
    expect(colors.amber.deep).toBe("#ff7a00");
  });

  it("index.css @theme mirrors the Console B tokens (no second palette)", () => {
    const css = readFileSync(join(process.cwd(), "src/index.css"), "utf8");
    const theme = (name: string) => css.match(new RegExp(`--color-${name}:\\s*(#[0-9a-fA-F]{6})`))?.[1]?.toLowerCase();
    expect(theme("studio-950")).toBe(color.bg);
    expect(theme("studio-900")).toBe(color.panelLo);
    expect(theme("studio-850")).toBe(color.panel);
    expect(theme("studio-700")).toBe(color.panelHi);
    expect(theme("amber-glow")).toBe(color.value);
    expect(theme("ink")).toBe(color.text);
    expect(css).toContain('"Archivo Variable"');
  });

  it("keeps the type scale at 11/12/14/40 with a 10px meter floor", () => {
    expect(type).toEqual({ micro: 10, chrome: 11, body: 12, title: 14, hero: 40 });
  });

  it("keeps every spacing token on the 4px grid", () => {
    for (const [name, px] of Object.entries(spacing)) {
      expect(px % 4, `${name} = ${px}px`).toBe(0);
    }
  });

  it("formats alpha helpers", () => {
    expect(amberA(0.5)).toBe("rgba(255,138,0,0.5)");
    expect(whiteA(0.1)).toBe("rgba(255,255,255,0.1)");
    expect(amberLineA(0.2)).toBe("rgba(255,163,52,0.2)");
  });

  it("has no hardcoded hex colours in component/canvas code", () => {
    const offenders = TOKEN_CONSUMERS.filter((f) =>
      HEX.test(readFileSync(join(process.cwd(), f), "utf8")),
    );
    expect(offenders).toEqual([]);
  });

  it("has no hardcoded amber rgba() in component/canvas code", () => {
    const offenders = TOKEN_CONSUMERS.filter((f) =>
      AMBER_RGBA.test(readFileSync(join(process.cwd(), f), "utf8")),
    );
    expect(offenders).toEqual([]);
  });
});
