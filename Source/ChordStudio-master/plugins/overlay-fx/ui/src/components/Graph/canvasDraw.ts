import { freqToX, gainToY, xToFreq } from "../../lib/curve";
import { amberA, amberLineA, canvasFont, colors, type } from "../../system/tokens";

export const AMBER = colors.amber.glow;
export const AMBER_LIGHT = colors.amber.light;
export const GRID = colors.grid;
export const GRID_STRONG = colors.gridStrong;
export const LABEL = colors.label;
export const BINS = 176;

export const FREQ_LABELS: [number, string][] = [
  [20, "20"], [50, "50"], [100, "100"], [200, "200"], [500, "500"],
  [1000, "1k"], [2000, "2k"], [5000, "5k"], [10000, "10k"], [20000, "20k"],
];

export function gridPro(
  ctx: CanvasRenderingContext2D, w: number, h: number, lo = -72, hi = 12, range = 24,
) {
  for (const f of [30, 40, 60, 70, 80, 90, 300, 400, 600, 700, 800, 900, 3000, 4000, 6000, 7000, 8000, 9000, 15000, 16000, 18000]) {
    ctx.strokeStyle = GRID;
    ctx.beginPath();
    ctx.moveTo(freqToX(f, w), 0);
    ctx.lineTo(freqToX(f, w), h);
    ctx.stroke();
  }
  ctx.font = canvasFont(500, type.micro);
  for (const [f, label] of FREQ_LABELS) {
    const x = freqToX(f, w);
    ctx.strokeStyle = GRID_STRONG;
    ctx.beginPath();
    ctx.moveTo(x, 0);
    ctx.lineTo(x, h);
    ctx.stroke();
    ctx.fillStyle = LABEL;
    ctx.textAlign = x > w - 20 ? "right" : "center";
    ctx.fillText(label, Math.min(w - 2, Math.max(8, x)), h - 3);
  }
  const step = range <= 6 ? 1.5 : range <= 12 ? 3 : 6;
  for (let db = Math.ceil(hi / step) * step; db >= lo; db -= step) {
    const y = gainToY(db, h, range);
    ctx.strokeStyle = Math.abs(db) < 0.01 ? GRID_STRONG : GRID;
    ctx.beginPath();
    ctx.moveTo(0, y);
    ctx.lineTo(w, y);
    ctx.stroke();
    ctx.fillStyle = LABEL;
    ctx.textAlign = "left";
    ctx.fillText(`${Math.round(db)}`, 2, y - 2);
  }
}

export function spectrumTargets(spec: number[], w: number, out: Float32Array) {
  const n = out.length;
  const nyq = 24000;
  for (let i = 0; i < n; i++) {
    const freq = xToFreq((i / (n - 1)) * w, w);
    const bin = Math.min(spec.length - 1, Math.max(0, Math.floor((freq / nyq) * spec.length)));
    out[i] = Math.max(-84, Math.min(12, spec[bin]));
  }
}

export function drawSpectrum(
  ctx: CanvasRenderingContext2D, w: number, h: number,
  vals: Float32Array, peaks: Float32Array, alpha: number,
) {
  const n = vals.length;
  const xOf = (i: number) => (i / (n - 1)) * w;
  const yOf = (db: number) => gainToY(db + 24, h);

  const grad = ctx.createLinearGradient(0, 0, 0, h);
  grad.addColorStop(0, amberA(0.22 * alpha));
  grad.addColorStop(0.55, amberA(0.07 * alpha));
  grad.addColorStop(1, amberA(0));
  ctx.beginPath();
  ctx.moveTo(0, h);
  for (let i = 0; i < n; i++) ctx.lineTo(xOf(i), yOf(vals[i]));
  ctx.lineTo(w, h);
  ctx.closePath();
  ctx.fillStyle = grad;
  ctx.fill();

  ctx.beginPath();
  for (let i = 0; i < n; i++) {
    const x = xOf(i);
    const y = yOf(vals[i]);
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }
  ctx.strokeStyle = amberLineA(0.55 * alpha);
  ctx.lineWidth = 1.1;
  ctx.stroke();

  ctx.beginPath();
  for (let i = 0; i < n; i++) {
    const x = xOf(i);
    const y = yOf(peaks[i]);
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }
  ctx.strokeStyle = amberA(0.35 * alpha);
  ctx.lineWidth = 1;
  ctx.stroke();
}

export function title(ctx: CanvasRenderingContext2D, text: string) {
  ctx.fillStyle = LABEL;
  ctx.font = canvasFont(600, type.micro);
  ctx.textAlign = "left";
  ctx.fillText(text, 6, 12);
}

export function dbGrid(ctx: CanvasRenderingContext2D, w: number, h: number) {
  ctx.font = canvasFont(500, type.micro);
  for (let db = 0; db >= -60; db -= 12) {
    const p = (db + 60) / 60;
    const y = h - p * (h - 16) - 8;
    const x = p * (w - 24) + 8;
    ctx.strokeStyle = GRID;
    ctx.beginPath(); ctx.moveTo(8, y); ctx.lineTo(w, y); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, h - 8); ctx.stroke();
    ctx.fillStyle = LABEL;
    ctx.textAlign = "right";
    ctx.fillText(`${db}`, 20, y - 2);
  }
  ctx.strokeStyle = colors.faintLine;
  ctx.setLineDash([3, 3]);
  ctx.beginPath(); ctx.moveTo(8, h - 8); ctx.lineTo(w, 0); ctx.stroke();
  ctx.setLineDash([]);
}
