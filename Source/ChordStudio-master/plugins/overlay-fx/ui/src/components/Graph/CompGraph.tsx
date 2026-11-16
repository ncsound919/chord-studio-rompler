import { useRef } from "react";
import type { ParamDef, VizState } from "../../types";
import { by } from "../../lib/eq";
import { isVizFrozen } from "../../app/vizActivity";
import { amberA, canvasFont, colors, type as typeScale, whiteA } from "../../system/tokens";
import { AMBER_LIGHT, LABEL, dbGrid, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";

export function CompGraph({ params, viz }: { params: ParamDef[]; viz: VizState }) {
  const hist = useRef(new Float32Array(240));
  const thresh = by(params, /thresh/i, -20);
  const ratio = by(params, /ratio/i, 4);
  const knee = by(params, /knee/i, 6);
  const makeup = by(params, /makeup/i, 0);

  const ref = useCanvas((ctx, w, h) => {
    dbGrid(ctx, w, h);
    title(ctx, "TRANSFER · GAIN REDUCTION");

    const x0 = 8;
    const span = w - 24;
    const top = h - 8;
    const mapX = (db: number) => x0 + ((db + 60) / 60) * span;
    const mapY = (db: number) => top - ((db + 60) / 60) * (h - 16);

    ctx.beginPath();
    for (let x = 0; x <= span; x += 2) {
      const inDb = (x / span) * 60 - 60;
      let outDb = inDb + makeup;
      const over = inDb - thresh;
      if (knee > 0 && Math.abs(over) <= knee / 2) {
        const t = over + knee / 2;
        outDb = inDb + makeup - ((1 - 1 / ratio) * t * t) / (2 * knee);
      } else if (over > knee / 2) {
        outDb = thresh + over / ratio + makeup;
      }
      const px = mapX(inDb);
      const py = mapY(outDb);
      if (x === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    }
    ctx.strokeStyle = AMBER_LIGHT;
    ctx.lineWidth = 2;
    ctx.shadowColor = amberA(0.6);
    ctx.shadowBlur = 8;
    ctx.stroke();
    ctx.shadowBlur = 0;

    const tx = mapX(thresh);
    ctx.strokeStyle = colors.subtleLine;
    ctx.setLineDash([2, 3]);
    ctx.beginPath(); ctx.moveTo(tx, 0); ctx.lineTo(tx, top); ctx.stroke();
    ctx.setLineDash([]);
    ctx.fillStyle = LABEL;
    ctx.textAlign = "left";
    ctx.font = canvasFont(500, typeScale.micro);
    ctx.fillText(`T ${thresh.toFixed(0)}  R ${ratio.toFixed(1)}:1  K ${knee.toFixed(0)}`, 6, 24);

    const inDb = (viz.meters?.in ?? 0.5) * 60 - 60;
    const over2 = inDb - thresh;
    const outDb = over2 > 0 ? thresh + over2 / ratio : inDb;
    ctx.beginPath();
    ctx.arc(mapX(inDb), mapY(outDb + makeup), 4.5, 0, Math.PI * 2);
    ctx.fillStyle = colors.white;
    ctx.shadowColor = whiteA(0.8);
    ctx.shadowBlur = 10;
    ctx.fill();
    ctx.shadowBlur = 0;

    const gr = Math.min(1, (viz.meters?.gr ?? 0) / 24);
    if (!isVizFrozen()) {
      for (let i = 0; i < hist.current.length - 1; i++) hist.current[i] = hist.current[i + 1];
      hist.current[hist.current.length - 1] = gr;
    }
    ctx.beginPath();
    for (let i = 0; i < hist.current.length; i++) {
      const x = x0 + (i / (hist.current.length - 1)) * span;
      const y = top - hist.current[i] * (h - 24) * 0.55;
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = colors.meter.gr;
    ctx.lineWidth = 1.4;
    ctx.stroke();
    ctx.fillStyle = colors.meter.grDim;
    ctx.textAlign = "right";
    ctx.font = canvasFont(500, typeScale.micro);
    ctx.fillText(`GR ${(viz.meters?.gr ?? 0).toFixed(1)} dB`, w - 6, 12);
  }, "Compressor transfer curve and gain reduction history");
  return <canvas ref={ref} className="h-full w-full" />;
}
