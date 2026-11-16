import type { CSSProperties, ReactNode } from "react";
import type { MidiMap, PitchState, RoleControl, RoleInfo, Settings, TrackDuck, TrackInfo } from "../types";
import { Group, Key, Lcd, Module, Seg } from "../console-ui/Surface";
import { Knob } from "../console-ui/Knob";
import { Slider } from "../console-ui/Slider";
import { Grid, Readout, Row } from "../console-ui/panels/controls";
import { system } from "../console-ui/tokens";
import { toNorm, toValue, type ParamSpec } from "../console-ui/param";

export const TRANSPOSE_SPEC: ParamSpec = { min: -48, max: 48, decimals: 0, unit: "st" };
export const PITCH_SPEC: ParamSpec = { min: -100, max: 100, decimals: 0, unit: "¢" };
export const HZ_SPEC: ParamSpec = { min: 415, max: 466, decimals: 1, unit: "Hz" };

/**
 * Console-kit replacement for the legacy Mix workspace: `TrackStrip` plus
 * `MpdPanel`, presented as two modules ("Mix" and "MPD226"). This component is
 * purely presentational — it owns no bridge calls and mirrors the legacy prop
 * surface (same callback names and signatures), so the orchestrator can swap it
 * in behind a feature flag without touching `App.tsx`.
 */
export interface MixViewProps {
  // TrackStripProps
  tracks: TrackInfo[];
  roles: RoleInfo[];
  selectedTrack: number;
  onSelect: (index: number) => void;
  onLoad: () => void;
  onShowUI: () => void;
  onClear: () => void;
  onParam: (index: number, id: string, value: number) => void;
  /** Mute/solo; omitted hides the buttons (older hosts). */
  onMix?: (
    index: number,
    patch: { mute?: boolean; solo?: boolean; gain?: number; pan?: number; duck?: Partial<TrackDuck> },
  ) => void;
  masterLevel?: number;
  onMasterLevel?: (gain: number) => void;
  globalPitch?: PitchState;
  onGlobalPitch?: (patch: Partial<PitchState>) => void;
  onTrackPitch?: (track: number, patch: Partial<PitchState>) => void;
  onInstrumentPitch?: (track: number, patch: Partial<PitchState>) => void;
  /** The Automix group; omitted (no host attached) hides it. */
  automix?: ReactNode;

  // MpdPanelProps
  midiMap: MidiMap | null;
  settings: Settings;
  /** Write generator settings back to the host (mirrors legacy `ControlBar`). */
  onChange?: (patch: Partial<Settings>) => void;
  knobBank: number;
  onSelectKnobBank: (bank: number) => void;
  padMode: number;
  noteRepeat: boolean;
  fullLevel: boolean;
  sixteenLevel: boolean;
  noteRepeatDivision: number;
  /** 16 Levels parameter (1..6); omitted hides the selector. */
  sixteenLevelsMode?: number;
  onSetSixteenLevelsMode?: (mode: number) => void;
  onSetPadMode: (mode: number) => void;
  onSetNoteRepeatDivision: (division: number) => void;
  onLearn: (target: string) => void;
  onCancelLearn: () => void;
  onResetMap: (preset: "defaults" | "clear") => void;
  onSetInputEnabled: (identifier: string, enabled: boolean) => void;
  onSetMapPatch: (patch: Partial<MidiMap>) => void;
  onSetMidiOutput: (identifier: string) => void;
  onSetLedFeedback: (enabled: boolean) => void;
}

const MASTER_SPEC: ParamSpec = { min: 0, max: 1.5 };

// Knob specs for the MPD226 knob banks. The kit maps a normalised 0..1 control
// position through these to a real value (and back with `toNorm`).
const COMPLEXITY_SPEC: ParamSpec = { min: 1, max: 3, decimals: 0 };
const TEMPO_SPEC: ParamSpec = { min: 50, max: 180, unit: "bpm", decimals: 0 };
const SECTIONS_SPEC: ParamSpec = { min: 0, max: 12, decimals: 0 };
const BARS_SPEC: ParamSpec = { min: 0, max: 16, decimals: 0 };
const GROOVE_SPEC: ParamSpec = { min: 0, max: 1, decimals: 2 };
const SWING_SPEC: ParamSpec = { min: 0, max: 0.5, decimals: 2 };

const FUNCTIONS = [
  "Note Repeat",
  "Full Level",
  "16 Levels",
  "Pad Mute",
  "Erase",
  "Pad Mode",
];

const DUCK_DEPTH_SPEC = { unit: "dB", min: 0, max: 24, decimals: 1 } as const satisfies ParamSpec;
const DUCK_THRESH_SPEC = { unit: "dB", min: -90, max: 0, decimals: 1 } as const satisfies ParamSpec;
const DUCK_ATTACK_SPEC = { unit: "ms", min: 0.1, max: 200, decimals: 1 } as const satisfies ParamSpec;
const DUCK_RELEASE_SPEC = { unit: "ms", min: 5, max: 2000, decimals: 0 } as const satisfies ParamSpec;

const DUCK_SOURCES = [
  { id: "off", label: "Off" },
  { id: "drum", label: "Drum" },
  { id: "track", label: "Track" },
] as const;
type DuckSource = (typeof DUCK_SOURCES)[number]["id"];

// Sidechain ducking for one track. Hidden when the host publishes no duck
// state (older hosts); the key is a drum-machine channel or a mixer track,
// both shown 1-based like everywhere else in the UI.
function DuckGroup({
  track,
  onMix,
}: {
  track: TrackInfo;
  onMix: (
    index: number,
    patch: { mute?: boolean; solo?: boolean; gain?: number; pan?: number; duck?: Partial<TrackDuck> },
  ) => void;
}) {
  const duck = track.duck;
  if (!duck) return null;

  const source: DuckSource = duck.keyTrack >= 0 ? "track" : duck.keyDrumChannel >= 0 ? "drum" : "off";
  const keyMax = source === "drum" ? 23 : 15;
  const keyNum = source === "drum" ? duck.keyDrumChannel : duck.keyTrack;
  const send = (patch: Partial<TrackDuck>) => onMix(track.index, { duck: { ...duck, ...patch } });
  const r2 = (v: number) => Math.round(v * 100) / 100;

  return (
    <Group title="Duck" chip={system.dynamics}>
      <Row gap={8} align="center" justify="space-between">
        <Seg
          label={`Duck key source for ${track.roleName}`}
          options={DUCK_SOURCES}
          value={source}
          onChange={(id) => {
            if (id === "off") send({ keyDrumChannel: -1, keyTrack: -1 });
            else if (id === "drum") send({ keyDrumChannel: keyNum >= 0 && source === "drum" ? keyNum : 0, keyTrack: -1 });
            else send({ keyTrack: keyNum >= 0 && source === "track" ? keyNum : 0, keyDrumChannel: -1 });
          }}
        />
      </Row>
      {source !== "off" && (
        <>
          <Row gap={8} align="center" justify="space-between">
            <Key
              label={`Previous ${source} key channel`}
              onClick={() => send(source === "drum" ? { keyDrumChannel: Math.max(0, keyNum - 1) } : { keyTrack: Math.max(0, keyNum - 1) })}
              style={{ padding: 0 }}
            >
              −
            </Key>
            <Lcd style={{ flexGrow: 1, justifyContent: "center", minHeight: 24, fontSize: 11 }}>
              {source === "drum" ? `Drum ${keyNum + 1}` : `Track ${keyNum + 1}`}
            </Lcd>
            <Key
              label={`Next ${source} key channel`}
              onClick={() => send(source === "drum" ? { keyDrumChannel: Math.min(keyMax, keyNum + 1) } : { keyTrack: Math.min(keyMax, keyNum + 1) })}
              style={{ padding: 0 }}
            >
              +
            </Key>
          </Row>
          <Row gap={8} align="flex-end" justify="space-around">
            <Knob label="Depth" size="m" showValue spec={DUCK_DEPTH_SPEC}
              value={toNorm(duck.depthDb, DUCK_DEPTH_SPEC)} defaultValue={toNorm(0, DUCK_DEPTH_SPEC)}
              onChange={(v) => send({ depthDb: r2(toValue(v, DUCK_DEPTH_SPEC)) })} />
            <Knob label="Thr" size="m" showValue spec={DUCK_THRESH_SPEC}
              value={toNorm(duck.thresholdDb, DUCK_THRESH_SPEC)} defaultValue={toNorm(-30, DUCK_THRESH_SPEC)}
              onChange={(v) => send({ thresholdDb: r2(toValue(v, DUCK_THRESH_SPEC)) })} />
          </Row>
          <Row gap={8} align="flex-end" justify="space-around">
            <Knob label="Atk" size="m" showValue spec={DUCK_ATTACK_SPEC}
              value={toNorm(duck.attackMs, DUCK_ATTACK_SPEC)} defaultValue={toNorm(5, DUCK_ATTACK_SPEC)}
              onChange={(v) => send({ attackMs: r2(toValue(v, DUCK_ATTACK_SPEC)) })} />
            <Knob label="Rel" size="m" showValue spec={DUCK_RELEASE_SPEC}
              value={toNorm(duck.releaseMs, DUCK_RELEASE_SPEC)} defaultValue={toNorm(100, DUCK_RELEASE_SPEC)}
              onChange={(v) => send({ releaseMs: r2(toValue(v, DUCK_RELEASE_SPEC)) })} />
          </Row>
        </>
      )}
    </Group>
  );
}

const DIVISIONS: { value: number; label: string }[] = [
  { value: 0, label: "1/4" },
  { value: 1, label: "1/8" },
  { value: 2, label: "1/16" },
  { value: 3, label: "1/32" },
  { value: 4, label: "1/8T" },
  { value: 5, label: "1/16T" },
  { value: 6, label: "1/32T" },
];

// MPC 16 Levels parameters, in the host's order (1-based).
const SIXTEEN_LEVELS: { value: number; label: string }[] = [
  { value: 1, label: "Velocity" },
  { value: 2, label: "Tune" },
  { value: 3, label: "Filter" },
  { value: 4, label: "Layer" },
  { value: 5, label: "Attack" },
  { value: 6, label: "Decay" },
];

const DIVISION_OPTIONS: { id: string; label: string }[] = DIVISIONS.map((d) => ({
  id: String(d.value),
  label: d.label,
}));

type BankId = "transport" | "groove" | "voicing";
const BANK_OPTIONS: { id: BankId; label: string }[] = [
  { id: "transport", label: "Transport" },
  { id: "groove", label: "Groove" },
  { id: "voicing", label: "Voicing" },
];

type PadId = "chords" | "drums";
const PAD_OPTIONS: { id: PadId; label: string }[] = [
  { id: "chords", label: "Chords" },
  { id: "drums", label: "Drums" },
];

interface MapDef {
  target: string;
  label: string;
  caption: string;
}

interface KnobDef {
  target: string;
  label: string;
  caption: string;
  spec: ParamSpec;
  /** Real (un-normalised) value from `settings`. */
  value: number;
  /** Real double-click target (the kit takes it normalised). */
  defaultValue: number;
  /** Round back to a whole number (Complexity, Tempo, Sections). */
  integer?: boolean;
  /** Snap back to a multiple of `step` (Bars/section is 4). */
  step?: number;
  /** Build the settings patch for a committed real value. */
  patch: (value: number) => Partial<Settings>;
}

const muted: CSSProperties = { color: "#8f8c85" };

const cell: CSSProperties = {
  display: "flex",
  flexDirection: "column",
  gap: 6,
  minWidth: 0,
  padding: 8,
  borderRadius: 8,
  background: "rgba(0,0,0,.3)",
  boxShadow: "inset 0 0 0 1px rgba(255,255,255,.05)",
};

const captionText: CSSProperties = {
  fontSize: 11,
  overflow: "hidden",
  textOverflow: "ellipsis",
  whiteSpace: "nowrap",
  ...muted,
};

function RoleControlRow({
  control,
  onChange,
}: {
  control: RoleControl;
  onChange: (value: number) => void;
}) {
  if (control.type === "select") {
    return (
      <label style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 8 }}>
        <span style={{ fontSize: 11, letterSpacing: ".08em", textTransform: "uppercase", ...muted }}>
          {control.label}
        </span>
        <select
          aria-label={control.label}
          value={control.value}
          onChange={(e) => onChange(Number(e.target.value))}
          className="cs-lcd"
          style={{ height: 24, fontSize: 11, padding: "0 6px" }}
        >
          {control.options?.map((o) => (
            <option key={o.value} value={o.value}>
              {o.label}
            </option>
          ))}
        </select>
      </label>
    );
  }

  const min = control.min ?? 0;
  const max = control.max ?? 1;
  const step = control.step && control.step > 0 ? control.step : 0;
  const spec: ParamSpec = { min, max };
  return (
    <Slider
      label={control.label}
      value={toNorm(control.value, spec)}
      defaultValue={toNorm(min, spec)}
      onChange={(norm) => {
        // The kit Slider has no step, so snap here to keep detented role
        // parameters on the engine's lattice (legacy range inputs did this).
        const raw = toValue(norm, spec);
        onChange(step ? Math.round(raw / step) * step : raw);
      }}
      spec={spec}
      width={164}
    />
  );
}

const GAIN_SPEC = { unit: "dB", min: -60, max: 20 * Math.log10(1.5), decimals: 1 } as const satisfies ParamSpec;
const PAN_SPEC = { unit: "pan", min: -100, max: 100 } as const satisfies ParamSpec;

export function PitchKnobs({
  title,
  value,
  onChange,
}: {
  title: string;
  value: PitchState;
  onChange: (patch: Partial<PitchState>) => void;
}) {
  return (
    <Group title={title} chip={system.dynamics}>
      <Row gap={8} align="flex-end" justify="space-around">
        <Knob label="Transpose" size="m" showValue bipolar spec={TRANSPOSE_SPEC}
          value={toNorm(value.transpose, TRANSPOSE_SPEC)} defaultValue={toNorm(0, TRANSPOSE_SPEC)}
          onChange={(v) => onChange({ transpose: Math.round(toValue(v, TRANSPOSE_SPEC)) })} />
        <Knob label="Pitch" size="m" showValue bipolar spec={PITCH_SPEC}
          value={toNorm(value.pitchCents, PITCH_SPEC)} defaultValue={toNorm(0, PITCH_SPEC)}
          onChange={(v) => onChange({ pitchCents: Math.round(toValue(v, PITCH_SPEC)) })} />
        <Knob label="Hz" size="m" showValue editable spec={HZ_SPEC}
          value={toNorm(value.tuningHz, HZ_SPEC)} defaultValue={toNorm(440, HZ_SPEC)}
          onChange={(v) => onChange({ tuningHz: Math.round(toValue(v, HZ_SPEC) * 10) / 10 })} />
      </Row>
    </Group>
  );
}

function TrackCard({
  track,
  role,
  selected,
  onSelect,
  onMix,
  onParam,
}: {
  track: TrackInfo;
  role: RoleInfo | undefined;
  selected: boolean;
  onSelect: (index: number) => void;
  onMix?: (
    index: number,
    patch: { mute?: boolean; solo?: boolean; gain?: number; pan?: number; duck?: Partial<TrackDuck> },
  ) => void;
  onParam: (index: number, id: string, value: number) => void;
}) {
  // Track level in dB over the engine's 0..1.5 linear range (bottom = off).
  const gainDb = track.gain > 0 ? 20 * Math.log10(track.gain) : GAIN_SPEC.min;
  return (
    <div
      role="group"
      aria-label={`Track ${track.index + 1}: ${track.roleName}`}
      style={{
        display: "flex",
        flexDirection: "column",
        gap: 6,
        width: 232,
        flexShrink: 0,
        padding: 8,
        borderRadius: 10,
        background: "#1c1c1f",
        boxShadow: selected
          ? "inset 0 0 0 1px #ff8a00"
          : "inset 0 0 0 1px rgba(255,255,255,.06)",
      }}
    >
      <Row gap={8} align="center" justify="space-between">
        <Key
          pressed={selected}
          onClick={() => onSelect(track.index)}
          label={track.roleName}
          style={{ flexGrow: 1, overflow: "hidden", textOverflow: "ellipsis" }}
        >
          {track.roleName}
        </Key>
        <Row gap={8} align="center" justify="flex-end">
          {onMix ? (
            <>
              <Key
                pressed={track.mute ?? false}
                onClick={() => onMix(track.index, { mute: !(track.mute ?? false) })}
                label={`Mute ${track.roleName}`}
                style={{ padding: 0 }}
              >
                M
              </Key>
              <Key
                pressed={track.solo ?? false}
                onClick={() => onMix(track.index, { solo: !(track.solo ?? false) })}
                label={`Solo ${track.roleName}`}
                style={{ padding: 0 }}
              >
                S
              </Key>
            </>
          ) : null}
        </Row>
      </Row>

      {onMix ? (
        <Row gap={8} align="flex-end" justify="space-around">
          <Knob label="Fader" size="l" showValue spec={GAIN_SPEC}
            value={toNorm(Math.max(GAIN_SPEC.min, gainDb), GAIN_SPEC)} defaultValue={toNorm(0, GAIN_SPEC)}
            onChange={(v) => {
              const db = toValue(v, GAIN_SPEC);
              onMix(track.index, { gain: db <= GAIN_SPEC.min + 0.05 ? 0 : Math.pow(10, db / 20) });
            }} />
          <Knob label="Pan" size="m" showValue bipolar spec={PAN_SPEC}
            value={track.pan} defaultValue={0.5}
            onChange={(v) => onMix(track.index, { pan: v })} />
        </Row>
      ) : null}

      <span
        title={track.blurb}
        style={{ fontSize: 11, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap", ...muted }}
      >
        {track.blurb}
      </span>
      <Lcd style={{ minHeight: 24, fontSize: 11 }}>{track.plugin || "empty"}</Lcd>

      {onMix && track.duck ? <DuckGroup track={track} onMix={onMix} /> : null}

      <div style={{ display: "flex", flexDirection: "column", gap: 8 }}>
        {role?.controls.map((c) => (
          <RoleControlRow
            key={c.id}
            control={c}
            onChange={(v) => onParam(track.index, c.id, v)}
          />
        ))}
      </div>
    </div>
  );
}

/** MIDI-learn mapping cell: bound CC (or nothing) plus the Learn action. */
function MappingCell({
  def,
  cc,
  learning,
  onLearn,
}: {
  def: MapDef;
  cc: number | undefined;
  learning: boolean;
  onLearn: (target: string) => void;
}) {
  return (
    <div style={cell}>
      <Row gap={6} align="baseline" justify="space-between">
        <span style={{ fontSize: 11, fontWeight: 600, color: "#ece9e2" }}>{def.label}</span>
        <Readout size={11} style={muted}>
          CC {cc ?? "-"}
        </Readout>
      </Row>
      <span style={captionText}>{def.caption}</span>
      <Key
        disabled={learning}
        onClick={() => onLearn(def.target)}
        label={`Learn ${def.label}`}
        
      >
        Learn
      </Key>
    </div>
  );
}

/**
 * Fader cell. There is no bridge wiring track gain to the on-screen fader, so
 * this is an honest, read-only level readout (not a control, not a meter).
 */
function FaderCell({
  index,
  track,
  cc,
  learning,
  onLearn,
}: {
  index: number;
  track: TrackInfo | undefined;
  cc: number | undefined;
  learning: boolean;
  onLearn: (target: string) => void;
}) {
  const gain = track?.gain ?? 0;
  const db = gain > 0 ? `${(20 * Math.log10(gain)).toFixed(1)} dB` : "-inf";
  return (
    <div style={cell}>
      <Row gap={6} align="baseline" justify="space-between">
        <span style={{ fontSize: 11, fontWeight: 600, color: "#ece9e2" }}>{`F${index + 1}`}</span>
        <Readout size={11} style={muted}>
          CC {cc ?? "-"}
        </Readout>
      </Row>
      <Lcd style={{ minHeight: 22, fontSize: 11 }}>{track?.roleName ?? `Track ${index + 1}`}</Lcd>
      <Readout size={12}>{db}</Readout>
      <span style={captionText}>status · track level (read-only)</span>
      <Key
        disabled={learning}
        onClick={() => onLearn(`fader${index}`)}
        label={`Learn F${index + 1}`}
        
      >
        Learn
      </Key>
    </div>
  );
}

/** Real knob cell: kit `Knob` bound to `settings`, CC readout and Learn. */
function KnobCell({
  def,
  cc,
  learning,
  onLearn,
  onChange,
}: {
  def: KnobDef;
  cc: number | undefined;
  learning: boolean;
  onLearn: (target: string) => void;
  onChange?: (norm: number) => void;
}) {
  const readOnly = onChange === undefined;
  return (
    <div style={cell}>
      <Row gap={6} align="baseline" justify="space-between">
        <span style={{ fontSize: 11, fontWeight: 600, color: "#ece9e2" }}>{def.label}</span>
        <Readout size={11} style={muted}>
          CC {cc ?? "-"}
        </Readout>
      </Row>
      <Row gap={8} align="center" justify="space-between">
        <Knob
          label={def.caption}
          value={toNorm(def.value, def.spec)}
          defaultValue={toNorm(def.defaultValue, def.spec)}
          spec={def.spec}
          size="l"
          showValue
          off={readOnly}
          onChange={onChange}
        />
        <Key
          disabled={learning}
          onClick={() => onLearn(def.target)}
          label={`Learn ${def.label}`}
          
        >
          Learn
        </Key>
      </Row>
    </div>
  );
}

export function MixView({
  tracks,
  roles,
  selectedTrack,
  onSelect,
  onLoad,
  onShowUI,
  onClear,
  onParam,
  onMix,
  masterLevel,
  onMasterLevel,
  globalPitch: globalPitchProp,
  onGlobalPitch,
  onTrackPitch,
  onInstrumentPitch,
  automix,
  midiMap,
  settings,
  onChange,
  knobBank,
  onSelectKnobBank,
  padMode,
  noteRepeat,
  fullLevel,
  sixteenLevel,
  noteRepeatDivision,
  sixteenLevelsMode,
  onSetSixteenLevelsMode,
  onSetPadMode,
  onSetNoteRepeatDivision,
  onLearn,
  onCancelLearn,
  onResetMap,
  onSetInputEnabled,
  onSetMapPatch,
  onSetMidiOutput,
  onSetLedFeedback,
}: MixViewProps) {
  const selected = tracks[selectedTrack];
  const level = masterLevel ?? 0.75;
  const masterDb = level > 0 ? `${(20 * Math.log10(level)).toFixed(1)} dB` : "-inf";
  const globalPitch: PitchState = globalPitchProp ?? { transpose: 0, pitchCents: 0, tuningHz: 440 };

  const learning = midiMap?.learning ?? false;
  const groove = settings.groove ?? { density: 0.5, sustain: 0.5, strum: 0, swing: -1, humanize: 0.5 };
  const voicing = settings.voicingWeights ?? {};
  const bank = ((knobBank % BANK_OPTIONS.length) + BANK_OPTIONS.length) % BANK_OPTIONS.length;

  const devices = midiMap?.devices ?? [];
  const recent = midiMap?.monitor?.recent ?? [];
  const outputs = midiMap?.outputs ?? [];

  const knobBanks: KnobDef[][] = [
    [
      {
        target: "knob0",
        label: "K1",
        caption: "Complexity",
        spec: COMPLEXITY_SPEC,
        value: settings.complexity,
        defaultValue: 2,
        integer: true,
        patch: (v) => ({ complexity: v }),
      },
      {
        target: "knob1",
        label: "K2",
        caption: "Tempo",
        spec: TEMPO_SPEC,
        value: settings.tempo,
        defaultValue: 120,
        integer: true,
        patch: (v) => ({ tempo: v }),
      },
      {
        target: "knob2",
        label: "K3",
        caption: "Sections",
        spec: SECTIONS_SPEC,
        value: settings.sections,
        defaultValue: 4,
        integer: true,
        patch: (v) => ({ sections: v }),
      },
      {
        target: "knob3",
        label: "K4",
        caption: "Bars/section",
        spec: BARS_SPEC,
        value: settings.barsPerSection,
        defaultValue: 4,
        step: 4,
        patch: (v) => ({ barsPerSection: v }),
      },
    ],
    [
      {
        target: "knob0",
        label: "K1",
        caption: "Density",
        spec: GROOVE_SPEC,
        value: groove.density,
        defaultValue: 0.5,
        patch: (v) => ({ groove: { ...groove, density: v } }),
      },
      {
        target: "knob1",
        label: "K2",
        caption: "Sustain",
        spec: GROOVE_SPEC,
        value: groove.sustain,
        defaultValue: 0.5,
        patch: (v) => ({ groove: { ...groove, sustain: v } }),
      },
      {
        target: "knob2",
        label: "K3",
        caption: "Strum",
        spec: GROOVE_SPEC,
        value: groove.strum,
        defaultValue: 0,
        patch: (v) => ({ groove: { ...groove, strum: v } }),
      },
      {
        target: "knob3",
        label: "K4",
        caption: groove.swing < 0 ? "Swing (auto)" : "Swing",
        spec: SWING_SPEC,
        value: groove.swing < 0 ? 0 : groove.swing,
        defaultValue: 0,
        patch: (v) => ({ groove: { ...groove, swing: v } }),
      },
    ],
    [
      {
        target: "knob0",
        label: "K1",
        caption: "Close",
        spec: GROOVE_SPEC,
        value: voicing.close ?? 0,
        defaultValue: 0,
        patch: (v) => ({ voicingWeights: { ...voicing, close: v } }),
      },
      {
        target: "knob1",
        label: "K2",
        caption: "Drop 2",
        spec: GROOVE_SPEC,
        value: voicing.drop2 ?? 0,
        defaultValue: 0,
        patch: (v) => ({ voicingWeights: { ...voicing, drop2: v } }),
      },
      {
        target: "knob2",
        label: "K3",
        caption: "Drop 3",
        spec: GROOVE_SPEC,
        value: voicing.drop3 ?? 0,
        defaultValue: 0,
        patch: (v) => ({ voicingWeights: { ...voicing, drop3: v } }),
      },
      {
        target: "knob3",
        label: "K4",
        caption: "Rootless",
        spec: GROOVE_SPEC,
        value: voicing.rootless ?? 0,
        defaultValue: 0,
        patch: (v) => ({ voicingWeights: { ...voicing, rootless: v } }),
      },
    ],
  ];

  const knobs = knobBanks[bank];
  const faderIndices = [0, 1, 2, 3];

  const switches: MapDef[] = [
    { target: "switch0", label: "S1", caption: "Generate" },
    { target: "switch1", label: "S2", caption: "Fader bank" },
    { target: "switch2", label: "S3", caption: "Next knob bank" },
    { target: "switch3", label: "S4", caption: "Panic" },
  ];

  const transport: MapDef[] = [
    { target: "transport0", label: "▶", caption: "Play / Generate" },
    { target: "transport1", label: "■", caption: "Stop / Panic" },
    { target: "transport2", label: "●", caption: "Record / MIDI" },
  ];

  const commitKnob = (def: KnobDef, norm: number) => {
    if (!onChange) return;
    let next = toValue(norm, def.spec);
    if (def.integer) next = Math.round(next);
    if (def.step) next = Math.round(next / def.step) * def.step;
    onChange(def.patch(next));
  };

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
      <Module title="Mix" chip={system.dynamics}>
        <Group
          title="Selected"
          chip={system.dynamics}
          extra={
            <Row gap={8} align="center">
              <Key onClick={onLoad} label="Load VST3">
                Load VST3
              </Key>
              <Key onClick={onShowUI} disabled={!selected?.loaded} label="Show UI">
                Show UI
              </Key>
              <Key onClick={onClear} disabled={!selected?.loaded} label="Clear">
                Clear
              </Key>
            </Row>
          }
        >
          <Row gap={10} align="center" justify="flex-start">
            <div style={{ display: "flex", flexDirection: "column", gap: 4, minWidth: 0 }}>
              <Readout size={15} style={{ letterSpacing: ".1em" }}>
                {selected ? `TRACK ${selectedTrack + 1} · ${selected.roleName}` : "NO TRACK"}
              </Readout>
              <Lcd style={{ minHeight: 26, minWidth: 170, fontSize: 11 }}>
                {selected?.plugin || "empty"}
              </Lcd>
            </div>

            {onMasterLevel ? (
              <div style={{ display: "flex", alignItems: "center", gap: 10, marginLeft: "auto" }}>
                <Slider
                  label="Master"
                  value={toNorm(level, MASTER_SPEC)}
                  defaultValue={toNorm(0.75, MASTER_SPEC)}
                  onChange={(norm) => onMasterLevel(toValue(norm, MASTER_SPEC))}
                  spec={MASTER_SPEC}
                  width={170}
                />
                <Readout size={12}>{masterDb}</Readout>
              </div>
            ) : null}
          </Row>
          {onGlobalPitch ? (
            <PitchKnobs title="Global Pitch" value={globalPitch} onChange={onGlobalPitch} />
          ) : null}
          {onTrackPitch && selected ? (
            <PitchKnobs
              title={`Track Pitch · ${selected.roleName}`}
              value={{ transpose: selected.transpose ?? 0, pitchCents: selected.pitchCents ?? 0, tuningHz: selected.tuningHz ?? 440 }}
              onChange={(p) => onTrackPitch(selected.index, p)}
            />
          ) : null}
          {onInstrumentPitch && selected?.instrument ? (
            <PitchKnobs
              title={`Instrument · ${selected.instrument.name}`}
              value={{ transpose: selected.instrument.transpose ?? 0, pitchCents: selected.instrument.pitchCents ?? 0, tuningHz: selected.instrument.tuningHz ?? 440 }}
              onChange={(p) => onInstrumentPitch(selected.index, p)}
            />
          ) : null}
        </Group>

        <Group title="Tracks" chip={system.dynamics}>
          <Row gap={8} justify="flex-start" align="stretch" style={{ overflowX: "auto", paddingBottom: 6 }}>
            {tracks.map((track) => (
              <TrackCard
                key={track.index}
                track={track}
                role={roles.find((r) => r.index === track.index)}
                selected={track.index === selectedTrack}
                onSelect={onSelect}
                onMix={onMix}
                onParam={onParam}
              />
            ))}
          </Row>
        </Group>

        {automix}
      </Module>

      <Module title="MPD226" chip={system.mod}>
        <Row gap={10} align="center" justify="space-between">
          <Readout size={12} style={{ letterSpacing: ".16em" }}>
            AKAI MPD226
          </Readout>
          <Lcd style={{ minHeight: 24, fontSize: 11, flexGrow: 1 }}>
            pad bank A → chords · B/C/D → pages · ch {midiMap?.channel ? midiMap.channel : "omni"}
          </Lcd>
          {learning ? (
            <Key onClick={onCancelLearn} label="Cancel learn">
              Move a control now… (cancel)
            </Key>
          ) : null}
        </Row>

        <Group
          title="MIDI input"
          chip={system.mod}
          extra={
            <Row gap={8} align="center">
              <Key onClick={() => onResetMap("defaults")} label="Reset map">
                Reset map
              </Key>
              <Key onClick={() => onResetMap("clear")} label="Clear map">
                Clear
              </Key>
            </Row>
          }
        >
          <Row gap={6} align="center" style={{ flexWrap: "wrap" }}>
            {devices.length === 0 ? (
              <span style={{ fontSize: 11, ...muted }}>No MIDI inputs detected.</span>
            ) : (
              devices.map((d) => (
                <Key
                  key={d.identifier}
                  pressed={d.enabled}
                  onClick={() => onSetInputEnabled(d.identifier, !d.enabled)}
                  label={`${d.enabled ? "Disable" : "Enable"} ${d.name}`}
                  
                >
                  {d.enabled ? "●" : "○"} {d.name}
                </Key>
              ))
            )}
          </Row>

          <div style={{ margin: "6px 0", maxHeight: 64, overflow: "hidden" }}>
            {recent.length === 0 ? (
              <span style={{ fontSize: 11, ...muted }}>Move a pad, knob or fader to see MIDI here.</span>
            ) : (
              recent.slice(0, 5).map((m) => (
                <Row key={`${m.t}-${m.text}`} gap={8} align="center" justify="space-between">
                  <span style={{ fontSize: 11, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap", color: m.mapped ? "#ffae3a" : "#8f8c85" }}>
                    {m.text}
                  </span>
                  <Readout size={11} style={muted}>
                    {m.mapped ? "mapped" : "unmapped"}
                  </Readout>
                </Row>
              ))
            )}
          </div>

          <Row gap={12} align="center" style={{ flexWrap: "wrap" }}>
            <label style={{ display: "flex", alignItems: "center", gap: 4, fontSize: 11, ...muted }}>
              Channel
              <select
                aria-label="MIDI channel"
                value={midiMap?.channel ?? 0}
                onChange={(e) => onSetMapPatch({ channel: Number(e.target.value) })}
                className="cs-lcd"
                style={{ height: 24, fontSize: 11, padding: "0 6px" }}
              >
                <option value={0}>omni</option>
                {Array.from({ length: 16 }, (_, i) => i + 1).map((c) => (
                  <option key={c} value={c}>
                    {c}
                  </option>
                ))}
              </select>
            </label>
            <label style={{ display: "flex", alignItems: "center", gap: 4, fontSize: 11, ...muted }}>
              Velocity
              <select
                aria-label="Velocity curve"
                value={midiMap?.velocityCurve ?? 1}
                onChange={(e) => onSetMapPatch({ velocityCurve: Number(e.target.value) })}
                className="cs-lcd"
                style={{ height: 24, fontSize: 11, padding: "0 6px" }}
              >
                <option value={0}>soft</option>
                <option value={1}>linear</option>
                <option value={2}>hard</option>
              </select>
            </label>
            <label style={{ display: "flex", alignItems: "center", gap: 4, fontSize: 11, ...muted }}>
              Lights
              <input
                type="checkbox"
                aria-label="LED feedback"
                checked={midiMap?.ledFeedback ?? false}
                onChange={(e) => onSetLedFeedback(e.target.checked)}
              />
            </label>
            <label style={{ display: "flex", alignItems: "center", gap: 4, fontSize: 11, ...muted }}>
              Out
              <select
                aria-label="MIDI output"
                value={midiMap?.output ?? ""}
                onChange={(e) => onSetMidiOutput(e.target.value)}
                className="cs-lcd"
                style={{ height: 24, maxWidth: 160, fontSize: 11, padding: "0 6px" }}
              >
                <option value="">off</option>
                {outputs.map((o) => (
                  <option key={o.identifier} value={o.identifier}>
                    {o.name}
                  </option>
                ))}
              </select>
            </label>
          </Row>
        </Group>

        <Row gap={10} align="center" justify="space-between" style={{ marginTop: 8 }}>
          <span className="cs-sub">Knobs</span>
          <Seg
            label="Knob bank"
            options={BANK_OPTIONS}
            value={BANK_OPTIONS[bank].id}
            onChange={(id) => onSelectKnobBank(BANK_OPTIONS.findIndex((o) => o.id === id))}
            style={{ minWidth: 300 }}
          />
          <span className="cs-sub" style={{ textTransform: "none", letterSpacing: 0 }}>Switch S3 cycles</span>
        </Row>

        <Grid cols={4} gap={8} style={{ marginTop: 6 }}>
          {knobs.map((d, i) => (
            <KnobCell
              key={d.target}
              def={d}
              cc={midiMap?.knobs[i]}
              learning={learning}
              onLearn={onLearn}
              onChange={onChange ? (norm) => commitKnob(d, norm) : undefined}
            />
          ))}
        </Grid>
        <Grid cols={4} gap={8}>
          {faderIndices.map((i) => (
            <FaderCell
              key={`fader${i}`}
              index={i}
              track={tracks[i]}
              cc={midiMap?.faders[i]}
              learning={learning}
              onLearn={onLearn}
            />
          ))}
        </Grid>
        <Grid cols={4} gap={8}>
          {switches.map((d, i) => (
            <MappingCell key={d.target} def={d} cc={midiMap?.switches[i]} learning={learning} onLearn={onLearn} />
          ))}
        </Grid>
        <Grid cols={3} gap={8}>
          {transport.map((d, i) => (
            <MappingCell key={d.target} def={d} cc={midiMap?.transport[i]} learning={learning} onLearn={onLearn} />
          ))}
        </Grid>

        <Row gap={10} align="center" justify="space-between" style={{ marginTop: 8, flexWrap: "wrap" }}>
          <span style={{ fontSize: 11, letterSpacing: ".12em", textTransform: "uppercase", ...muted }}>Pads</span>
          <Seg
            label="Pad mode"
            options={PAD_OPTIONS}
            value={padMode === 0 ? "chords" : "drums"}
            onChange={(id) => onSetPadMode(id === "chords" ? 0 : 1)}
          />
          <Row gap={6} align="center" style={{ flexWrap: "wrap" }}>
            {FUNCTIONS.map((name, i) => {
              const cc = midiMap?.functions?.[i] ?? 0;
              const note = midiMap?.functionNotes?.[i] ?? -1;
              const active = i === 0 ? noteRepeat : i === 1 ? fullLevel : i === 2 ? sixteenLevel : false;
              return (
                <Key
                  key={name}
                  pressed={active}
                  disabled={learning}
                  onClick={() => onLearn(`function${i}`)}
                  label={`Learn ${name}`}
                  
                >
                  {name} {cc ? `CC ${cc}` : note >= 0 ? `note ${note}` : ""}
                </Key>
              );
            })}
          </Row>
          <Row gap={6} align="center">
            <span style={{ fontSize: 11, letterSpacing: ".12em", textTransform: "uppercase", ...muted }}>Repeat</span>
            <Seg
              label="Note repeat division"
              options={DIVISION_OPTIONS}
              value={String(noteRepeatDivision)}
              onChange={(id) => onSetNoteRepeatDivision(Number(id))}
            />
          </Row>
          {onSetSixteenLevelsMode ? (
            <label style={{ display: "flex", alignItems: "center", gap: 4, fontSize: 11, ...muted }}>
              16 Levels
              <select
                aria-label="16 Levels parameter"
                value={sixteenLevelsMode ?? 1}
                onChange={(e) => onSetSixteenLevelsMode(Number(e.target.value))}
                className="cs-lcd"
                style={{ height: 24, fontSize: 11, padding: "0 6px" }}
              >
                {SIXTEEN_LEVELS.map((m) => (
                  <option key={m.value} value={m.value}>
                    {m.label}
                  </option>
                ))}
              </select>
            </label>
          ) : null}
        </Row>
      </Module>
    </div>
  );
}
