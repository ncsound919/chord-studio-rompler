import { useState, type ChangeEvent, type ReactNode } from "react";
import type { GenreParams, OptionCatalog, RandomizeLocks, Settings } from "../types";
import { Group, Key, Module } from "../console-ui/Surface";
import { Slider } from "../console-ui/Slider";
import { Row } from "../console-ui/panels/controls";
import { system } from "../console-ui/tokens";
import { toNorm, toValue, type ParamSpec } from "../console-ui/param";

/**
 * Console-kit rebuild of the legacy `ControlBar`: the generator settings that
 * used to sit above the workspace tabs. Extracted from `ComposeView` so App can
 * render it once, globally, while `ComposeView` renders only the compose tab
 * content — otherwise the flagged build would show the controls twice.
 *
 * Presentational only; every change is a callback. Same onChange patches as the
 * legacy bar.
 */
export interface ComposeControlsProps {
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
}

const LOCK_FIELDS: { id: keyof RandomizeLocks; label: string }[] = [
  { id: "key", label: "Key" },
  { id: "scale", label: "Scale" },
  { id: "style", label: "Harmony" },
  { id: "writer", label: "Writer" },
  { id: "complexity", label: "Complex" },
  { id: "reharm", label: "Reharm" },
  { id: "tempo", label: "Tempo" },
  { id: "form", label: "Form" },
  { id: "facets", label: "Facets" },
];

function LabeledSelect({
  label,
  title,
  value,
  width,
  onChange,
  children,
}: {
  label: string;
  title?: string;
  value: string | number;
  width?: number;
  onChange: (event: ChangeEvent<HTMLSelectElement>) => void;
  children: ReactNode;
}) {
  return (
    <label title={title} style={{ display: "flex", flexDirection: "column", gap: 4, minWidth: width ?? 110 }}>
      <span className="cs-sub">{label}</span>
      <select
        aria-label={label}
        value={value}
        onChange={onChange}
        className="cs-lcd"
        style={{
          height: 32,
          padding: "0 8px",
          fontSize: 12,
          letterSpacing: 0,
          textTransform: "none",
          cursor: "pointer",
          outline: "none",
        }}
      >
        {children}
      </select>
    </label>
  );
}

function KitSlider({
  label,
  title,
  value,
  min,
  max,
  step,
  precise,
  unit,
  decimals,
  onChange,
}: {
  label: string;
  title?: string;
  value: number;
  min: number;
  max: number;
  step: number;
  /** Extra resolution the real value keeps (e.g. 92.5 bpm). */
  precise?: number;
  unit: ParamSpec["unit"];
  decimals?: number;
  onChange: (value: number) => void;
}) {
  const spec: ParamSpec = { min, max, unit, decimals };
  return (
    <span title={title} style={{ display: "inline-flex" }}>
      <Slider
        label={label}
        value={toNorm(value, spec)}
        defaultValue={toNorm(min, spec)}
        spec={spec}
        width={180}
        onChange={(norm) => {
          let next = toValue(norm, spec);
          next = Math.round(next / step) * step;
          if (precise) next = Math.round(next / precise) * precise;
          onChange(Math.min(max, Math.max(min, next)));
        }}
      />
    </span>
  );
}

export function ComposeControls({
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
}: ComposeControlsProps) {
  const [genreId, setGenreId] = useState(settings.writerId);
  const mixing =
    Object.keys(settings.styleWeights ?? {}).length > 0 ||
    Object.keys(settings.writerWeights ?? {}).length > 0 ||
    Object.keys(settings.voicingWeights ?? {}).length > 0;

  return (
    <Module title="Controls" chip={system.source}>
      <div style={{ display: "flex", flexDirection: "column", gap: 12, padding: 12 }}>
        <Row gap={10} justify="flex-start" align="flex-end" style={{ flexWrap: "wrap" }}>
          <LabeledSelect
            label="Key"
            title="Key centre the progression is built around."
            value={settings.keyPc}
            onChange={(e) => onChange({ keyPc: Number(e.target.value) })}
          >
            {options.keys.map((name, i) => (
              <option key={name} value={i}>
                {name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Scale"
            title="Scale the chords are drawn from (major, modes, jazz and world scales)."
            value={settings.scale}
            onChange={(e) => onChange({ scale: e.target.value })}
          >
            {options.scales.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Harmony"
            title="Harmonic style: how readily the progression reaches for secondary dominants, tritone subs, borrowed chords and extensions."
            value={settings.styleId}
            width={160}
            onChange={(e) => onChange({ styleId: e.target.value, styleWeights: { [e.target.value]: 1 } })}
          >
            {options.styles.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Writer"
            title="Arrangement personality: the song form it builds and how long each section runs."
            value={settings.writerId}
            width={160}
            onChange={(e) => onChange({ writerId: e.target.value, writerWeights: { [e.target.value]: 1 } })}
          >
            {options.writers.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Loop seed"
            title="Archetype: a familiar loop template the engine states, then varies. Empty means a pure walk."
            value={settings.archetypeId}
            width={160}
            onChange={(e) => onChange({ archetypeId: e.target.value })}
          >
            <option value="">Walk (no seed)</option>
            {options.archetypes.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Keys touch"
            title="Keys persona: whose hands voice the chords. Empty follows the harmony style."
            value={settings.keysPersonaId}
            width={160}
            onChange={(e) => onChange({ keysPersonaId: e.target.value })}
          >
            <option value="">Style default</option>
            {options.keysPersonas.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Bass touch"
            title="Bass persona: pocket, pedal point, walking or counterpoint motion into each root."
            value={settings.bassPersonaId}
            width={160}
            onChange={(e) => onChange({ bassPersonaId: e.target.value })}
          >
            <option value="">Style default</option>
            {options.bassPersonas.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Guitar touch"
            title="Guitar persona: colors alternate chords against the keys voicing."
            value={settings.guitarPersonaId}
            width={160}
            onChange={(e) => onChange({ guitarPersonaId: e.target.value })}
          >
            <option value="">Style default</option>
            {options.guitarPersonas.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Complexity"
            title="Chord vocabulary: 1 = triads, 2 = sevenths, 3 = extensions."
            value={settings.complexity}
            onChange={(e) => onChange({ complexity: Number(e.target.value) })}
          >
            {options.complexities.map((c) => (
              <option key={c.value} value={c.value}>
                {c.label}
              </option>
            ))}
          </LabeledSelect>

          <LabeledSelect
            label="Reharmonize"
            title="Reharmonization applied on top of the base progression (tritone subs, modal interchange, negative harmony, ...)."
            value={settings.reharm}
            width={160}
            onChange={(e) => onChange({ reharm: Number(e.target.value) })}
          >
            {options.reharm.map((r) => (
              <option key={r.value} value={r.value}>
                {r.label}
              </option>
            ))}
          </LabeledSelect>
        </Row>

        <Group title="Dice">
          <Row gap={8} justify="flex-start" align="center" style={{ flexWrap: "wrap" }}>
            <Key onClick={onOpenRandomize} label="Randomize with parameters">
              Randomize…
            </Key>
            <Key onClick={onRandomize} label="Quick roll with the lock chips">
              Roll
            </Key>
            <Key onClick={onOpenBlend} label="Mix harmonic sensibilities, writers and voicings">
              Blend{mixing ? " •" : ""}
            </Key>
            <Key onClick={onOpenRecipes} label="Save, load, export and import facet recipes">
              Recipes
            </Key>
            {LOCK_FIELDS.map((f) => (
              <Key
                key={f.id}
                pressed={locks[f.id]}
                onClick={() => onToggleLock(f.id)}
                label={f.label}
                
              >
                {f.label}
              </Key>
            ))}
          </Row>
        </Group>

        <Row gap={8} justify="flex-start" align="flex-end" style={{ flexWrap: "wrap" }}>
          <LabeledSelect
            label="Genre"
            title="Choose a genre/arrangement to re-voice the current progression into."
            value={genreId}
            width={180}
            onChange={(e) => setGenreId(e.target.value)}
          >
            {options.writers.map((w) => (
              <option key={w.id} value={w.id}>
                {w.name}
              </option>
            ))}
          </LabeledSelect>
          <Key
            onClick={() => onChangeGenre({ writerId: genreId })}
            label="Keep the same notes, change the genre and arrangement"
          >
            Apply genre
          </Key>
        </Row>

        <Row gap={16} justify="flex-start" align="flex-end" style={{ flexWrap: "wrap" }}>
          <KitSlider
            label="Tempo"
            title="Default tempo in beats per minute."
            value={settings.tempo}
            min={50}
            max={180}
            step={1}
            precise={0.01}
            unit="bpm"
            decimals={1}
            onChange={(v) => onChange({ tempo: v })}
          />
          <KitSlider
            label="Bars / section"
            title="Bars per section. 0 lets the writer's form choose."
            value={settings.barsPerSection}
            min={0}
            max={16}
            step={4}
            unit=""
            onChange={(v) => onChange({ barsPerSection: v })}
          />
          <KitSlider
            label="Sections"
            title="Number of sections. 0 lets the writer's form choose."
            value={settings.sections}
            min={0}
            max={12}
            step={1}
            unit=""
            onChange={(v) => onChange({ sections: v })}
          />
        </Row>
      </div>
    </Module>
  );
}
