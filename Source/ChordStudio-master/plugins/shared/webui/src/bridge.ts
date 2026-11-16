import type { PluginState } from "./types";

interface JuceBackend {
  emitEvent(name: string, payload: unknown): void;
  addEventListener(name: string, cb: (payload: any) => void): number | void;
  removeEventListener(token: number): void;
}

declare global {
  interface Window {
    __JUCE__?: { backend?: JuceBackend };
  }
}

const backend = typeof window !== "undefined" ? window.__JUCE__?.backend : undefined;
let nextId = 0;
const pending = new Map<number, (value: unknown) => void>();

if (backend) {
  backend.addEventListener("__juce__complete", (event: any) => {
    const resolve = pending.get(event?.promiseId);
    if (resolve) {
      pending.delete(event.promiseId);
      resolve(event.result);
    }
  });
}

export function hasHost(): boolean {
  return Boolean(backend);
}

export function callNative<T = unknown>(name: string, ...args: unknown[]): Promise<T> {
  return new Promise((resolve) => {
    if (!backend) {
      resolve(null as T);
      return;
    }

    const resultId = nextId++;
    pending.set(resultId, resolve as (value: unknown) => void);
    backend.emitEvent("__juce__invoke", { name, params: args, resultId });
  });
}

export function onState(cb: (state: PluginState) => void): () => void {
  if (!backend) return () => {};

  const token = backend.addEventListener("stateUpdate", (payload: PluginState) => {
    if (payload?.params) cb(payload);
  });

  void callNative<PluginState>("getState").then((state) => {
    if (state?.params) cb(state);
  });

  return () => {
    if (token !== undefined) backend.removeEventListener(token as number);
  };
}

export function setParam(id: string, value: number): void {
  void callNative("setParam", id, value);
}

export function beginGesture(id: string): void {
  void callNative("gesture", id, "start");
}

export function endGesture(id: string): void {
  void callNative("gesture", id, "end");
}

export function command(name: string, ...args: unknown[]): Promise<unknown> {
  return callNative("command", name, ...args);
}
