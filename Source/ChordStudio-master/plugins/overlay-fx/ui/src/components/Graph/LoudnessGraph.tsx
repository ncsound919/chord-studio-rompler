import type { VizState } from "../../types";
import { canvasFont, colors, type as typeScale, whiteA } from "../../system/tokens";
import { LABEL, drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

export function LoudnessGraph({ viz }: { viz: VizState }) {
  const spec = useSpectrum();
  const st = viz.lufs?.shortTerm ?? -60;
  const mo = viz.lufs?.momentary ?? -60;
  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h, -72, 12);
    const { vals, peaks } = spec(viz.spectrum, w);
    drawSpectrum(ctx, w, h, vals, peaks, 0.5);
    title(ctx, "SPECTRUM · LOUDNESS");

    const barH = 9;
    const bx = 12;
    const bw = w - 24;
    const by = h - 26;
    const lo = -30;
    const hi = 0;
    const xOf = (v: number) => bx + ((v - lo) / (hi - lo)) * bw;
    ctx.fillStyle = whiteA(0.05);
    ctx.beginPath(); ctx.roundRect(bx, by, bw, barH, 4); ctx.fill();
    ctx.fillStyle = colors.meter.safeBand;
    ctx.fillRect(xOf(-16), by, xOf(-9) - xOf(-16), barH);
    const grad = ctx.createLinearGradient(bx, 0, bx + bw, 0);
    grad.addColorStop(0, colors.meter.low);
    grad.addColorStop(0.55, colors.meter.midLow);
    grad.addColorStop(0.82, colors.meter.midHigh);
    grad.addColorStop(1, colors.meter.high);
    ctx.fillStyle = grad;
    ctx.beginPath(); ctx.roundRect(bx, by, Math.max(0, xOf(Math.min(hi, Math.max(lo, st))) - bx), barH, 4); ctx.fill();
    ctx.fillStyle = colors.studio[900]; ctx.fillRect(xOf(st) - 1.5, by - 3, 3, barH + 6);
    ctx.fillStyle = colors.white; ctx.fillRect(xOf(mo) - 1, by - 5, 2, barH + 10);
    ctx.font = canvasFont(500, typeScale.micro);
    ctx.fillStyle = LABEL; ctx.textAlign = "center";
    for (const v of [-30, -24, -18, -12, -6, 0]) ctx.fillText(`${v}`, xOf(v), by + barH + 12);

    ctx.textAlign = "left";
    ctx.fillStyle = colors.bright;
    ctx.font = canvasFont(700, typeScale.hero);
    ctx.fillText(st.toFixed(1), 12, h - 46);
    ctx.fillStyle = LABEL;
    ctx.font = canvasFont(600, typeScale.micro);
    ctx.fillText("SHORT-TERM LUFS", 14, h - 34);
    ctx.textAlign = "right";
    ctx.fillStyle = whiteA(0.55);
    ctx.font = canvasFont(600, typeScale.chrome);
    ctx.fillText(`M ${mo.toFixed(1)}`, w - 12, h - 46);
    ctx.fillStyle = LABEL;
    ctx.font = canvasFont(600, typeScale.micro);
    ctx.fillText("MOMENTARY", w - 12, h - 34);
  }, "Spectrum and loudness display");
  return <canvas ref={ref} className="h-full w-full" />;
}
