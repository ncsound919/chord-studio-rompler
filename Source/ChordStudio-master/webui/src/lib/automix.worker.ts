// Runs the automix engine off the UI thread (see buildInWorker in automix.ts).
import { buildHostSession, type HostCapture, type HostSessionOptions } from "../../../packages/automix/src/index.ts";

self.onmessage = (e: MessageEvent<{ capture: HostCapture; opts: HostSessionOptions }>) => {
  try {
    const s = buildHostSession(e.data.capture, e.data.opts);
    self.postMessage({ ok: true, built: { session: s.session, sessionJson: s.sessionJson, bindings: s.bindings, notes: s.notes } });
  } catch (err) {
    self.postMessage({ ok: false, error: err instanceof Error ? err.message : String(err) });
  }
};
