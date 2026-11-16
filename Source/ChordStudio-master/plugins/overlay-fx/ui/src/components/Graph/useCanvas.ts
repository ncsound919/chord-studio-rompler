import { useEffect, useRef } from "react";
import { useUiScale } from "../../app/uiScale";
import { subscribeVizFrozen } from "../../app/vizActivity";

export type DrawFn = (ctx: CanvasRenderingContext2D, w: number, h: number) => void;

export function useCanvas(draw: DrawFn, label?: string) {
  const ref = useRef<HTMLCanvasElement | null>(null);
  const drawRef = useRef(draw);
  drawRef.current = draw;
  const lastDraw = useRef<DrawFn | null>(null);
  const frozen = useRef(false);
  const size = useRef({ w: 0, h: 0, s: 0 });
  // Same scale state the toolbar scale control writes — the backing store
  // is multiplied by devicePixelRatio * uiScale so text stays crisp at
  // 125%/150%.
  const uiScale = useUiScale();

  // When the visualiser is frozen we hold the last drawn frame: no per-rAF
  // redraw, no smoothing. A size change (resize/scale) or a fresh React render
  // (param edit) still forces a single redraw so the UI stays correct.
  useEffect(() => subscribeVizFrozen((f) => { frozen.current = f; }), []);

  useEffect(() => {
    const canvas = ref.current;
    if (canvas) {
      canvas.setAttribute("role", "img");
      if (label) canvas.setAttribute("aria-label", label);
      else canvas.removeAttribute("aria-label");
    }
    const parent = canvas?.parentElement;
    if (!canvas || !parent) return;
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    let raf = 0;
    const frame = () => {
      const dpr = window.devicePixelRatio || 1;
      const eff = dpr * uiScale;
      const w = parent.clientWidth;
      const h = parent.clientHeight;
      const sizeChanged = w !== size.current.w || h !== size.current.h || eff !== size.current.s;
      if (frozen.current && !sizeChanged && drawRef.current === lastDraw.current) {
        raf = requestAnimationFrame(frame);
        return;
      }
      if (sizeChanged) {
        size.current = { w, h, s: eff };
        canvas.width = Math.max(1, Math.floor(w * eff));
        canvas.height = Math.max(1, Math.floor(h * eff));
        canvas.style.width = `${w}px`;
        canvas.style.height = `${h}px`;
      }
      ctx.setTransform(eff, 0, 0, eff, 0, 0);
      ctx.clearRect(0, 0, w, h);
      drawRef.current(ctx, w, h);
      lastDraw.current = drawRef.current;
      raf = requestAnimationFrame(frame);
    };
    raf = requestAnimationFrame(frame);
    return () => cancelAnimationFrame(raf);
  }, [uiScale, label]);

  return ref;
}
