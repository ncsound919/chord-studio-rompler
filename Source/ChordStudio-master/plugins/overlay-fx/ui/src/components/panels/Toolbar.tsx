import type { PluginState, PresetInfo } from "../../types";
import type { AB } from "../../app/history";
import { Seg } from "../../console-ui";
import { spacing } from "../../system/tokens";
import { IconButton } from "../IconButton";

const SCALES = [0.75, 1, 1.25, 1.5];

export function Toolbar({
  state, presetList, presetIndex, onPresetIndex, onOpenBrowser,
  embedded, mocks, devIndex, onDevIndex, onLoadSample,
  ab, onSwitchAB, onCopyAB, canUndo, canRedo, onUndo, onRedo,
  scale, onScale, help, onHelp,
}: {
  state: PluginState;
  presetList: PresetInfo[];
  presetIndex: number;
  onPresetIndex: (i: number) => void;
  onOpenBrowser: () => void;
  embedded: boolean;
  mocks: PluginState[];
  devIndex: number;
  onDevIndex: (i: number) => void;
  onLoadSample: () => void;
  ab: AB;
  onSwitchAB: (s: AB) => void;
  onCopyAB: () => void;
  canUndo: boolean;
  canRedo: boolean;
  onUndo: () => void;
  onRedo: () => void;
  scale: number;
  onScale: (s: number) => void;
  help: boolean;
  onHelp: () => void;
}) {
  const preset = presetList[presetIndex];

  return (
    <header className="surface flex shrink-0 items-center gap-3 rounded-2xl px-3 py-1.5">
      <div className="flex items-baseline gap-2">
        <span className="text-sm font-semibold tracking-tight text-zinc-100">{state.title}</span>
        <span className="hidden text-chrome uppercase tracking-[0.18em] text-zinc-600 lg:inline">Overlay FX</span>
      </div>

      <div className="mx-auto flex items-center gap-2">
        <IconButton title="Previous preset" ariaLabel="Previous preset" disabled={!presetList.length}
          onClick={() => presetList.length && onPresetIndex(Math.max(0, presetIndex - 1))}>‹</IconButton>
        <button type="button" onClick={onOpenBrowser}
          style={{ minWidth: spacing.presetButtonMin }}
          className="h-9 rounded-lg bg-studio-800 px-3 text-left text-chrome text-zinc-100 ring-1 ring-white/10 hover:bg-studio-700">
          {preset?.name ?? "Init"}
          <span className="ml-2 text-chrome uppercase tracking-wide text-zinc-500">{preset?.category ?? ""}</span>
        </button>
        <IconButton title="Next preset" ariaLabel="Next preset" disabled={!presetList.length}
          onClick={() => presetList.length && onPresetIndex(Math.min(presetList.length - 1, presetIndex + 1))}>›</IconButton>
        {state.sampleName !== undefined ? (
          <IconButton
            onClick={onLoadSample}
            title={state.plugin === "reverb" ? "Load impulse response" : "Load user sample"}
          >
            {state.plugin === "reverb" ? "IR" : "Sample"}: {state.sampleName}
          </IconButton>
        ) : null}
      </div>

      <div className="flex items-center gap-2">
        {!embedded ? (
          <select value={devIndex} onChange={(e) => onDevIndex(Number(e.target.value))}
            aria-label="Dev mock plugin"
            className="h-9 rounded-lg bg-studio-800 px-2 text-chrome text-zinc-400 ring-1 ring-white/10 outline-none">
            {mocks.map((mk, i) => (<option key={mk.plugin} value={i}>{mk.title}</option>))}
          </select>
        ) : null}
        <Seg label="A/B bank" value={ab} onChange={(s) => onSwitchAB(s)} options={[{ id: "A", label: "A" }, { id: "B", label: "B" }]} style={{ width: 100 }} />
        <IconButton title={`Copy ${ab} → ${ab === "A" ? "B" : "A"}`} onClick={onCopyAB}>copy</IconButton>
        <IconButton title="Undo" onClick={onUndo} disabled={!canUndo}>
          <svg width="12" height="12" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinecap="round" strokeLinejoin="round">
            <path d="M3 8h7a3 3 0 0 1 0 6H6" /><path d="M6 5 3 8l3 3" />
          </svg>
        </IconButton>
        <IconButton title="Redo" onClick={onRedo} disabled={!canRedo}>
          <svg width="12" height="12" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinecap="round" strokeLinejoin="round">
            <path d="M13 8H6a3 3 0 0 0 0 6h4" /><path d="M10 5l3 3-3 3" />
          </svg>
        </IconButton>
        <Seg label="UI scale, percent" value={String(scale)} onChange={(s) => onScale(Number(s))}
          options={SCALES.map((s) => ({ id: String(s), label: `${Math.round(s * 100)}` }))} style={{ width: 200 }} />
        <IconButton title="Tutorial" active={help} onClick={onHelp}>?</IconButton>
      </div>
    </header>
  );
}
