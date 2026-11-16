// GENERATED from console-ui — edit there, then run `npm run sync`.
// Console B design tokens — the single source of truth for colour, size and
// type across ChordStudio, the Rompler and Overlay FX. console.css mirrors the
// colour values as --cs-* custom properties (a test keeps the two in sync), and
// canvas renderers read them from here.
//
// Accent discipline:
//   value  (amber)  — arcs, active LEDs, selection, readouts
//   mod    (cyan)   — modulation rings, sources, sidechain keys
//   everything else — neutral ramp. Sub-system chips are the only other hues.

export const color = {
  bg: "#0b0b0d",
  panel: "#1c1c1f",
  panelHi: "#26262a",
  panelLo: "#17171a",
  well: "#0b0b0c",
  track: "#26262a",
  edge: "#050506",
  text: "#ece9e2",
  label: "#a9a59c",
  muted: "#8f8c85",
  value: "#ff8a00",
  valueHot: "#ffcf8a",
  lcdText: "#ffae3a",
  lcdBg: "#140d04",
  mod: "#3cd6dd",
  modSoft: "#bff6fa",
  danger: "#ff5a4a",
  meterLow: "#54d38a",
  meterMid: "#ffb020",
  meterHigh: "#ff4a3a",
} as const;

/** Sub-system chip colours (module header chips + screen tints only). */
export const system = {
  source: "#e0c48a",
  filter: "#ff8a00",
  env: "#b8e07a",
  colour: "#c79bff",
  mod: "#3cd6dd",
  dynamics: "#ff5a4a",
  out: "#ece9e2",
} as const;

/**
 * Knob diameters on a perfect-fourth (4:3) scale. "s" is retired: it renders
 * at M because 28 px was too small to hit reliably. Use a Slider for extras.
 */
export const knobSize = { s: 38, m: 38, l: 50, xl: 66, xxl: 88 } as const;
export type KnobSize = keyof typeof knobSize;

/** Invisible hit margin around every knob, each side. */
export const HIT_PAD = 8;

/** Button geometry (px). Keys: 36 standard, 44 primary; segment buttons 34
 *  inside the 2 px well; nothing narrower than 44; 8 px between keys, 16 px
 *  between clusters. The audit script (scripts/audit-ui.mjs) enforces these. */
export const keySize = { h: 36, hLg: 44, seg: 34, minW: 44, gap: 8, cluster: 16 } as const;

/** Pixels of vertical drag for a full 0..1 sweep. */
export const DRAG_TRAVEL = 200;
export const FINE_FACTOR = 0.1;
export const WHEEL_STEP = 0.02;
export const WHEEL_STEP_FINE = 0.002;

/** Visualiser frame budget: redraw at most every 32 ms (~30 fps). */
export const FRAME_MS = 32;

export const font = {
  ui: "'Archivo Variable', 'Archivo', system-ui, sans-serif",
  mono: "'Share Tech Mono', ui-monospace, monospace",
  googleCss:
    "https://fonts.googleapis.com/css2?family=Archivo:wdth,wght@62..125,400..800&family=Share+Tech+Mono&display=swap",
} as const;

export function alpha(hex: string, a: number): string {
  const n = parseInt(hex.slice(1), 16);
  return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${a})`;
}
