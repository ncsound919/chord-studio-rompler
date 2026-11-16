import { Seg } from "../../console-ui";
import { useEffect, useRef, useState } from "react";
import type { ParamDef, VizState } from "../../types";
import { bandGainDb, freqToX, gainToY, xToFreq, yToGain, type Band } from "../../lib/curve";
import { BAND_LABEL, grabBand, nearestBand } from "../../lib/eq";
import { amberA, canvasFont, colors, type as typeScale, whiteA } from "../../system/tokens";
import { AMBER, AMBER_LIGHT, drawSpectrum, gridPro, title } from "./canvasDraw";
import { useCanvas } from "./useCanvas";
import { useSpectrum } from "./useSpectrum";

const RANGES = [3, 6, 12, 18, 30];
const HIT_RADIUS = 18;
const GAIN_LIMIT = 18;

export function EqGraph({
  bands, params, viz, onChange, selected, onSelect, solo,
}: {
  bands: Band[];
  params: ParamDef[];
  viz: VizState;
  onChange: (id: string, v: number) => void;
  selected: string | null;
  onSelect: (id: string) => void;
  solo: string | null;
}) {
  const bandsRef = useRef<Band[]>([]);
  bandsRef.current = bands;
  const paramsRef = useRef(params);
  paramsRef.current = params;
  const onChangeRef = useRef(onChange);
  onChangeRef.current = onChange;
  const spec = useSpectrum();
  const dragRef = useRef<string | null>(null);
  const surfaceRef = useRef<HTMLDivElement | null>(null);
  const [hoverBand, setHoverBand] = useState<string | null>(null);
  const [range, setRange] = useState(18);
  const bounds = useRef({ w: 0, h: 0 });
  // The curve only changes with the bands, width, range or solo; cache it
  // instead of recomputing every biquad for every pixel on every frame.
  const curveCache = useRef<{ key: string; ys: Float32Array }>({ key: "", ys: new Float32Array(0) });

  // Pointer position in the canvas's layout pixels. getBoundingClientRect is in
  // visual pixels (it includes the app's UI-scale transform), bounds are in
  // layout pixels -- mixing them broke hit-testing at 125%/150% UI scale.
  const localPos = (e: { clientX: number; clientY: number; currentTarget: EventTarget }) => {
    const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
    const sx = r.width > 0 && bounds.current.w > 0 ? bounds.current.w / r.width : 1;
    const sy = r.height > 0 && bounds.current.h > 0 ? bounds.current.h / r.height : 1;
    return { px: (e.clientX - r.left) * sx, py: (e.clientY - r.top) * sy };
  };

  // Wheel over a bell (LM/HM) adjusts its Q. Registered natively with
  // `passive: false` so the wheel does not scroll the host page.
  const wheelRef = useRef<(e: WheelEvent) => void>(() => {});
  wheelRef.current = (e) => {
    if (!hoverBand) return;
    const b = bandsRef.current.find((x) => x.id === hoverBand);
    if (!b?.qId) return;
    e.preventDefault();
    const def = paramsRef.current.find((p) => p.id === b.qId);
    const step = def ? (def.max - def.min) / 50 : 0.1;
    const min = def?.min ?? 0.1;
    const max = def?.max ?? 18;
    const next = Math.min(max, Math.max(min, b.q + (e.deltaY < 0 ? step : -step)));
    onChangeRef.current(b.qId, next);
  };
  useEffect(() => {
    const el = surfaceRef.current;
    if (!el) return;
    const onWheel = (e: WheelEvent) => wheelRef.current(e);
    el.addEventListener("wheel", onWheel, { passive: false });
    return () => el.removeEventListener("wheel", onWheel);
  }, []);

  const ref = useCanvas((ctx, w, h) => {
    bounds.current = { w, h };
    const { vals, peaks } = spec(viz.spectrum, w);
    gridPro(ctx, w, h, -60, 30, range);
    drawSpectrum(ctx, w, h, vals, peaks, 0.4);
    title(ctx, "EQ");

    const bs = bandsRef.current;
    const y0 = gainToY(0, h, range);
    const key = JSON.stringify([w, h, range, solo, bs.map((b) => [b.kind, b.freq, b.gain, b.q, b.on, b.order])]);
    if (curveCache.current.key !== key) {
      const ys = new Float32Array(Math.floor(w / 2) + 1);
      for (let i = 0; i < ys.length; i++) {
        const f = xToFreq(i * 2, w);
        let db = 0;
        for (const b of bs) if (!solo || b.id === solo) db += bandGainDb(b, f);
        ys[i] = gainToY(db, h, range);
      }
      curveCache.current = { key, ys };
    }
    const ys = curveCache.current.ys;

    ctx.beginPath();
    for (let i = 0; i < ys.length; i++) ctx.lineTo(i * 2, ys[i]);
    ctx.save();
    ctx.lineTo(w, y0);
    ctx.lineTo(0, y0);
    ctx.closePath();
    const fill = ctx.createLinearGradient(0, 0, 0, h);
    fill.addColorStop(0, amberA(0.20));
    fill.addColorStop(0.5, amberA(0.05));
    fill.addColorStop(1, amberA(0.14));
    ctx.fillStyle = fill;
    ctx.fill();
    ctx.restore();

    ctx.beginPath();
    for (let i = 0; i < ys.length; i++) {
      if (i === 0) ctx.moveTo(0, ys[i]);
      else ctx.lineTo(i * 2, ys[i]);
    }
    ctx.strokeStyle = AMBER_LIGHT;
    ctx.lineWidth = 2;
    ctx.shadowColor = amberA(0.7);
    ctx.shadowBlur = 10;
    ctx.stroke();
    ctx.shadowBlur = 0;

    const DYN = "rgba(125, 211, 252, 0.9)";

    for (const b of bs) {
      const focused = selected === b.id || hoverBand === b.id || dragRef.current === b.id;
      const dimmed = (solo && solo !== b.id) || !b.on;
      const dynamic = Boolean(b.dynOn && b.dynRange);
      const col = dimmed ? whiteA(0.22) : dynamic ? DYN : AMBER;
      const x = freqToX(b.freq, w);
      const y = gainToY(b.gain, h, range);

      // Dynamic swing indicator: where the band moves when the detector fires.
      // The DSP drives it toward gain - range (fx/DynamicEq.h: target =
      // -copysign(amount, range)), so draw it there.
      if (dynamic && !dimmed) {
        const yDyn = gainToY(b.gain - (b.dynRange ?? 0), h, range);
        ctx.beginPath();
        ctx.moveTo(x, y);
        ctx.lineTo(x, yDyn);
        ctx.strokeStyle = "rgba(125, 211, 252, 0.45)";
        ctx.lineWidth = 3;
        ctx.stroke();
        ctx.beginPath();
        ctx.arc(x, yDyn, 3, 0, Math.PI * 2);
        ctx.fillStyle = DYN;
        ctx.fill();
      }

      ctx.beginPath();
      ctx.arc(x, y, focused ? 9 : 7, 0, Math.PI * 2);
      ctx.fillStyle = colors.nodeFill;
      ctx.fill();
      ctx.lineWidth = focused ? 2 : 1.2;
      ctx.strokeStyle = focused ? colors.white : whiteA(0.35);
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(x, y, 3.4, 0, Math.PI * 2);
      ctx.fillStyle = col;
      ctx.shadowColor = amberA(0.9);
      ctx.shadowBlur = dimmed ? 0 : focused ? 12 : 6;
      ctx.fill();
      ctx.shadowBlur = 0;
      if (focused) {
        ctx.fillStyle = whiteA(0.85);
        ctx.font = canvasFont(600, typeScale.micro);
        ctx.textAlign = "center";
        ctx.fillText(`${BAND_LABEL[b.id]} ${Math.round(b.freq)} Hz`, x, y - 16);
      }
    }
  }, `EQ curve, ${bands.length} bands`);

  const grab = (px: number, py: number) => {
    const r = bounds.current;
    const hit = grabBand(bandsRef.current, px, py, r.w, r.h, range);
    if (!hit) return;
    onSelect(hit.band.id);
    onChange(hit.band.freqId, hit.freq);
    if (hit.band.gainId) onChange(hit.band.gainId, hit.gain);
  };

  return (
    <div className="relative flex h-full w-full flex-col">
      <div
        ref={surfaceRef}
        className="relative min-h-0 flex-1 cursor-crosshair"
        onPointerDown={(e) => {
          const { px, py } = localPos(e);
          const { best, d } = nearestBand(bandsRef.current, px, py, bounds.current.w, bounds.current.h, range);
          if (best && d < HIT_RADIUS) {
            dragRef.current = best.id;
            onSelect(best.id);
            (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
          }
        }}
        onPointerMove={(e) => {
          const { px, py } = localPos(e);
          const r = bounds.current;
          if (!dragRef.current) {
            const { best, d } = nearestBand(bandsRef.current, px, py, bounds.current.w, bounds.current.h, range);
            setHoverBand(best && d < HIT_RADIUS ? best.id : null);
            return;
          }
          const b = bandsRef.current.find((x) => x.id === dragRef.current);
          if (!b) return;
          const lockGain = e.shiftKey && b.gainId;
          if (!lockGain) onChange(b.freqId, Math.round(xToFreq(px, r.w)));
          if (b.gainId && !e.altKey) onChange(b.gainId, Math.max(-GAIN_LIMIT, Math.min(GAIN_LIMIT, yToGain(py, r.h, range))));
        }}
        onPointerUp={() => { dragRef.current = null; }}
        onPointerLeave={() => setHoverBand(null)}
        onDoubleClick={(e) => {
          const { px, py } = localPos(e);
          grab(px, py);
        }}
      >
        <canvas ref={ref} className="h-full w-full" />

        {/* Clear of the level meters on the right edge (4 x 6 px + gaps). */}
        <div className="absolute top-2.5" style={{ right: 64 }}>
          <Seg label="Graph range, dB" value={String(range)} onChange={(v) => setRange(Number(v))}
            options={RANGES.map((rg) => ({ id: String(rg), label: `±${rg}` }))} style={{ width: 300 }} />
        </div>
      </div>
    </div>
  );
}
