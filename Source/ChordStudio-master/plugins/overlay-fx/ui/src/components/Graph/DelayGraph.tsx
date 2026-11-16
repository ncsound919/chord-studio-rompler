import type { VizState } from "../../types";
import { amberA, amberLineA, canvasFont, colors, type as typeScale } from "../../system/tokens";
import { AMBER, AMBER_LIGHT, LABEL, drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

export function DelayGraph({ viz, label }: { viz: VizState; label: string }) {
  const spec = useSpectrum();
  const taps = viz.taps ?? [];
  const tapsR = viz.tapsR ?? [];
  const env = viz.envelope ?? [];

  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h, -72, 12);

    const { vals, peaks } = spec(viz.spectrum, w);
    drawSpectrum(ctx, w, h, vals, peaks, 0.32);

    const baseY = h - 18;
    const maxAmp = Math.max(0.0001, ...env);
    const maxT = Math.max(1, ...taps, ...tapsR);
    const xOf = (ms: number) => (ms / maxT) * w;

    ctx.strokeStyle = colors.gridStrong;
    ctx.beginPath();
    ctx.moveTo(0, baseY);
    ctx.lineTo(w, baseY);
    ctx.stroke();

    const stem = (ms: number, amp: number, color: string) => {
      const x = xOf(ms);
      const hh = (amp / maxAmp) * (baseY - 14) * 0.92;
      ctx.strokeStyle = color;
      ctx.lineWidth = 1.4;
      ctx.beginPath();
      ctx.moveTo(x, baseY);
      ctx.lineTo(x, baseY - Math.max(2, hh));
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(x, baseY - Math.max(2, hh), 2.2, 0, Math.PI * 2);
      ctx.fillStyle = color;
      ctx.fill();
    };

    for (let i = 0; i < taps.length; i++) stem(taps[i], env[i] ?? 0, AMBER);
    for (let i = 0; i < tapsR.length; i++) stem(tapsR[i], env[i] ?? 0, AMBER_LIGHT);

    // Decay envelope through the left taps.
    if (taps.length > 1) {
      ctx.beginPath();
      taps.forEach((ms, i) => {
        const x = xOf(ms);
        const y = baseY - ((env[i] ?? 0) / maxAmp) * (baseY - 14) * 0.92;
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      ctx.strokeStyle = amberLineA(0.7);
      ctx.lineWidth = 1.2;
      ctx.stroke();
    }

    ctx.fillStyle = LABEL;
    ctx.font = canvasFont(500, typeScale.micro);
    ctx.textAlign = "left";
    ctx.fillText("L", 4, baseY - 4);
    ctx.fillStyle = amberA(0.9);
    ctx.textAlign = "right";
    ctx.fillText(`R ${tapsR.length ? Math.round(maxT) : 0} ms`, w - 4, baseY + 13);

    title(ctx, `${label.toUpperCase()} · TAPS / DECAY`);
  }, `${label} delay tap display`);

  return <canvas ref={ref} className="h-full w-full" />;
}
