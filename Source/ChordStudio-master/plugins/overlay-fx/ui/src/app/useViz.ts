import { useEffect, useRef, useState } from "react";
import type { VizKind, VizState } from "../types";
import { backend } from "../lib/bridge";
import {
  initVizGate,
  notifyVizActivity,
  setVizFrozen,
  simulatedActivity,
  updateVizGate,
} from "./vizActivity";

export interface PeakState {
  in: number;
  outL: number;
  outR: number;
  gr: number;
}

const DECAY_PER_SEC = 0.36;
const COMMIT_MS = 30;
// While frozen the native getViz() poll drops to ~4 Hz; when activity returns
// the loop goes back to the normal 60 Hz requestAnimationFrame cadence.
const IDLE_POLL_MS = 250;
const KEYS = ["in", "outL", "outR", "gr"] as const;

export function useViz(kind: VizKind | undefined) {
  const [viz, setViz] = useState<VizState>({});
  const peaks = useRef<PeakState>({ in: 0, outL: 0, outR: 0, gr: 0 });
  const kindRef = useRef<VizKind | undefined>(kind);
  kindRef.current = kind;

  useEffect(() => {
    let raf = 0;
    const start = performance.now();
    let last = start;
    let lastCommit = 0;
    let lastPoll = 0;
    let frozen = false;
    let gate = initVizGate(start);
    let mock: typeof import("../mock") | null = null;
    let loadingMock = false;
    // DEV has no audio thread — seed a decaying activity so the mock graph
    // still moves briefly on load, then settles.
    if (!backend.embedded) notifyVizActivity(start);

    const decay = (meters: VizState["meters"], dt: number) => {
      if (!meters) return;
      for (const k of KEYS) {
        const v = meters[k] / (k === "gr" ? 24 : 1);
        peaks.current[k] = Math.max(v, peaks.current[k] - DECAY_PER_SEC * dt);
      }
    };

    const applyGate = (activity: number, now: number): boolean => {
      gate = updateVizGate(gate, activity, now);
      if (gate.frozen !== frozen) {
        frozen = gate.frozen;
        setVizFrozen(frozen);
      }
      return frozen;
    };

    const frame = (now: number) => {
      raf = requestAnimationFrame(frame);
      const dt = Math.min(0.1, Math.max(0, (now - last) / 1000));
      last = now;
      if (typeof document !== "undefined" && document.hidden) return;

      if (backend.embedded) {
        if (frozen && now - lastPoll < IDLE_POLL_MS) return;
        lastPoll = now;
        void backend.getViz().then((next) => {
          // Hosts that do not emit an activity envelope yet stay animated
          // (value 1) rather than freezing permanently; an explicit 0 freezes.
          if (applyGate(next.activity ?? 1, now)) return;
          decay(next.meters, dt);
          if (now - lastCommit > COMMIT_MS) {
            lastCommit = now;
            setViz(next);
          }
        }).catch(() => {});
        return;
      }

      if (!import.meta.env.DEV) return;

      if (!mock && !loadingMock) {
        loadingMock = true;
        void import("../mock")
          .then((mod) => { mock = mod; })
          .catch(() => { loadingMock = false; });
      }
      if (!mock) return;
      if (applyGate(simulatedActivity(now), now)) return;
      const next = mock.makeViz(String(kindRef.current ?? "spectrum"), (now - start) / 1000);
      decay(next.meters, dt);
      if (now - lastCommit > COMMIT_MS) {
        lastCommit = now;
        setViz(next);
      }
    };

    raf = requestAnimationFrame(frame);
    return () => {
      cancelAnimationFrame(raf);
      setVizFrozen(false);
    };
  }, []);

  return { viz, peaks };
}
