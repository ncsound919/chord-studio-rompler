// Overlay FX design tokens — the single source of truth for color, spacing,
// and type used by Tailwind/CSS (`src/index.css` `@theme`, comment-locked to
// the values below) and by canvas code (`components/Graph/*`, `Knob.tsx`).
//
// ACCENT DISCIPLINE (amber is reserved, everything else is the zinc ramp):
//   (a) active value   — knob arcs, hover readouts, the value being edited;
//   (b) selection      — selected module chip, band, preset row, A/B, scale;
//   (c) meters         — output meter tints, GR trace, spectrum accents.
//   All secondary chrome (labels, borders, surfaces, idle dots, hints) uses
//   the zinc ramp only. Favorite stars and transient status flashes inherit
//   the selection/active meaning; decorative bullets stay zinc.
//
// SPACING: every layout pixel sits on a 4px grid (values below are px
// numbers applied via inline style so the scale stays greppable in one
// place — no arbitrary `[Npx]` layout classes in component code).
// TYPE: UI chrome uses exactly four sizes — chrome 11, body 12, title 14,
// hero 40 — plus micro 10, the floor for meter micro-labels. No 8px/9px.

import { color } from "../console-ui";

// Chrome and accent colours come FROM the shared Console B tokens
// (console-ui/tokens.ts) -- one source of truth for the whole plugin family.
// Only values Console B has no name for are literal here. Canvas meter
// colours below stay Overlay's own semantic ramp.
export const colors = {
  studio: {
    950: color.bg,
    900: color.panelLo,
    850: color.panel,
    800: color.panel,
    700: color.panelHi,
    600: "#2c2c37", // hover step above panelHi (no Console B token)
  },
  amber: {
    glow: color.value,
    light: color.valueHot,
    deep: "#ff7a00",
  },
  ink: color.text,
  bright: "#f4f4f8",
  white: "#ffffff",
  black: "#000000",
  nodeFill: "rgba(11,11,13,0.92)",
  grid: "rgba(255,255,255,0.05)",
  gridStrong: "rgba(255,255,255,0.09)",
  label: "rgba(255,255,255,0.30)",
  faintLine: "rgba(255,255,255,0.10)",
  subtleLine: "rgba(255,255,255,0.25)",
  meter: {
    low: "#22c55e",
    midLow: "#eab308",
    midHigh: "#f97316",
    high: "#ef4444",
    safeBand: "rgba(74,222,128,0.12)",
    gr: "rgba(225,29,72,0.75)",
    grDim: "rgba(225,29,72,0.5)",
    grTop: "#fda4af",
    grBottom: "#e11d48",
    inTop: "#e5e7eb",
    inBottom: "#9ca3af",
  },
} as const;

/** Amber glow at an arbitrary alpha — the only way to tint amber in canvas. */
export function amberA(alpha: number): string {
  return `rgba(255,138,0,${alpha})`;
}

/** White at an arbitrary alpha — for grid lines, rings, and sheens. */
export function whiteA(alpha: number): string {
  return `rgba(255,255,255,${alpha})`;
}

/** Spectrum trace line (a lighter amber than the glow) at arbitrary alpha. */
export function amberLineA(alpha: number): string {
  return `rgba(255,163,52,${alpha})`;
}

export const shadow = {
  moduleSelected:
    "0 0 0 1px rgba(255,138,0,0.15),0 6px 20px -10px rgba(255,138,0,0.5)",
  dotGlow: "0 0 8px rgba(255,138,0,0.7)",
  knobDot: "0 0 9px rgba(255,138,0,0.85)",
} as const;

export const meterTint = {
  in: `linear-gradient(180deg,${colors.meter.inTop},${colors.meter.inBottom})`,
  out: `linear-gradient(180deg,${colors.amber.light},${colors.amber.deep})`,
  gr: `linear-gradient(180deg,${colors.meter.grTop},${colors.meter.grBottom})`,
} as const;

/** Layout pixels — all on the 4px grid. Applied via inline style. */
export const spacing = {
  presetButtonMin: 220,
  contextMenuMin: 168,
  sliderLabelMin: 200,
  browserMaxW: 860,
  browserMaxH: 560,
  helpMaxW: 720,
  helpMaxH: 520,
  graphMinH: 200,
} as const;

/** Type scale in px. Chrome: 11/12/14/40; micro 10 is the meter floor. */
export const type = {
  micro: 10,
  chrome: 11,
  body: 12,
  title: 14,
  hero: 40,
} as const;

/** Canvas font string on the Console B UI stack (Archivo), e.g. canvasFont(600, type.micro). */
export function canvasFont(weight: number, px: number): string {
  return `${weight} ${px}px "Archivo Variable", Archivo, sans-serif`;
}

/** True when the OS asks for reduced motion (disables canvas smoothing + CSS transitions). */
export function prefersReducedMotion(): boolean {
  return (
    typeof window !== "undefined" &&
    typeof window.matchMedia === "function" &&
    window.matchMedia("(prefers-reduced-motion: reduce)").matches
  );
}
