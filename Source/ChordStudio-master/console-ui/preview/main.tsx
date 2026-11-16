import { StrictMode, useMemo, type ComponentType } from "react";
import { createRoot } from "react-dom/client";
import "@fontsource-variable/archivo/wdth.css";
import "@fontsource/share-tech-mono";
import "../src/console.css";
import { createMemoryStore } from "../src/store";
import { previewBinding, type PanelProps, type Schema } from "../src/panels/controls";
import { panels } from "../src/panels";
import { SamplerPreview } from "./samplerMock";
import type { SamplerMode } from "../src/panels/SamplerPanel";

// ?p=<panel id>&only=key1,key2  → preview a panel; `only` simulates a plugin
// that maps just those keys (everything else must disappear cleanly).
const q = new URLSearchParams(location.search);
const id = q.get("p") ?? "delay";
const only = q.get("only")?.split(",");
// ?live=1 → feed the panel a fixed host-shaped frame, to check how a display looks
// when it draws plugin data instead of its synthesised preview. PREVIEW MOCK only.
const live = q.get("live") === "1";
// ?set=key:norm,key:norm → start the preview with these normalised values (e.g. set=topology:1).
const setVals = Object.fromEntries((q.get("set") ?? "").split(",").filter(Boolean).map((kv) => { const [k, v] = kv.split(":"); return [k, Number(v)]; }));
const LIVE_FRAME = {
  spectrum: new Float32Array(84).map((_, i) => Math.max(0, 0.7 - i / 140)),
  left: [{ ms: 375, level: 1 }, { ms: 1125, level: 0.3 }, { ms: 1875, level: 0.09 }],
  right: [{ ms: 750, level: 0.55 }, { ms: 1500, level: 0.17 }],
  duck: 0.7,
  // Modulator: playheads, values and a decaying-hit level shape (mock).
  shaperPhase: [0.3, 0.55, 0.1, 0.7, 0.5, 0.8],
  shaperValue: [0.62, 0.9, 0.8, 0.1, 1, 0.8],
  shaperLevel: Array.from({ length: 6 * 64 }, (_, i) => 0.9 * Math.exp(-((i % 16) / 5))),
  shaperLevelBins: 64,
  // Master (mock): loudness, meters, band activity, vectorscope and tonal balance.
  lufs: { momentary: -9.2, shortTerm: -9.8, integrated: -10.4, lra: 5.6, inputShortTerm: -17.9 },
  truePeakDb: -1.02,
  meters: { gr: 3.2, outL: 0.8, outR: 0.78 },
  dynGr: [2.1, 1.2, 0.4, 0.8],
  deqGain: [0, 0, -3.1, 0],
  correlation: 0.62,
  scopeL: Array.from({ length: 256 }, (_, i) => 0.5 * Math.sin(i * 0.37) + 0.2 * Math.sin(i * 1.3)),
  scopeR: Array.from({ length: 256 }, (_, i) => 0.45 * Math.sin(i * 0.37 + 0.4) + 0.2 * Math.sin(i * 1.1)),
  tonal: Array.from({ length: 48 }, (_, i) => 6 - i * 0.35 + 2 * Math.sin(i * 0.4)),
  compareMatchDb: 7.5,
};
// ?refs=1 -> mock reference tracks for the Master panel (PREVIEW MOCK).
const MOCK_EXTRA = q.get("refs") === "1" ? { extra: {
  references: [
    { name: "Reference - Club Mix.wav", lufs: -8.1, lra: 4.2, truePeak: -0.6, tonal: Array.from({ length: 48 }, (_, i) => 8 - i * 0.4 + Math.sin(i * 0.3)) },
    { name: "Last master v3.wav", lufs: -10.9, lra: 6.1, truePeak: -1.0, tonal: Array.from({ length: 48 }, (_, i) => 5 - i * 0.3) },
  ],
  missingReferences: ["Old ref on USB drive.wav"],
  chainOrder: ["eq", "dyn", "deq", "exc", "img"],
}, setExtra: () => {} } : {};

function Preview({ Panel, schema, actions, overrides, preset, extra }: { Panel: ComponentType<PanelProps & Record<string, unknown>>; schema: Schema; actions: string[]; overrides?: Record<string, number>; preset: string; extra?: Record<string, unknown> }) {
  const { store, map } = useMemo(() => {
    const b = previewBinding(schema, { ...overrides, ...setVals });
    const map = only ? Object.fromEntries(Object.entries(b.map).filter(([k]) => only.includes(k))) : b.map;
    return { store: createMemoryStore(b.values, actions), map };
  }, [schema, overrides, actions]);
  const t0 = performance.now();
  const lvl = (o: number): [number, number] => { const t = (performance.now() - t0) / 1000; return [0.55 + 0.2 * Math.abs(Math.sin(t * 2 + o)), 0.5 + 0.2 * Math.abs(Math.sin(t * 2.3 + o))]; };
  const pageProp = { ...(q.get("page") ? { initialPage: q.get("page") } : {}), ...(q.get("module") ? { initialModule: q.get("module") } : {}), ...MOCK_EXTRA };
  return <Panel {...extra} {...pageProp} store={store} map={map} presetName={preset} getFrame={live ? () => LIVE_FRAME : undefined} meters={{ in: () => lvl(0), out: () => lvl(1), gr: () => 0.25 + 0.15 * Math.sin(performance.now() / 300) }} />;
}

const entry = panels[id];
createRoot(document.getElementById("root")!).render(
  <StrictMode>{id.startsWith("sampler") ? <SamplerPreview mode={(q.get("mode") ?? "chop") as SamplerMode} withInput={q.get("input") !== "0"} page={q.get("page") === "map" ? "map" : undefined} performMode={q.has("pm") ? Number(q.get("pm")) : undefined} /> : entry ? <Preview Panel={entry.Panel} schema={entry.schema} actions={entry.actions} overrides={entry.preview} preset={entry.presetName} extra={entry.props} /> : <p style={{ color: "#fff" }}>Unknown panel {id}</p>}</StrictMode>,
);
