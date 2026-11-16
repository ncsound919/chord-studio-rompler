import type { VizState } from "../../types";
import { amberA, amberLineA, canvasFont, colors, type as typeScale } from "../../system/tokens";
import { LABEL, drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

export function IrGraph({ viz, label }: { viz: VizState; label: string }) {
  const spec = useSpectrum();
  const ir = viz.ir ?? [];
  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h, -72, 12);

    const { vals, peaks } = spec(viz.spectrum, w);
    drawSpectrum(ctx, w, h, vals, peaks, 0.5);

    if (ir.length > 1) {
      const xOf = (i: number) => (i / (ir.length - 1)) * w;
      const yOf = (v: number) => h - Math.max(0.001, v) * h * 0.92;

      const grad = ctx.createLinearGradient(0, 0, 0, h);
      grad.addColorStop(0, amberA(0.30));
      grad.addColorStop(0.6, amberA(0.08));
      grad.addColorStop(1, amberA(0));

      ctx.beginPath();
      ctx.moveTo(0, h);
      for (let i = 0; i < ir.length; i++) ctx.lineTo(xOf(i), yOf(ir[i]));
      ctx.lineTo(w, h);
      ctx.closePath();
      ctx.fillStyle = grad;
      ctx.fill();

      ctx.beginPath();
      for (let i = 0; i < ir.length; i++) {
        const x = xOf(i);
        const y = yOf(ir[i]);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = amberLineA(0.85);
      ctx.lineWidth = 1.4;
      ctx.shadowColor = amberA(0.5);
      ctx.shadowBlur = 6;
      ctx.stroke();
      ctx.shadowBlur = 0;
    } else {
      ctx.fillStyle = LABEL;
      ctx.font = canvasFont(500, typeScale.chrome);
      ctx.textAlign = "center";
      ctx.fillText("NO IMPULSE RESPONSE LOADED", w / 2, h / 2);
    }

    ctx.textAlign = "left";
    ctx.fillStyle = colors.label;
    ctx.font = canvasFont(500, typeScale.micro);
    ctx.fillText("IR ENVELOPE", 6, h - 6);

    title(ctx, `${label.toUpperCase()} · WET SPECTRUM`);
  }, `${label} impulse response display`);
  return <canvas ref={ref} className="h-full w-full" />;
}
