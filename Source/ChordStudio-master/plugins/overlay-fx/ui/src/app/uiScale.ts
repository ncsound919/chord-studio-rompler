import { useSyncExternalStore } from "react";

// Single source of truth for the UI scale factor. App owns this state and
// the toolbar scale control writes it via setUiScale; useCanvas reads the
// same value so canvas backing stores stay crisp at 125%/150%.
let scale = 1;
const listeners = new Set<() => void>();

export function getUiScale(): number {
  return scale;
}

export function setUiScale(next: number): void {
  if (next === scale) return;
  scale = next;
  for (const notify of Array.from(listeners)) notify();
}

function subscribe(fn: () => void): () => void {
  listeners.add(fn);
  return () => {
    listeners.delete(fn);
  };
}

export function useUiScale(): number {
  return useSyncExternalStore(subscribe, getUiScale, getUiScale);
}
