import type {
  GenChord,
  GenreParams,
  LlmStatus,
  OptionCatalog,
  RandomizeLocks,
  SequenceSummary,
  Settings,
} from "../types";
import { Key, Lcd, Module } from "../console-ui/Surface";
import { Scope } from "../console-ui/Scope";
import { keysRenderer } from "../console-ui/renderers";
import { Grid, Readout, Row } from "../console-ui/panels/controls";
import { system } from "../console-ui/tokens";
import { midiToName } from "../lib/utils";
import { FacetDiagram } from "./FacetDiagram";
import { ComposeControls } from "./ComposeControls";

/**
 * Phase 1 Compose increment: the Compose workspace rebuilt from Console
 * primitives. It replaces the ControlBar + PromptBar + FacetDiagram + ChordGrid
 * + DetailPanel stack behind the same prop contract, so App can swap in one
 * node and no native call or engine behaviour changes.
 *
 * Presentational only: every action is a callback prop. The legacy onChange
 * patches, lock ids, audition pairing and empty-state copy are carried over
 * verbatim; the ChordGrid and DetailPanel callbacks share the single `onPlay`
 * prop (index addressed, as the grid and the legacy handlePlay both expect).
 */

export interface ComposeViewProps {
  // ControlBar
  options: OptionCatalog;
  settings: Settings;
  onChange: (patch: Partial<Settings>) => void;
  locks: RandomizeLocks;
  onToggleLock: (key: keyof RandomizeLocks) => void;
  onRandomize: () => void;
  onOpenRandomize: () => void;
  onChangeGenre: (params: GenreParams) => void;
  onOpenBlend: () => void;
  onOpenRecipes: () => void;

  // PromptBar
  llm?: LlmStatus;
  prompt: string;
  busy: boolean;
  onPromptChange: (value: string) => void;
  onSubmit: () => void;

  // ChordGrid
  chords: GenChord[];
  selectedIndex: number;
  flashIndex?: number | null;
  onSelect: (index: number) => void;
  /** Audition a chord by pad index (the grid emits the pad; DetailPanel uses the selection). */
  onPlay: (index: number) => void;

  // DetailPanel
  chord: GenChord | undefined;
  trackLabel: string;
  sequence: SequenceSummary;
  onPluginUI: () => void;

  /** When false the generator controls are omitted (App renders them globally). */
  showControls?: boolean;
}

const PAD_COUNT = 16;

/** LLM state summary, mirroring PromptBar's statusFor. */
function llmStatus(llm: LlmStatus | undefined, busy: boolean): { color: string; label: string } | null {
  if (!llm) return null;
  if (!llm.configured)
    return {
      color: system.dynamics,
      label: llm.error ? `Local model unavailable - ${llm.error}` : "Local model unavailable",
    };
  if (busy || llm.busy) return { color: system.env, label: "Interpreting..." };
  if (llm.running) return { color: system.env, label: "MiniCPM ready" };
  return { color: system.filter, label: "Model idle - starts on first request" };
}

export function ComposeView({
  options,
  settings,
  onChange,
  locks,
  onToggleLock,
  onRandomize,
  onOpenRandomize,
  onChangeGenre,
  onOpenBlend,
  onOpenRecipes,
  llm,
  prompt,
  busy,
  onPromptChange,
  onSubmit,
  chords,
  selectedIndex,
  flashIndex,
  onSelect,
  onPlay,
  chord,
  trackLabel,
  sequence,
  onPluginUI,
  showControls = true,
}: ComposeViewProps) {
  const status = llmStatus(llm, busy);
  const submitDisabled = busy || !prompt.trim() || (llm ? !llm.configured : false);

  return (
    // `flex: 1 0 auto` (not `1 1 auto`) so the view can grow past the pane and
    // the pane scrolls. With `1 1` the row was squashed to the pane's height and
    // the Inspector -- and with it the Plugin UI / Play buttons -- was clipped
    // with `overflow:hidden` and no way to reach it.
    <div style={{ display: "flex", flex: "1 0 auto", minHeight: 0, flexDirection: "column", gap: 12, overflow: "visible" }}>
      {/* Prompt */}
      <Lcd style={{ minHeight: 46, gap: 10 }}>
        {status ? (
          <span
            className="cs-readout"
            title={llm?.error || status.label}
            style={{ color: status.color, fontSize: 11, whiteSpace: "nowrap", flexShrink: 0 }}
          >
            ● {status.label}
          </span>
        ) : null}
        <form
          onSubmit={(event) => {
            event.preventDefault();
            if (!submitDisabled) onSubmit();
          }}
          style={{ display: "flex", flex: 1, minWidth: 0, alignItems: "center", gap: 8 }}
        >
          <input
            type="text"
            aria-label="Describe the music you want"
            value={prompt}
            placeholder="Describe it: 'melancholy F# minor soul ballad, 72 bpm'"
            onChange={(event) => onPromptChange(event.target.value)}
            onKeyDown={(event) => {
              if (event.key === "Enter") {
                event.preventDefault();
                if (!submitDisabled) onSubmit();
              }
            }}
            style={{
              flex: 1,
              minWidth: 0,
              height: 30,
              padding: "0 10px",
              fontSize: 13,
              color: "inherit",
              background: "transparent",
              border: "1px solid rgba(255,174,58,.28)",
              borderRadius: 4,
              outline: "none",
            }}
          />
          <Key onClick={onSubmit} disabled={submitDisabled} >
            {busy ? "Working..." : "Interpret"}
          </Key>
        </form>
        {llm?.model ? (
          <span className="cs-readout" style={{ color: system.source, fontSize: 11, whiteSpace: "nowrap", flexShrink: 0 }}>
            {llm.model}
          </span>
        ) : null}
      </Lcd>

      {/* Generator controls. App renders ComposeControls globally, so the
          compose tab passes showControls={false} to avoid duplicating it. */}
      {showControls ? (
        <ComposeControls
          options={options}
          settings={settings}
          onChange={onChange}
          locks={locks}
          onToggleLock={onToggleLock}
          onRandomize={onRandomize}
          onOpenRandomize={onOpenRandomize}
          onChangeGenre={onChangeGenre}
          onOpenBlend={onOpenBlend}
          onOpenRecipes={onOpenRecipes}
        />
      ) : null}

      {/* Facet pipeline */}
      <Module title="Facets" chip={system.filter}>
        <div style={{ padding: 12 }}>
          <FacetDiagram options={options} settings={settings} />
        </div>
      </Module>

      {/* Grid + inspector */}
      <div style={{ display: "flex", flex: 1, minHeight: 0, gap: 12, overflow: "hidden" }}>
        <Module title="Progression" chip={system.filter} style={{ flex: 1, minWidth: 0 }}>
          <div style={{ flex: 1, minHeight: 0, padding: 12, overflow: "auto" }}>
            {chords.length === 0 ? (
              <Lcd style={{ minHeight: 120, justifyContent: "center", textAlign: "center", fontSize: 13 }}>
                No progression yet. Press Generate, or describe the music in the prompt bar.
              </Lcd>
            ) : (
              <Grid cols={4} gap={8}>
                {Array.from({ length: PAD_COUNT }, (_, i) => {
                  const padChord = chords[i % chords.length];
                  return (
                    <Key
                      key={i}
                      pressed={i === selectedIndex}
                      onClick={() => {
                        onSelect(i);
                        onPlay(i);
                      }}
                      label={`${padChord.bar}.${padChord.beat} ${padChord.roman} ${padChord.symbol} ${padChord.sectionName}`}
                      style={{ minHeight: 74,
                        padding: 8,
                        display: "flex",
                        flexDirection: "column",
                        alignItems: "flex-start",
                        justifyContent: "space-between",
                        gap: 4,
                        textTransform: "none",
                        letterSpacing: 0,
                        ...(i === flashIndex
                          ? { transform: "scale(1.02)", boxShadow: "0 0 0 2px var(--cs-value), 0 0 26px rgba(255,138,0,.7)" }
                          : null) }}
                    >
                      <span style={{ display: "flex", width: "100%", justifyContent: "space-between", gap: 6 }}>
                        <Readout size={11}>{padChord.bar}.{padChord.beat}</Readout>
                        <span className="cs-sub">{padChord.roman}</span>
                      </span>
                      <span style={{ fontSize: 18, fontWeight: 800, color: i === selectedIndex ? "#ffcf8a" : "#ece9e2" }}>
                        {padChord.symbol}
                      </span>
                      <span
                        className="cs-sub"
                        style={{ maxWidth: "100%", overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}
                      >
                        {padChord.sectionName}
                      </span>
                    </Key>
                  );
                })}
              </Grid>
            )}
          </div>
        </Module>

        <Detail
          chord={chord}
          selectedIndex={selectedIndex}
          trackLabel={trackLabel}
          sequence={sequence}
          onPlay={onPlay}
          onPluginUI={onPluginUI}
        />
      </div>
    </div>
  );
}

function Detail({
  chord,
  selectedIndex,
  trackLabel,
  sequence,
  onPlay,
  onPluginUI,
}: {
  chord: GenChord | undefined;
  selectedIndex: number;
  trackLabel: string;
  sequence: SequenceSummary;
  onPlay: (index: number) => void;
  onPluginUI: () => void;
}) {
  const chordNotesMidi = chord?.voicing ?? [];
  const root = chord?.bassMidi;

  return (
    <Module
      title="Inspector"
      chip={system.out}
      style={{ width: 320, flexShrink: 0 }}
      headerExtra={
        <div style={{ display: "flex", gap: 8 }}>
          <Key onClick={onPluginUI} label="Plugin UI" >
            Plugin UI
          </Key>
          <Key
            onClick={() => onPlay(selectedIndex)}
            label="Play selected chord"
            
          >
            Play
          </Key>
        </div>
      }
    >
      {chord ? (
        <div style={{ display: "flex", flexDirection: "column", gap: 12, padding: 12, overflowY: "auto" }}>
          <div>
            <span className="cs-sub">
              {chord.roman} &middot; {chord.roleLabel}
            </span>
            <div style={{ fontSize: 26, fontWeight: 800, color: "#ece9e2" }}>{chord.symbol}</div>
            <span className="cs-sub">
              {chord.sectionName} &middot; bar {chord.bar} &middot; beat {chord.beat}
            </span>
          </div>

          <div>
            <span className="cs-sub">Voicing</span>
            <Row gap={6} justify="flex-start" align="center" style={{ marginTop: 6, flexWrap: "wrap" }}>
              {chord.voicing.map((note) => (
                <span
                  key={note}
                  className="cs-readout"
                  style={{ fontSize: 11, padding: "3px 6px", border: "1px solid rgba(255,174,58,.25)", borderRadius: 4 }}
                >
                  {midiToName(note)}
                </span>
              ))}
            </Row>
          </div>

          <Scope
            renderer={keysRenderer}
            params={{ notes: chordNotesMidi, root }}
            width={280}
            height={90}
            label={`${chord.symbol} voicing keyboard`}
          />

          <Row gap={12} justify="flex-start" align="center" style={{ flexWrap: "wrap" }}>
            <Readout size={11}>Bass {midiToName(chord.bassMidi)}</Readout>
            <Readout size={11}>Target {trackLabel}</Readout>
            <Readout size={11}>Events {sequence.eventCount}</Readout>
            <Readout size={11}>Bars {sequence.totalBars}</Readout>
          </Row>
        </div>
      ) : (
        <div className="cs-sub" style={{ padding: 12 }}>
          Select a chord.
        </div>
      )}
    </Module>
  );
}
