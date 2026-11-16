// Shared visualiser-activity signal.
//
// `useViz` owns the audio activity measurement and flips a global `frozen`
// flag when nothing has been playing for a while. Graph canvases subscribe to
// that flag so they stop animating (and hold their last frame) while frozen,
// and `useSpectrum` reads it synchronously so its smoothing cannot advance.

export const VIZ_LOW_ACTIVITY = 0.02;
export const VIZ_HOLD_MS = 1500;

// Time since the last UI edit before the DEV mock's simulated activity is
// fully decayed. The mock behaves exactly like the native activity envelope.
const SIM_DECAY_S = 1.5;

export interface VizGate {
  lastActive: number;
  frozen: boolean;
}

export function initVizGate(now: number): VizGate {
  return { lastActive: now, frozen: false };
}

// Pure reducer (unit-tested): at/above the threshold activity keeps the gate
// open; below it the gate freezes once the hold window has elapsed.
export function updateVizGate(gate: VizGate, activity: number, now: number): VizGate {
  if (activity >= VIZ_LOW_ACTIVITY) return { lastActive: now, frozen: false };
  if (now - gate.lastActive > VIZ_HOLD_MS) return { lastActive: gate.lastActive, frozen: true };
  return gate;
}

let frozen = false;
const listeners = new Set<(frozen: boolean) => void>();

export function setVizFrozen(next: boolean): void {
  if (next === frozen) return;
  frozen = next;
  for (const l of listeners) l(frozen);
}

export function isVizFrozen(): boolean {
  return frozen;
}

export function subscribeVizFrozen(cb: (frozen: boolean) => void): () => void {
  listeners.add(cb);
  cb(frozen);
  return () => {
    listeners.delete(cb);
  };
}

// DEV-only stand-in for the native activity envelope. Any UI edit calls
// `notifyVizActivity`; the value decays linearly to zero so the mock graph
// settles instead of animating forever.
let lastUserActivity = 0;

export function notifyVizActivity(now: number = performance.now()): void {
  lastUserActivity = now;
}

export function simulatedActivity(now: number): number {
  if (lastUserActivity === 0) return 0;
  const dt = (now - lastUserActivity) / 1000;
  if (dt <= 0) return 1;
  return Math.max(0, 1 - dt / SIM_DECAY_S);
}
