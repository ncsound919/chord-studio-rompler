import { useEffect, useMemo, useState, type ReactNode } from "react";
import { Key, Lcd, Led, Module } from "../console-ui/Surface";
import { Slider } from "../console-ui/Slider";
import { Grid, Readout, Row } from "../console-ui/panels/controls";
import { color, system } from "../console-ui/tokens";
import type { ChainSlot, ChainState, PitchState, PluginCatalog, SlotScope } from "../types";
import { PitchKnobs } from "./MixView";

/**
 * Console-kit rebuild of the Chain workspace. It merges the legacy
 * `ChainPanel` (channel/master/submix insert chains, routing, submix levels,
 * project actions) and `PluginBrowser` (catalogue, scan progress) into one
 * presentational component. No bridge calls: every action is a callback, so
 * the host keeps owning state exactly as it did for the two legacy panels.
 */
export interface ChainViewProps {
  chain: ChainState | null;
  selectedTrack: number;
  onShow: (scope: SlotScope, track: number, index: number) => void;
  onBypass: (scope: SlotScope, track: number, index: number, bypass: boolean) => void;
  onRemove: (scope: SlotScope, track: number, index: number) => void;
  onMove: (scope: SlotScope, track: number, from: number, to: number) => void;
  onBrowse: (scope: SlotScope, target: number) => void;
  onRouting: (track: number, sourceChannel: number, sourceBus: number, outputBus: number) => void;
  onSubmixLevel: (submix: number, gain: number, pan: number) => void;
  onSave: () => void;
  onLoad: () => void;
  onImportMpc: () => void;
  /** Save/Open are refused by the host while an export is running. */
  exporting?: boolean;
  /** Unsaved edits since the last save or open. */
  dirty?: boolean;

  catalog: PluginCatalog | null;
  scanning: boolean;
  scanLabel: string;
  scanProgress: number;
  onSelect: (pluginId: string) => void;
  onScan: () => void;
  /** Non-null while the plugin browser is open; carries its scope and target. */
  browserTarget: { scope: SlotScope; target: number } | null;
  onClose: () => void;
  instrumentPitch?: PitchState;
  onInstrumentPitch?: (track: number, patch: Partial<PitchState>) => void;
}

function scopeLabel(scope: SlotScope, target: number): string {
  if (scope === "master") return "Master insert";
  if (scope === "instrument") return `Channel ${target + 1} · instrument`;
  if (scope === "submix") return `Submix ${target + 1} · insert`;
  return `Channel ${target + 1} · insert`;
}

/** Labelled kit-styled select used by the routing block. */
function Field({ label, value, onChange, children }: {
  label: string;
  value: number;
  onChange: (value: number) => void;
  children: ReactNode;
}) {
  return (
    <label style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 8 }}>
      <span className="cs-sub">{label}</span>
      <select
        className="cs-lcd"
        aria-label={label}
        value={value}
        onChange={(e) => onChange(Number(e.target.value))}
        style={{ height: 26, padding: "0 6px", fontSize: 11, maxWidth: 170 }}
      >
        {children}
      </select>
    </label>
  );
}

function SlotRow({
  slot,
  scope,
  track,
  index,
  count,
  onShow,
  onBypass,
  onRemove,
  onMove,
}: {
  slot: ChainSlot;
  scope: SlotScope;
  track: number;
  index: number;
  count: number;
  onShow: ChainViewProps["onShow"];
  onBypass: ChainViewProps["onBypass"];
  onRemove: ChainViewProps["onRemove"];
  onMove: ChainViewProps["onMove"];
}) {
  const reorderable = scope !== "instrument";
  const small = {} as const;
  return (
    <Row gap={6} align="center" justify="flex-start">
      <Led state={slot.bypass ? "off" : "on"} />
      <span
        title={slot.name}
        className="cs-readout"
        style={{ flexGrow: 1, minWidth: 0, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap", fontSize: 11 }}
      >
        {slot.name}
      </span>
      {typeof slot.latency === "number" && slot.latency > 0 ? (
        <Readout size={11} style={{ opacity: 0.7 }}>{slot.latency}smp</Readout>
      ) : null}
      <Key label="Show plugin interface" onClick={() => onShow(scope, track, index)} style={small}>UI</Key>
      <Key
        label={slot.bypass ? "Enable insert" : "Bypass insert"}
        onClick={() => onBypass(scope, track, index, !slot.bypass)}
        style={small}
      >
        Byp
      </Key>
      {reorderable ? (
        <>
          <Key label="Move insert up" disabled={index === 0} onClick={() => onMove(scope, track, index, index - 1)} style={small}>↑</Key>
          <Key label="Move insert down" disabled={index >= count - 1} onClick={() => onMove(scope, track, index, index + 1)} style={small}>↓</Key>
        </>
      ) : null}
      <Key label="Remove insert" onClick={() => onRemove(scope, track, index)} style={{ ...small, color: color.danger }}>×</Key>
    </Row>
  );
}

export function ChainView({
  chain,
  selectedTrack,
  onShow,
  onBypass,
  onRemove,
  onMove,
  onBrowse,
  onRouting,
  onSubmixLevel,
  onSave,
  onLoad,
  onImportMpc,
  exporting = false,
  dirty = false,
  catalog,
  scanning,
  scanLabel,
  scanProgress,
  onSelect,
  onScan,
  browserTarget,
  onClose,
  instrumentPitch,
  onInstrumentPitch,
}: ChainViewProps) {
  const trackChain = chain?.tracks.find((t) => t.index === selectedTrack);
  const master = chain?.master ?? [];
  const submixes = chain?.submixes ?? [];
  const channelCount = chain?.tracks.length ?? 16;

  const source = trackChain?.sourceChannel ?? -1;
  const sourceBus = trackChain?.sourceBus ?? 0;
  const output = trackChain?.outputBus ?? -1;

  // Browser-local filter state. Reset when a different slot opens the browser
  // so a stale query never hides the list the user just asked for.
  const [query, setQuery] = useState("");
  const [instrumentsOnly, setInstrumentsOnly] = useState(browserTarget?.scope === "instrument");
  useEffect(() => {
    setQuery("");
    setInstrumentsOnly(browserTarget?.scope === "instrument");
  }, [browserTarget?.scope, browserTarget?.target]);

  const plugins = useMemo(() => catalog?.plugins ?? [], [catalog]);
  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    return plugins
      .filter((p) => (instrumentsOnly ? p.isInstrument : true))
      .filter((p) => (q ? `${p.name} ${p.vendor} ${p.category}`.toLowerCase().includes(q) : true))
      .sort((a, b) => a.vendor.localeCompare(b.vendor) || a.name.localeCompare(b.name));
  }, [plugins, query, instrumentsOnly]);

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
      <div style={{ display: "flex", alignItems: "center", gap: 8, flexWrap: "wrap" }}>
        <span className="cs-sub" style={{ marginRight: "auto" }}>Channels &amp; routing</span>
        <Key onClick={() => onBrowse("instrument", selectedTrack)}>Set instrument</Key>
        <Key onClick={() => onBrowse("insert", selectedTrack)}>Add insert</Key>
        <span title={exporting ? "Wait for the export to finish" : dirty ? "Save (unsaved changes)" : "Save"} style={{ display: "inline-flex" }}>
          <Key onClick={onSave} disabled={exporting}>{dirty ? "Save*" : "Save"}</Key>
        </span>
        <Key onClick={onLoad} disabled={exporting}>Open</Key>
        <span title="Import drum programs and sample folders from an MPC .xpj project" style={{ display: "inline-flex" }}>
          <Key onClick={onImportMpc}>Import .xpj</Key>
        </span>
      </div>

      <Grid cols={3} gap={12} style={{ alignItems: "start" }}>
        <Module title={`Channel ${selectedTrack + 1}`} chip={system.dynamics}>
          <div style={{ display: "flex", flexDirection: "column", gap: 6, padding: 12 }}>
            {trackChain?.instrument ? (
              <SlotRow
                slot={trackChain.instrument}
                scope="instrument"
                track={selectedTrack}
                index={0}
                count={1}
                onShow={onShow}
                onBypass={onBypass}
                onRemove={onRemove}
                onMove={onMove}
              />
            ) : (
              <span className="cs-readout" style={{ fontSize: 11, opacity: 0.7 }}>
                No instrument (synth or a multi-out return).
              </span>
            )}

            {onInstrumentPitch && instrumentPitch ? (
              <PitchKnobs
                title={`Instrument Pitch · ${trackChain?.instrument?.name ?? ""}`}
                value={instrumentPitch}
                onChange={(p) => onInstrumentPitch(selectedTrack, p)}
              />
            ) : null}

            {(trackChain?.inserts ?? []).map((slot, i) => (
              <SlotRow
                key={`${slot.identifier ?? slot.name}-${i}`}
                slot={slot}
                scope="insert"
                track={selectedTrack}
                index={i}
                count={trackChain?.inserts.length ?? 0}
                onShow={onShow}
                onBypass={onBypass}
                onRemove={onRemove}
                onMove={onMove}
              />
            ))}

            <div style={{ display: "flex", flexDirection: "column", gap: 6, marginTop: 4, padding: 8, borderRadius: 8, background: "rgba(0,0,0,.25)" }}>
              <Field label="Source" value={source} onChange={(v) => onRouting(selectedTrack, v, sourceBus, output)}>
                <option value={-1}>Own instrument / synth</option>
                {Array.from({ length: channelCount }, (_, c) => (
                  <option key={c} value={c}>Ch {c + 1} out</option>
                ))}
              </Field>
              {source >= 0 ? (
                <Field label="Source bus" value={sourceBus} onChange={(v) => onRouting(selectedTrack, source, v, output)}>
                  {Array.from({ length: 16 }, (_, b) => (
                    <option key={b} value={b}>Out {b * 2 + 1}/{b * 2 + 2}</option>
                  ))}
                </Field>
              ) : null}
              <Field label="Output" value={output} onChange={(v) => onRouting(selectedTrack, source, sourceBus, v)}>
                <option value={-1}>Master</option>
                {submixes.map((sm) => (
                  <option key={sm.index} value={sm.index}>Submix {sm.index + 1}</option>
                ))}
              </Field>
            </div>
          </div>
        </Module>

        <Module title="Master" chip={system.out}>
          <div style={{ display: "flex", flexDirection: "column", gap: 6, padding: 12 }}>
            {master.length === 0 ? (
              <span className="cs-readout" style={{ fontSize: 11, opacity: 0.7 }}>No master inserts.</span>
            ) : (
              master.map((slot, i) => (
                <SlotRow
                  key={`${slot.identifier ?? slot.name}-${i}`}
                  slot={slot}
                  scope="master"
                  track={0}
                  index={i}
                  count={master.length}
                  onShow={onShow}
                  onBypass={onBypass}
                  onRemove={onRemove}
                  onMove={onMove}
                />
              ))
            )}
            <Key onClick={() => onBrowse("master", 0)} style={{ alignSelf: "flex-start" }}>Add master insert</Key>
          </div>
        </Module>

        <Module title="Submixes" chip={system.colour}>
          <div style={{ padding: 12 }}>
            {submixes.length === 0 ? (
              <span className="cs-readout" style={{ fontSize: 11, opacity: 0.7 }}>No submixes.</span>
            ) : (
              <Grid cols={2} gap={8}>
                {submixes.map((sm) => (
                  <div key={sm.index} style={{ display: "flex", flexDirection: "column", gap: 6, padding: 8, borderRadius: 8, background: "rgba(0,0,0,.25)" }}>
                    <Row gap={6} align="center" justify="space-between">
                      <Readout size={11}>SUB {sm.index + 1}</Readout>
                      <Key onClick={() => onBrowse("submix", sm.index)} >+ FX</Key>
                    </Row>
                    {sm.inserts.length === 0 ? (
                      <span className="cs-sub">empty</span>
                    ) : (
                      sm.inserts.map((slot, i) => (
                        <SlotRow
                          key={`${slot.identifier ?? slot.name}-${i}`}
                          slot={slot}
                          scope="submix"
                          track={sm.index}
                          index={i}
                          count={sm.inserts.length}
                          onShow={onShow}
                          onBypass={onBypass}
                          onRemove={onRemove}
                          onMove={onMove}
                        />
                      ))
                    )}
                    <Slider
                      label={`Sub ${sm.index + 1} gain`}
                      value={sm.gain / 1.5}
                      defaultValue={1 / 1.5}
                      onChange={(v) => onSubmixLevel(sm.index, v * 1.5, sm.pan)}
                      spec={{ min: 0, max: 1.5, decimals: 2 }}
                      width={160}
                    />
                    {typeof sm.pan === "number" ? (
                      <Slider
                        label={`Sub ${sm.index + 1} pan`}
                        value={sm.pan}
                        defaultValue={0.5}
                        onChange={(v) => onSubmixLevel(sm.index, sm.gain, v)}
                        spec={{ min: -1, max: 1, unit: "pan" }}
                        bipolar
                        width={160}
                      />
                    ) : null}
                  </div>
                ))}
              </Grid>
            )}
          </div>
        </Module>
      </Grid>

      {browserTarget ? (
        <div
          style={{
            position: "fixed",
            inset: 0,
            zIndex: 40,
            display: "flex",
            alignItems: "center",
            justifyContent: "center",
            padding: 16,
            background: "rgba(0,0,0,.7)",
          }}
        >
          <div onClick={onClose} aria-hidden="true" style={{ position: "absolute", inset: 0 }} />
          <div
            style={{
              position: "relative",
              display: "flex",
              flexDirection: "column",
              width: "100%",
              maxWidth: 720,
              maxHeight: "85vh",
              overflow: "hidden",
              borderRadius: 14,
              background: "var(--cs-panel)",
              border: "1px solid rgba(255,255,255,.1)",
            }}
          >
            <header style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 12, padding: "12px 16px", borderBottom: "1px solid rgba(255,255,255,.06)" }}>
              <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
                <span className="cs-mt">Plugin browser</span>
                <span className="cs-sub">{scopeLabel(browserTarget.scope, browserTarget.target)}</span>
              </div>
              <Row gap={8} align="center" justify="flex-end">
                <Key onClick={onScan} disabled={scanning} label="Scan VST3">{scanning ? "Scanning..." : "Scan VST3"}</Key>
                <Key onClick={onClose}>Close</Key>
              </Row>
            </header>

            <div style={{ padding: "8px 16px", borderBottom: "1px solid rgba(255,255,255,.06)" }}>
              <Lcd style={{ height: 30, width: "100%", fontSize: 12 }}>
                {Math.round(scanProgress * 100)}%{scanLabel ? ` · ${scanLabel}` : scanning ? " · Scanning..." : ""}
              </Lcd>
            </div>

            <div style={{ display: "flex", alignItems: "center", gap: 12, padding: "8px 16px", borderBottom: "1px solid rgba(255,255,255,.06)" }}>
              <input
                value={query}
                onChange={(e) => setQuery(e.target.value)}
                placeholder="Search name, vendor, category..."
                aria-label="Search plugins"
                className="cs-lcd"
                style={{ flex: 1, height: 30, fontSize: 12, padding: "0 8px", outline: "none" }}
              />
              <label style={{ display: "flex", alignItems: "center", gap: 6, fontSize: 11, color: "var(--cs-muted)" }}>
                <input
                  type="checkbox"
                  aria-label="Instruments only"
                  checked={instrumentsOnly}
                  onChange={(e) => setInstrumentsOnly(e.target.checked)}
                />
                Instruments only
              </label>
            </div>

            <div style={{ flex: 1, minHeight: 0, overflowY: "auto", padding: 8 }}>
              {catalog === null ? (
                <span className="cs-readout" style={{ fontSize: 12, padding: 8, display: "block" }}>Reading the plugin catalogue...</span>
              ) : plugins.length === 0 ? (
                <div style={{ display: "flex", flexDirection: "column", alignItems: "center", gap: 8, padding: 24 }}>
                  <span className="cs-readout" style={{ fontSize: 12 }}>No plugins indexed yet.</span>
                  <span className="cs-sub">Scan your VST3 folder (default C:\Program Files\Common Files\VST3).</span>
                  <Key onClick={onScan} disabled={scanning}>{scanning ? "Scanning..." : "Scan VST3"}</Key>
                </div>
              ) : filtered.length === 0 ? (
                <span className="cs-readout" style={{ fontSize: 12, padding: 8, display: "block" }}>No matches.</span>
              ) : (
                filtered.map((p) => (
                  <Key
                    key={p.id}
                    label={`Select ${p.name}`}
                    onClick={() => onSelect(p.id)}
                    style={{ display: "flex", alignItems: "center", justifyContent: "space-between", width: "100%", minHeight: 34, marginBottom: 4, textTransform: "none", letterSpacing: 0 }}
                  >
                    <span style={{ display: "flex", flexDirection: "column", alignItems: "flex-start", gap: 1, minWidth: 0 }}>
                      <span style={{ fontSize: 12, color: "#ece9e2" }}>{p.name}</span>
                      {p.vendor ? <span className="cs-sub">{p.vendor}</span> : null}
                    </span>
                    <span className="cs-sub">{p.isInstrument ? "instrument" : "effect"}</span>
                  </Key>
                ))
              )}
            </div>
          </div>
        </div>
      ) : null}
    </div>
  );
}
