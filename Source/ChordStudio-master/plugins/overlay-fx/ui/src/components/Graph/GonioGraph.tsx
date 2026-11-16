import type { VizState } from "../../types";
import { amberA, canvasFont, colors, type as typeScale } from "../../system/tokens";
import { GRID, GRID_STRONG, LABEL, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";

export function GonioGraph({ viz }: { viz: VizState }) {
  const ref = useCanvas((ctx, w, h) => {
    title(ctx, "STEREO FIELD");
    const cx = w / 2;
    const cy = h / 2 + 6;
    const R = Math.min(w, h) / 2 - 26;
    ctx.strokeStyle = GRID_STRONG;
    ctx.beginPath();
    ctx.arc(cx, cy, R, 0, Math.PI * 2);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx, cy - R); ctx.lineTo(cx, cy + R);
    ctx.moveTo(cx - R, cy); ctx.lineTo(cx + R, cy);
    ctx.strokeStyle = GRID;
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx - R * Math.cos(Math.PI / 4), cy + R * Math.sin(Math.PI / 4));
    ctx.lineTo(cx + R * Math.cos(Math.PI / 4), cy - R * Math.sin(Math.PI / 4));
    ctx.strokeStyle = colors.faintLine;
    ctx.setLineDash([2, 4]);
    ctx.stroke();
    ctx.setLineDash([]);

    const data = viz.scope && viz.scope.length ? viz.scope : [];
    ctx.save();
    ctx.beginPath();
    ctx.arc(cx, cy, R, 0, Math.PI * 2);
    ctx.clip();
    ctx.fillStyle = amberA(0.35);
    for (let i = 1; i < data.length; i++) {
      const l = data[i] ?? 0;
      const r = data[data.length - 1 - i] ?? 0;
      ctx.fillRect(cx + (l - r) * R * 0.7, cy - (l + r) * R * 0.5, 1.6, 1.6);
    }
    ctx.restore();
    ctx.fillStyle = LABEL;
    ctx.font = canvasFont(600, typeScale.micro);
    ctx.textAlign = "center";
    ctx.fillText("L", cx - R - 10, cy + 3);
    ctx.fillText("R", cx + R + 10, cy + 3);
  }, "Stereo field display");
  return <canvas ref={ref} className="h-full w-full" />;
}
