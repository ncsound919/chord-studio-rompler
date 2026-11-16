// JUCE 8 WebBrowserComponent native-integration binding (same as ChordStudio).

type CompletePayload = { promiseId: number; result: unknown };

interface JuceBackend {
  addEventListener: (eventId: string, cb: (data: unknown) => void) => void;
  emitEvent: (eventId: string, data: unknown) => void;
}

interface JuceGlobal {
  backend: JuceBackend;
  initialisationData?: Record<string, unknown>;
}

declare global {
  interface Window {
    __JUCE__?: JuceGlobal;
  }
}

export function isEmbedded(): boolean {
  return typeof window !== "undefined" && !!window.__JUCE__?.backend;
}

let lastPromiseId = 0;
const pending = new Map<number, (value: unknown) => void>();
let completionBound = false;

function bindCompletionHandler(): void {
  if (completionBound || !window.__JUCE__) return;
  completionBound = true;
  window.__JUCE__.backend.addEventListener("__juce__complete", (data) => {
    const payload = data as CompletePayload;
    const resolve = pending.get(payload.promiseId);
    if (resolve) {
      pending.delete(payload.promiseId);
      resolve(payload.result);
    }
  });
}

export function getNativeFunction(
  name: string,
): (...args: unknown[]) => Promise<unknown> {
  bindCompletionHandler();
  return (...args: unknown[]) => {
    const backend = window.__JUCE__?.backend;
    if (!backend) return Promise.reject(new Error("Not running inside JUCE"));

    const promiseId = lastPromiseId++;
    const result = new Promise<unknown>((resolve) => {
      pending.set(promiseId, resolve);
    });

    backend.emitEvent("__juce__invoke", {
      name,
      params: args,
      resultId: promiseId,
    });

    return result;
  };
}

// Browser-event subscription for native pushes (e.g. the `paramsChanged`
// event emitted by WebEditorBase::handleAsyncUpdate on every APVTS change).
// JUCE exposes no unsubscribe for backend listeners, so the cleanup is a
// no-op; the subscription lives as long as the embedded page.
export function addJuceEventListener(
  eventId: string,
  cb: (data: unknown) => void,
): () => void {
  const backend = window.__JUCE__?.backend;
  if (!backend) return () => {};
  backend.addEventListener(eventId, cb);
  return () => {};
}
