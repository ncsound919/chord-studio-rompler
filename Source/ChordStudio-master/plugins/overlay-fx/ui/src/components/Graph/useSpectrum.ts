import { useRef } from "react";
import { isVizFrozen } from "../../app/vizActivity";
import { prefersReducedMotion } from "../../system/tokens";
import { BINS, spectrumTargets } from "./canvasDraw";

export function useSpectrum() {
  const vals = useRef(new Float32Array(BINS));
  const peaks = useRef(new Float32Array(BINS));
  return (spec: number[] | undefined, w: number) => {
    // prefers-reduced-motion snaps instead of smoothing (no animation); when
    // the visualiser is frozen the smoothing must not advance at all.
    const reduced = prefersReducedMotion();
    const ease = reduced ? 1 : isVizFrozen() ? 0 : 0.34;
    if (spec && spec.length && ease > 0) {
      const target = new Float32Array(BINS);
      spectrumTargets(spec, w, target);
      for (let i = 0; i < BINS; i++) {
        vals.current[i] += (target[i] - vals.current[i]) * ease;
        peaks.current[i] = reduced
          ? vals.current[i]
          : Math.max(vals.current[i], peaks.current[i] - 0.45);
      }
    }
    return { vals: vals.current, peaks: peaks.current };
  };
}
