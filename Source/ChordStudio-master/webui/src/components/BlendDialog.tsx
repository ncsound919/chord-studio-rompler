import { useEffect, type ReactNode } from "react";
import type {
  GrooveSettings,
  OptionCatalog,
  PartialSettings,
  Settings,
  WeightMap,
} from "../types";
import { Key, Lcd } from "../console-ui/Surface";
import { Slider } from "../console-ui/Slider";
import { Grid } from "../console-ui/panels/controls";
import { color } from "../console-ui/tokens";
import { toValue, type ParamSpec } from "../console-ui/param";

const DEFAULT_GROOVE: GrooveSettings = {
  density: 0.5,
  sustain: 0.5,
  strum: 0,
  swing: -1,
  humanize: 0.5,
};

const GROOVE_CONTROLS: { id: keyof GrooveSettings; label: string }[] = [
  { id: "density", label: "Density" },
  { id: "sustain", label: "Sustain" },
  { id: "strum", label: "Strum / roll" },
  { id: "humanize", label: "Humanize" },
];

/** 0..100 with a legacy step of 5; the value piped to Slider is normalised. */
const PERCENT: ParamSpec = { min: 0, max: 100, decimals: 0 };

/** Round a normalised slider position to the nearest real step, back to 0..1. */
function snapStep(norm: number, spec: ParamSpec, step: number): number {
  const real = toValue(norm, spec);
  const snapped = Math.round(real / step) * step;
  const min = spec.min ?? 0;
  const max = spec.max ?? 1;
  return max === min ? 0 : (snapped - min) / (max - min);
}

function grooveOf(settings: Settings): GrooveSettings {
  return { ...DEFAULT_GROOVE, ...(settings.groove ?? {}) };
}

interface BlendDialogProps {
  options: OptionCatalog;
  settings: Settings;
  onChange: (patch: PartialSettings) => void;
  onGenerate: () => void;
  onClose: () => void;
}

function effective(map: WeightMap | undefined, id: string, fallbackId: string): number {
  const keys = Object.keys(map ?? {});
  if (keys.length === 0) return id === fallbackId ? 1 : 0;
  return map?.[id] ?? 0;
}

function withWeight(
  map: WeightMap | undefined,
  ids: string[],
  fallbackId: string,
  id: string,
  value: number,
): WeightMap {
  const next: WeightMap = {};
  for (const key of ids) next[key] = effective(map, key, fallbackId);
  next[id] = value;

  const cleaned: WeightMap = {};
  for (const [key, weight] of Object.entries(next)) {
    if (weight > 0.001) cleaned[key] = weight;
  }
  return cleaned;
}

export function BlendDialog({
  options,
  settings,
  onChange,
  onGenerate,
  onClose,
}: BlendDialogProps) {
  const activeCount =
    Object.keys(settings.styleWeights ?? {}).length +
    Object.keys(settings.writerWeights ?? {}).length +
    Object.keys(settings.voicingWeights ?? {}).length;

  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") onClose();
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [onClose]);

  const clearMix = () =>
    onChange({ styleWeights: {}, writerWeights: {}, voicingWeights: {} });

  return (
    <div
      style={{
        position: "fixed",
        inset: 0,
        zIndex: 50,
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
          maxWidth: 880,
          maxHeight: "88vh",
          overflow: "hidden",
          borderRadius: 14,
          background: "var(--cs-panel)",
          border: "1px solid rgba(255,255,255,.1)",
        }}
      >
        <header
          style={{
            display: "flex",
            alignItems: "center",
            justifyContent: "space-between",
            gap: 12,
            padding: "12px 20px",
            borderBottom: "1px solid rgba(255,255,255,.06)",
          }}
        >
          <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
            <span className="cs-mt">Blend sensibilities</span>
            <span className="cs-sub">
              0 ignores a sensibility. Non-zero values mix by relative weight — a solo
              select is just a single weight of 100.
            </span>
          </div>
          <div style={{ display: "flex", flexShrink: 0, alignItems: "center", gap: 8 }}>
            <Key onClick={clearMix} disabled={activeCount === 0}>
              Clear mix
            </Key>
            <Key onClick={onClose}>Close</Key>
          </div>
        </header>

        <div style={{ minHeight: 0, flex: 1, overflowY: "auto", padding: "16px 20px" }}>
          <Section title="Harmonic sensibility" subtitle="genre / era chord language">
            {options.styles.map((s) => (
              <WeightSlider
                key={s.id}
                label={s.name}
                value={effective(settings.styleWeights, s.id, settings.styleId)}
                onChange={(v) =>
                  onChange({
                    styleWeights: withWeight(
                      settings.styleWeights,
                      options.styles.map((x) => x.id),
                      settings.styleId,
                      s.id,
                      v,
                    ),
                  })
                }
              />
            ))}
          </Section>

          <Section title="Arrangement / form" subtitle="song structure and devices">
            {options.writers.map((w) => (
              <WeightSlider
                key={w.id}
                label={w.name}
                value={effective(settings.writerWeights, w.id, settings.writerId)}
                onChange={(v) =>
                  onChange({
                    writerWeights: withWeight(
                      settings.writerWeights,
                      options.writers.map((x) => x.id),
                      settings.writerId,
                      w.id,
                      v,
                    ),
                  })
                }
              />
            ))}
          </Section>

          <Section title="Voicing" subtitle="how chords are spread across the keyboard">
            {options.voicingStyles.map((v) => (
              <WeightSlider
                key={v.id}
                label={v.name}
                value={effective(settings.voicingWeights, v.id, "")}
                onChange={(value) =>
                  onChange({
                    voicingWeights: withWeight(
                      settings.voicingWeights,
                      options.voicingStyles.map((x) => x.id),
                      "",
                      v.id,
                      value,
                    ),
                  })
                }
              />
            ))}
          </Section>

          <Section
            title="Groove (rhythm)"
            subtitle="density, sustain, roll and feel — density above 50% arpeggiates"
          >
            {GROOVE_CONTROLS.map((control) => (
              <WeightSlider
                key={control.id}
                label={control.label}
                value={grooveOf(settings)[control.id]}
                onChange={(value) =>
                  onChange({ groove: { ...grooveOf(settings), [control.id]: value } })
                }
              />
            ))}
            <SwingRow
              swing={grooveOf(settings).swing}
              onChange={(value) => onChange({ groove: { ...grooveOf(settings), swing: value } })}
            />
          </Section>

          <Section
            title="Mix-and-match facets"
            subtitle="pick a loop seed and one touch per instrument — each rolls independently"
          >
            <FacetSelect
              label="Loop seed"
              options={options.archetypes}
              value={settings.archetypeId}
              placeholder="Walk (no seed)"
              onChange={(id) => onChange({ archetypeId: id })}
            />
            <FacetSelect
              label="Keys touch"
              options={options.keysPersonas}
              value={settings.keysPersonaId}
              placeholder="Style default"
              onChange={(id) => onChange({ keysPersonaId: id })}
            />
            <FacetSelect
              label="Bass touch"
              options={options.bassPersonas}
              value={settings.bassPersonaId}
              placeholder="Style default"
              onChange={(id) => onChange({ bassPersonaId: id })}
            />
            <FacetSelect
              label="Guitar touch"
              options={options.guitarPersonas}
              value={settings.guitarPersonaId}
              placeholder="Style default"
              onChange={(id) => onChange({ guitarPersonaId: id })}
            />
          </Section>

          <Section
            title="Exclude devices"
            subtitle="keep specific harmonic devices out of the walk (like Suno '-piano' tags)"
          >
            {options.excludeOptions.map((device) => (
              <ExcludeToggle
                key={device.id}
                label={device.name}
                active={settings.excludePatterns?.includes(device.id) ?? false}
                onToggle={(on) =>
                  onChange({
                    excludePatterns: on
                      ? [...new Set([...(settings.excludePatterns ?? []), device.id])]
                      : (settings.excludePatterns ?? []).filter((p) => p !== device.id),
                  })
                }
              />
            ))}
          </Section>
        </div>

        <footer
          style={{
            display: "flex",
            flexShrink: 0,
            alignItems: "center",
            justifyContent: "space-between",
            gap: 12,
            padding: "12px 20px",
            borderTop: "1px solid rgba(255,255,255,.06)",
          }}
        >
          <Lcd style={{ flex: 1, height: 30, fontSize: 11 }}>
            {activeCount === 0
              ? "Single sensibility — use the Harmony/Writer selects or move a slider to start mixing."
              : `${activeCount} active weights`}
          </Lcd>
          <div style={{ display: "flex", flexShrink: 0, alignItems: "center", gap: 8 }}>
            <Key onClick={onClose}>Cancel</Key>
            <Key onClick={onGenerate}>Generate blend</Key>
          </div>
        </footer>
      </div>
    </div>
  );
}

function Section({
  title,
  subtitle,
  children,
}: {
  title: string;
  subtitle: string;
  children: ReactNode;
}) {
  return (
    <section style={{ marginBottom: 24 }}>
      <div style={{ display: "flex", alignItems: "baseline", gap: 8, marginBottom: 8 }}>
        <span className="cs-mt">{title}</span>
        <span className="cs-sub">{subtitle}</span>
      </div>
      <Grid cols={2} gap={8} style={{ columnGap: 32 }}>
        {children}
      </Grid>
    </section>
  );
}

function WeightSlider({
  label,
  value,
  onChange,
}: {
  label: string;
  value: number;
  onChange: (value: number) => void;
}) {
  return (
    <div style={{ display: "flex", alignItems: "center", gap: 12 }}>
      <span
        className="cs-sub"
        title={label}
        style={{ width: 100, flexShrink: 0, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}
      >
        {label}
      </span>
      <Slider
        label={label}
        value={value}
        defaultValue={0}
        spec={PERCENT}
        width={180}
        onChange={(v) => onChange(snapStep(v, PERCENT, 5))}
      />
    </div>
  );
}

const SWING_MAX = 0.5;

function FacetSelect({
  label,
  options,
  value,
  placeholder,
  onChange,
}: {
  label: string;
  options: { id: string; name: string }[];
  value: string;
  placeholder: string;
  onChange: (id: string) => void;
}) {
  return (
    <label style={{ display: "flex", alignItems: "center", gap: 12 }}>
      <span
        className="cs-sub"
        title={label}
        style={{ width: 100, flexShrink: 0, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}
      >
        {label}
      </span>
      <select
        aria-label={label}
        value={value}
        onChange={(event) => onChange(event.target.value)}
        className="cs-lcd"
        style={{ height: 30, minWidth: 0, flex: 1, padding: "0 8px", fontSize: 11, outline: "none" }}
      >
        <option value="">{placeholder}</option>
        {options.map((o) => (
          <option key={o.id} value={o.id}>
            {o.name}
          </option>
        ))}
      </select>
    </label>
  );
}

function ExcludeToggle({
  label,
  active,
  onToggle,
}: {
  label: string;
  active: boolean;
  onToggle: (on: boolean) => void;
}) {
  return (
    <label style={{ display: "flex", cursor: "pointer", alignItems: "center", gap: 12 }}>
      <input
        type="checkbox"
        checked={active}
        onChange={(event) => onToggle(event.target.checked)}
        style={{ width: 16, height: 16, accentColor: color.value }}
      />
      <span style={{ fontSize: 11, color: active ? color.valueHot : color.label }}>{label}</span>
    </label>
  );
}

/** Swing with an Auto toggle: Auto (swing < 0) follows the blended style. */
function SwingRow({
  swing,
  onChange,
}: {
  swing: number;
  onChange: (value: number) => void;
}) {
  const auto = swing < 0;
  const normalized = auto ? 0 : Math.min(1, swing / SWING_MAX);

  return (
    <div style={{ display: "flex", alignItems: "center", gap: 12 }}>
      <span className="cs-sub" style={{ width: 100, flexShrink: 0 }}>
        Swing
      </span>
      <div style={{ display: "flex", flex: 1, alignItems: "flex-end", gap: 10 }}>
        <Slider
          label="Swing"
          value={normalized}
          defaultValue={0}
          spec={PERCENT}
          width={180}
          off={auto}
          onChange={auto ? undefined : (v) => onChange(snapStep(v, PERCENT, 5) * SWING_MAX)}
        />
        <Key
          label={auto ? "Swing is automatic; click to pin a value" : "Click to follow the blended style"}
          pressed={auto}
          onClick={() => onChange(auto ? 0.15 : -1)}
        >
          Auto
        </Key>
      </div>
    </div>
  );
}
