import { useRef } from "react";
import type { ParamDef } from "../../types";
import { by } from "../../lib/eq";
import { isVizFrozen } from "../../app/vizActivity";
import { amberA, canvasFont, prefersReducedMotion, type as typeScale, whiteA } from "../../system/tokens";
import { AMBER_LIGHT, GRID_STRONG, LABEL, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";

export function SatGraph({ params }: { params: ParamDef[] }) {
  const drive = by(params, /drive/i, 4);
  const mix = by(params, /mix/i, 0.5);
  const mode = by(params, /mode/i, 0);
  const smooth = useRef(new Float32Array(256));

  const shape = (x: number) => {
    const d = 1 + drive / 6;
    switch (Math.round(mode)) {
      case 1: return Math.tanh(x * d) / Math.tanh(d) * 0.9 + x * 0.05;
      case 2: return (x - x * x * x / 3 + x * x * 0.18) * Math.min(1, d / 2);
      case 3: return Math.max(-0.9, Math.min(0.9, x * d));
      default: return Math.tanh(x * (1 + drive / 8));
    }
  };

  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h, -24, 12);
    title(ctx, "WAVESHAPE");

    const x0 = 40;
    const y0 = h / 2;
    ctx.strokeStyle = GRID_STRONG;
    ctx.beginPath();
    ctx.moveTo(0, y0); ctx.lineTo(w, y0);
    ctx.moveTo(x0 + (w - x0) / 2, 0); ctx.lineTo(x0 + (w - x0) / 2, h);
    ctx.stroke();

    ctx.beginPath();
    for (let i = 0; i <= 200; i++) {
      const x = (i / 200) * 2 - 1;
      const y = shape(x);
      const px = x0 + ((x + 1) / 2) * (w - x0 - 8);
      const py = y0 - y * (h / 2 - 12);
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    }
    ctx.strokeStyle = AMBER_LIGHT;
    ctx.lineWidth = 2;
    ctx.shadowColor = amberA(0.6);
    ctx.shadowBlur = 8;
    ctx.stroke();
    ctx.shadowBlur = 0;

    const n = smooth.current.length;
    // prefers-reduced-motion snaps instead of smoothing (no animation); a
    // frozen visualiser holds its current shape (ease 0).
    const ease = prefersReducedMotion() ? 1 : isVizFrozen() ? 0 : 0.5;
    for (let i = 0; i < n; i++) {
      const t = i / (n - 1);
      const src = Math.sin(t * Math.PI * 6) * 0.8;
      smooth.current[i] += (src - smooth.current[i]) * ease;
      const x = x0 + t * (w - x0 - 8);
      const shaped = smooth.current[i] * mix + smooth.current[i] * (1 - mix);
      const y = y0 - shape(shaped) * (h / 2 - 12);
      if (i === 0) ctx.beginPath();
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = whiteA(0.45);
    ctx.lineWidth = 1;
    ctx.stroke();

    ctx.fillStyle = LABEL;
    ctx.textAlign = "right";
    ctx.font = canvasFont(600, typeScale.micro);
    ctx.fillText(`DRIVE ${drive.toFixed(1)} dB · MIX ${(mix * 100).toFixed(0)}%`, w - 6, 12);
  }, "Saturation waveshape curve");
  return <canvas ref={ref} className="h-full w-full" />;
}
