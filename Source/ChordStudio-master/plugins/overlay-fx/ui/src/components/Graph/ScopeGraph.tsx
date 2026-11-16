import { useRef } from "react";
import type { VizState } from "../../types";
import { isVizFrozen } from "../../app/vizActivity";
import { amberA, prefersReducedMotion } from "../../system/tokens";
import { AMBER_LIGHT, GRID_STRONG, drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

export function ScopeGraph({
  viz, label, spectrum,
}: {
  viz: VizState;
  label: string;
  spectrum: boolean;
}) {
  const spec = useSpectrum();
  const smooth = useRef(new Float32Array(256));
  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h, -24, 12);
    if (spectrum) {
      const { vals, peaks } = spec(viz.spectrum, w);
      drawSpectrum(ctx, w, h, vals, peaks, 0.5);
    }
    const data = viz.scope && viz.scope.length ? viz.scope : viz.sample ?? [];
    ctx.strokeStyle = GRID_STRONG;
    ctx.beginPath(); ctx.moveTo(0, h / 2); ctx.lineTo(w, h / 2); ctx.stroke();

    const n = smooth.current.length;
    const grad = ctx.createLinearGradient(0, 0, 0, h);
    grad.addColorStop(0, amberA(0.24));
    grad.addColorStop(0.5, amberA(0.04));
    grad.addColorStop(1, amberA(0.24));
    ctx.beginPath();
    ctx.moveTo(0, h / 2);
    // prefers-reduced-motion snaps instead of smoothing (no animation); a
    // frozen visualiser holds its current shape (ease 0).
    const ease = prefersReducedMotion() ? 1 : isVizFrozen() ? 0 : 0.4;
    for (let i = 0; i < n; i++) {
      const src = data.length ? data[Math.floor((i / n) * data.length)] ?? 0 : 0;
      smooth.current[i] += (Math.max(-1, Math.min(1, src)) - smooth.current[i]) * ease;
      ctx.lineTo((i / (n - 1)) * w, h / 2 - smooth.current[i] * h * 0.42);
    }
    ctx.lineTo(w, h / 2);
    ctx.closePath();
    ctx.fillStyle = grad;
    ctx.fill();

    ctx.beginPath();
    for (let i = 0; i < n; i++) {
      const x = (i / (n - 1)) * w;
      const y = h / 2 - smooth.current[i] * h * 0.42;
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = AMBER_LIGHT;
    ctx.lineWidth = 1.6;
    ctx.shadowColor = amberA(0.6);
    ctx.shadowBlur = 8;
    ctx.stroke();
    ctx.shadowBlur = 0;
    title(ctx, label.toUpperCase());
  }, `${label} waveform display`);
  return <canvas ref={ref} className="h-full w-full" />;
}
