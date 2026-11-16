import { useEffect, useLayoutEffect, useMemo, useRef, useState } from "react";
import type { PluginState, VizState } from "../types";
import type { PeakState } from "./useViz";
import { backend } from "../lib/bridge";
import { PANEL_H, PANEL_W, panels } from "../console-ui/panels";
import type { Gesture } from "../console-ui/Knob";
import { FILE_ACTIONS, createNativeStore, panelActionsFor, panelFrame, specsFor, type NativeSource } from "./nativePanel";

/** Mounts the Console B faceplate a plugin asked for (`state.panel`), bound to
 *  the native parameters through `state.panelMap`. Scales the fixed-size panel
 *  to whatever size the host window has. */
export function NativePanelHost({ state, peaks, viz, onChange, onPresetIndex, onLoadSample }: {
  state: PluginState;
  peaks: { current: PeakState };
  /** Latest host analysis; read once per display frame, never re-renders the panel. */
  viz?: VizState;
  onChange: (id: string, value: number) => void;
  onPresetIndex: (i: number) => void;
  /** Opens the host's file chooser (native `loadSample`). */
  onLoadSample?: () => void;
}) {
  const entry = panels[state.panel ?? ""];
  const handlers = useRef({ onChange, onPresetIndex, onLoadSample });
  handlers.current = { onChange, onPresetIndex, onLoadSample };
  const vizRef = useRef(viz);
  vizRef.current = viz;

  const source = useMemo<NativeSource>(() => ({
    byId: new Map(state.params.map((p) => [p.id, p])),
    actions: panelActionsFor(state),
    onChange: (id, v) => handlers.current.onChange(id, v),
    gesture: (id: string, phase: Gesture) => { if (backend.embedded) void backend.gesture(id, phase).catch(() => {}); },
    runAction: (name) => {
      // File actions reuse the host's existing chooser; everything else is a native panel action.
      if ((FILE_ACTIONS as readonly string[]).includes(name) && !(state.panelActions ?? []).includes(name)) { handlers.current.onLoadSample?.(); return; }
      if (backend.embedded) void backend.panelAction(name).catch(() => {});
    },
  }), [state]);

  // Created once; pointed at each new snapshot (stable identity, see createStateStore).
  const [store] = useState(() => { const s = createNativeStore(); s.update(source); return s; });
  useEffect(() => { store.update(source); }, [store, source]);

  const specs = useMemo(() => specsFor(state), [state]);
  const map = state.panelMap ?? {};

  const presets = state.presets ?? [];
  const idx = state.presetIndex ?? 0;
  const onPresetStep = presets.length > 1
    ? (dir: -1 | 1) => handlers.current.onPresetIndex((idx + dir + presets.length) % presets.length)
    : undefined;

  const meters = useMemo(() => ({
    in: (): [number, number] => [peaks.current.in, peaks.current.in],
    out: (): [number, number] => [peaks.current.outL, peaks.current.outR],
  }), [peaks]);
  // Live display data. Always returns a frame (zeros when idle) so no display
  // falls back to its synthesised preview inside the plugin.
  const getFrame = useMemo(() => () => panelFrame(vizRef.current), []);
  const noisePeaks = useMemo(() => () => vizRef.current?.samplePeaks, []);
  // Host-derived props only: the registry's preview `props` are demo data and must never reach a plugin.
  const hostProps = state.sampleName !== undefined ? { noiseSampleName: state.sampleName, noisePeaks } : {};
  // Non-parameter plugin data (Modulator curves) and the plugin's own undo
  // history. Only offered when a real host is attached: outside one the panel
  // keeps curves locally and shows no Undo/Redo it could not honour.
  const hostData = useMemo(() => backend.embedded ? {
    extra: state.extra,
    setExtra: (key: string, value: unknown) => { void backend.setExtra(key, value).catch(() => {}); },
    onUndo: () => { void backend.undo().catch(() => {}); },
    onRedo: () => { void backend.redo().catch(() => {}); },
  } : {}, [state.extra]);

  const host = useRef<HTMLDivElement>(null);
  const [scale, setScale] = useState(1);
  useLayoutEffect(() => {
    const el = host.current;
    if (!el) return;
    const fit = () => setScale(Math.min(el.clientWidth / PANEL_W, el.clientHeight / PANEL_H) || 1);
    fit();
    const ro = new ResizeObserver(fit);
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  if (!entry) return null;
  const Panel = entry.Panel;
  return (
    <div ref={host} style={{ width: "100%", height: "100%", overflow: "hidden", background: "#0b0b0d" }}>
      <div style={{ width: PANEL_W, height: PANEL_H, transform: `scale(${scale})`, transformOrigin: "top left" }}>
        <Panel store={store} map={map} specs={specs} presetName={presets[idx]?.name} onPresetStep={onPresetStep} meters={meters} getFrame={getFrame} {...hostProps} {...hostData} />
      </div>
    </div>
  );
}
