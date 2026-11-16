import { useCallback, useEffect, useRef, useState } from "react";
import type { ParamDef, PluginState } from "../types";
import { backend, subscribeParamsChanged } from "../lib/bridge";
import { notifyVizActivity } from "./vizActivity";
import {
  copyBank,
  emptyHistory,
  record,
  redo as redoHistory,
  switchBank,
  undo as undoHistory,
  type AB,
  type Banks,
  type History,
} from "./history";

export type BridgeStatus = "loading" | "ready" | "error";

// A drag (or any local edit burst) counts as "in progress" until the value
// stream goes quiet for this long. Pushes arriving inside the window must not
// clobber the param being dragged.
export const DRAG_QUIET_MS = 500;

// Merge rule for native `paramsChanged` pushes: adopt every incoming param
// except the ones currently being dragged, which keep their local value.
// Pure — unit-tested in paramsChanged.test.ts.
export function mergeParamsChanged(
  current: PluginState,
  incoming: PluginState,
  dragged: ReadonlySet<string>,
): PluginState {
  const kept = new Map(current.params.map((p) => [p.id, p]));
  const params = incoming.params.map((p) => {
    if (!dragged.has(p.id)) return p;
    return kept.get(p.id) ?? p;
  });
  return { ...incoming, params };
}

// True when two state snapshots carry the same plugin-visible payload. Used to
// detect a no-op `loadSample` (host does not support it yet).
export function sameState(a: PluginState, b: PluginState): boolean {
  if (a.sampleName !== b.sampleName) return false;
  if (a.params.length !== b.params.length) return false;
  for (let i = 0; i < a.params.length; i++) {
    if (a.params[i].id !== b.params[i].id) return false;
    if (a.params[i].value !== b.params[i].value) return false;
  }
  return true;
}

export function usePluginState() {
  const [state, setState] = useState<PluginState | null>(null);
  const [status, setStatus] = useState<BridgeStatus>("loading");
  const [error, setError] = useState<string | null>(null);
  const [selected, setSelected] = useState<string | null>(null);
  const [ab, setAb] = useState<AB>("A");
  const [unsaved, setUnsaved] = useState(false);
  const [devIndex, setDevIndex] = useState(0);
  const [mocks, setMocks] = useState<PluginState[]>([]);
  const [notice, setNotice] = useState<string | null>(null);
  // Embedded hosts own the real undo stacks; we only mirror whether an edit
  // has happened (undo) and whether the last action was an undo (redo) so the
  // toolbar buttons stay truthful.
  const [embeddedHistory, setEmbeddedHistory] = useState({ edits: 0, undos: 0 });

  const stateRef = useRef<PluginState | null>(null);
  stateRef.current = state;
  const history = useRef<History>(emptyHistory());
  const banks = useRef<Banks>({ A: null, B: null });
  // Params with a recent local edit (an in-progress drag). Native pushes for
  // these ids are ignored by the merge rule above.
  const draggingRef = useRef<Set<string>>(new Set());
  const dragTimers = useRef(new Map<string, number>());
  const noticeTimer = useRef<number | null>(null);

  useEffect(() => () => {
    for (const t of dragTimers.current.values()) window.clearTimeout(t);
    dragTimers.current.clear();
    draggingRef.current.clear();
    if (noticeTimer.current !== null) window.clearTimeout(noticeTimer.current);
  }, []);

  const touchDragging = useCallback((id: string) => {
    draggingRef.current.add(id);
    const prev = dragTimers.current.get(id);
    if (prev !== undefined) window.clearTimeout(prev);
    dragTimers.current.set(
      id,
      window.setTimeout(() => {
        draggingRef.current.delete(id);
        dragTimers.current.delete(id);
      }, DRAG_QUIET_MS),
    );
  }, []);

  const fail = useCallback((err: unknown) => {
    console.error("UI bridge failed", err);
    setError(err instanceof Error ? err.message : String(err));
    setStatus("error");
  }, []);

  const flashNotice = useCallback((text: string) => {
    setNotice(text);
    if (noticeTimer.current !== null) window.clearTimeout(noticeTimer.current);
    noticeTimer.current = window.setTimeout(() => {
      noticeTimer.current = null;
      setNotice(null);
    }, 2200);
  }, []);

  const load = useCallback((next: PluginState) => {
    setState(next);
    setSelected(next.params[0]?.group ?? null);
  }, []);

  useEffect(() => {
    if (!backend.embedded) return;
    let cancelled = false;
    backend.getState()
      .then((s) => {
        if (cancelled) return;
        load(s);
        setStatus("ready");
      })
      .catch((err) => {
        if (!cancelled) fail(err);
      });
    return () => { cancelled = true; };
  }, [load, fail]);

  useEffect(() => {
    if (backend.embedded) return;
    if (!import.meta.env.DEV) {
      fail(new Error("Running outside a host with DEV mocks disabled."));
      return;
    }
    let cancelled = false;
    void import("../mock")
      .then(({ MOCKS }) => {
        if (cancelled) return;
        setMocks(MOCKS);
        load(MOCKS[devIndex] ?? MOCKS[0]);
        history.current = emptyHistory();
        banks.current = { A: null, B: null };
        setStatus("ready");
      })
      .catch((err) => {
        if (!cancelled) fail(err);
      });
    return () => { cancelled = true; };
  }, [devIndex, load, fail]);

  // Native push path (Phase 3.5 completion): WebEditorBase emits a
  // `paramsChanged` browser event with a fresh PluginState on every APVTS
  // change (triggerAsyncUpdate + emitEventIfBrowserIsVisible). Guarded to the
  // embedded path only — in DEV (backend.embedded === false) this effect
  // returns early and behaviour is unchanged.
  useEffect(() => {
    if (!backend.embedded) return;
    return subscribeParamsChanged((next) => {
      if (!next || !Array.isArray(next.params)) return;
      setState((prev) => (prev ? mergeParamsChanged(prev, next, draggingRef.current) : next));
    });
  }, []);

  // Push a set of param values to the host in one batch. Failures are ignored
  // per-parameter so one dead id cannot abandon the rest (allSettled).
  const pushParams = useCallback((params: ParamDef[]) => {
    if (!backend.embedded) return;
    void Promise.allSettled(params.map((p) => backend.setParam(p.id, p.value)));
  }, []);

  const onChange = useCallback((id: string, value: number) => {
    const cur = stateRef.current;
    if (!cur) return;
    touchDragging(id);
    history.current = record(history.current, cur.params, performance.now());
    setUnsaved(true);
    notifyVizActivity();
    setState((prev) => prev
      ? { ...prev, params: prev.params.map((p) => (p.id === id ? { ...p, value } : p)) }
      : prev);
    if (backend.embedded) {
      setEmbeddedHistory((h) => ({ edits: h.edits + 1, undos: 0 }));
      void backend.setParam(id, value).catch(fail);
    }
  }, [fail, touchDragging]);

  const undo = useCallback(() => {
    if (backend.embedded) {
      backend.undo()
        .then((s) => {
          setState(s);
          setEmbeddedHistory((h) => ({ ...h, undos: h.undos + 1 }));
          notifyVizActivity();
        })
        .catch(fail);
      return;
    }
    const cur = stateRef.current;
    if (!cur) return;
    const res = undoHistory(history.current, cur.params);
    if (!res) return;
    history.current = res.history;
    setState((s) => (s ? { ...s, params: res.params } : s));
  }, [fail]);

  const redo = useCallback(() => {
    if (backend.embedded) {
      backend.redo()
        .then((s) => {
          setState(s);
          setEmbeddedHistory((h) => ({ ...h, undos: Math.max(0, h.undos - 1) }));
          notifyVizActivity();
        })
        .catch(fail);
      return;
    }
    const cur = stateRef.current;
    if (!cur) return;
    const res = redoHistory(history.current, cur.params);
    if (!res) return;
    history.current = res.history;
    setState((s) => (s ? { ...s, params: res.params } : s));
  }, [fail]);

  const switchAB = useCallback((next: AB) => {
    const cur = stateRef.current;
    if (!cur || next === ab) return;
    const res = switchBank(banks.current, ab, next, cur.params);
    banks.current = res.banks;
    setAb(next);
    const params = res.params;
    if (params) {
      setState((s) => (s ? { ...s, params } : s));
      pushParams(params);
    }
    if (backend.embedded) flashNotice(`Switched to bank ${next}`);
  }, [ab, pushParams, flashNotice]);

  const copyAB = useCallback(() => {
    const cur = stateRef.current;
    if (!cur) return;
    banks.current = copyBank(banks.current, ab, cur.params);
    pushParams(cur.params);
    if (backend.embedded) flashNotice(`Copied ${ab} → ${ab === "A" ? "B" : "A"}`);
  }, [ab, pushParams, flashNotice]);

  const setPresetIndex = useCallback((i: number) => {
    setState((s) => (s ? { ...s, presetIndex: i } : s));
    if (!backend.embedded) return;
    backend.setPreset(i)
      .then((s) => setState(s))
      .catch(fail);
  }, [fail]);

  const setDefault = useCallback((id: string) => {
    setState((s) => (s
      ? { ...s, params: s.params.map((p) => (p.id === id ? { ...p, default: p.value } : p)) }
      : s));
  }, []);

  const loadSample = useCallback(() => {
    if (!backend.embedded) return;
    backend.loadSample().then((s) => {
      const cur = stateRef.current;
      setState(s);
      if (cur && sameState(cur, s)) flashNotice("Sample loading is not yet supported");
    }).catch(fail);
  }, [fail, flashNotice]);

  const setChainOrder = useCallback((order: string[]) => {
    setState((s) => (s ? { ...s, chainOrder: order } : s));
    if (!backend.embedded) return;
    backend.setChainOrder(order)
      .then((s) => setState(s))
      .catch(fail);
  }, [fail]);

  return {
    state,
    status,
    error,
    notice,
    mocks,
    devIndex,
    setDevIndex,
    selected,
    setSelected,
    ab,
    unsaved,
    canUndo: backend.embedded ? embeddedHistory.edits > 0 : history.current.past.length > 0,
    canRedo: backend.embedded ? embeddedHistory.undos > 0 : history.current.future.length > 0,
    onChange,
    undo,
    redo,
    switchAB,
    copyAB,
    setPresetIndex,
    setDefault,
    loadSample,
    setChainOrder,
  };
}
