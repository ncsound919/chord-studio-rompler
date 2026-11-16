import { useLayoutEffect, useRef, useState, type ReactNode } from "react";

/**
 * Fits a fixed-size instrument panel (e.g. the 1320x780 Sampler) to the
 * container WIDTH, like a plugin host scales its editor, and scrolls when the
 * height doesn't fit. It never shrinks below `minScale` (default 0.85): below
 * that, keys drop under their minimum hit size, so scrolling beats shrinking.
 * Without this the deck's bottom/right edges were clipped with no scrollbar.
 */
export function FitScale({ width, height, maxScale = 1.4, minScale = 0.85, children }: { width: number; height: number; maxScale?: number; minScale?: number; children: ReactNode }) {
  const outer = useRef<HTMLDivElement | null>(null);
  const [scale, setScale] = useState(1);

  useLayoutEffect(() => {
    const el = outer.current;
    if (!el) return;
    const fit = () => {
      const s = Math.max(minScale, Math.min(el.clientWidth / width, maxScale));
      setScale(Number.isFinite(s) && s > 0 ? s : 1);
    };
    fit();
    const ro = typeof ResizeObserver !== "undefined" ? new ResizeObserver(fit) : null;
    ro?.observe(el);
    return () => ro?.disconnect();
  }, [width, height, maxScale, minScale]);

  return (
    <div ref={outer} style={{ flex: "1 1 auto", minWidth: 0, minHeight: 0, overflow: "auto" }}>
      {/* Sized box so the scroll area matches the scaled panel. */}
      <div style={{ width: width * scale, height: height * scale, margin: "0 auto", position: "relative" }}>
        <div style={{ position: "absolute", left: 0, top: 0, width, height, transform: `scale(${scale})`, transformOrigin: "top left" }}>
          {children}
        </div>
      </div>
    </div>
  );
}
