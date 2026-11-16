import type { VizState } from "../../types";
import { drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

export function SpectrumGraph({ viz, label }: { viz: VizState; label: string }) {
  const spec = useSpectrum();
  const ref = useCanvas((ctx, w, h) => {
    gridPro(ctx, w, h);
    const { vals, peaks } = spec(viz.spectrum, w);
    drawSpectrum(ctx, w, h, vals, peaks, 0.6);
    title(ctx, label.toUpperCase());
  }, `${label} spectrum display`);
  return <canvas ref={ref} className="h-full w-full" />;
}
