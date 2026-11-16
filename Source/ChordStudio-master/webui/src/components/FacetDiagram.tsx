import type { OptionCatalog, Settings } from "../types";
import { cn } from "../lib/utils";

/**
 * Style-integration diagram: the generation pipeline from palette and seed
 * through harmony/form/players to reharm and groove, with the live effect of
 * every active facet. Each persona node shows what the engine actually applies
 * (voicing, motion, density, swing) so a pick that changes nothing is visible.
 */
interface FacetDiagramProps {
  options: OptionCatalog;
  settings: Settings;
}

function nameOf(
  options: OptionItemLike[],
  id: string,
  fallback: string,
): string {
  if (!id) return fallback;
  return options.find((o) => o.id === id)?.name ?? fallback;
}

interface OptionItemLike {
  id: string;
  name: string;
  effect?: string;
  loop?: string;
}

export function FacetDiagram({ options, settings }: FacetDiagramProps) {
  const blendCount = (m: Record<string, number> | undefined) =>
    m ? Object.keys(m).filter((k) => (m[k] ?? 0) > 0).length : 0;

  const styleBlends = blendCount(settings.styleWeights);
  const writerBlends = blendCount(settings.writerWeights);
  const voicingBlends = blendCount(settings.voicingWeights);

  const style = nameOf(options.styles, settings.styleId, settings.styleId);
  const writer = nameOf(options.writers, settings.writerId, settings.writerId);
  const seed = nameOf(options.archetypes, settings.archetypeId, "Walk (no seed)");
  const seedLoop = options.archetypes.find((a) => a.id === settings.archetypeId)?.loop;
  const keys = options.keysPersonas.find((p) => p.id === settings.keysPersonaId);
  const bass = options.bassPersonas.find((p) => p.id === settings.bassPersonaId);
  const guitar = options.guitarPersonas.find((p) => p.id === settings.guitarPersonaId);

  const reharm = options.reharm.find((r) => r.value === settings.reharm);

  const exclusions = (settings.excludePatterns ?? [])
    .map((id) => options.excludeOptions.find((o) => o.id === id)?.name ?? id)
    .join(", ");

  const scaleName =
    options.scales.find((s) => s.id === settings.scale)?.name ?? settings.scale;
  const keyName = options.keys[settings.keyPc % 12] ?? settings.keyPc;

  return (
    <div className="rounded-2xl bg-studio-900/70 p-3 ring-1 ring-white/5">
      <div className="mb-2 flex items-baseline justify-between gap-3">
        <span className="text-[11px] font-semibold uppercase tracking-[0.14em] text-zinc-400">
          Recipe · how these facets combine
        </span>
        <span className="truncate font-mono text-[11px] text-zinc-500">
          {keyName} {scaleName} · {style}
          {styleBlends > 0 ? ` +${styleBlends - 1}` : ""} · {writer}
          {writerBlends > 0 ? ` +${writerBlends - 1}` : ""} · {seed}
        </span>
      </div>

      <div className="flex flex-wrap items-stretch gap-2">
        <Stage title="Palette" accent>
          <Row label="Key" value={keyName} />
          <Row label="Scale" value={scaleName} />
        </Stage>

        <Stage title="Loop seed" muted={!settings.archetypeId}>
          <Row label="Seed" value={seed} />
          {seedLoop ? <Row label="Loop" value={seedLoop} mono /> : null}
        </Stage>

        <Stage title="Harmony" muted={!style}>
          <Row label="Style" value={style} blend={styleBlends} />
          <Row label="Reharm" value={reharm?.label ?? "None"} />
          {exclusions ? (
            <Row label="Exclude" value={exclusions} mono title={exclusions} />
          ) : null}
        </Stage>

        <Stage title="Form" muted={!writer}>
          <Row label="Writer" value={writer} blend={writerBlends} />
        </Stage>

        <Stage title="Players" accent>
          <PersonaRow label="Keys" persona={keys} voicingBlends={voicingBlends} />
          <PersonaRow label="Bass" persona={bass} voicingBlends={voicingBlends} />
          <PersonaRow label="Guitar" persona={guitar} voicingBlends={voicingBlends} />
        </Stage>

        <Stage title="Feel" accent>
          <Row label="Tempo" value={`${settings.tempo} bpm`} />
          <Row label="Groove" value={grooveSummary(settings)} mono />
          <Row label="Complex" value={`${settings.complexity}`} />
        </Stage>
      </div>
    </div>
  );
}

function grooveSummary(settings: Settings): string {
  const g = settings.groove;
  const swing =
    g.swing < 0 ? "auto" : `${Math.round((g.swing / 0.5) * 100)}%`;
  return `${Math.round(g.density * 100)}d ${Math.round(g.sustain * 100)}s ${Math.round(
    g.strum * 100,
  )}%strum sw:${swing}`;
}

function Stage({
  title,
  accent,
  muted,
  children,
}: {
  title: string;
  accent?: boolean;
  muted?: boolean;
  children: React.ReactNode;
}) {
  return (
    <div
      className={cn(
        "flex min-w-[9.5rem] flex-1 flex-col gap-1.5 rounded-xl p-2.5 ring-1",
        muted ? "bg-studio-950/40 ring-white/5" : "bg-studio-800/40 ring-white/10",
      )}
    >
      <span
        className={cn(
          "text-[11px] font-semibold uppercase tracking-[0.14em]",
          accent ? "text-[var(--color-amber-glow)]" : "text-zinc-500",
        )}
      >
        {title}
      </span>
      {children}
    </div>
  );
}

function Row({
  label,
  value,
  mono,
  blend,
  title,
}: {
  label: string;
  value: string | undefined;
  mono?: boolean;
  blend?: number;
  title?: string;
}) {
  return (
    <div className="flex items-baseline justify-between gap-2">
      <span className="shrink-0 text-[11px] text-zinc-500">{label}</span>
      <span
        className={cn(
          "truncate text-right text-[11px] text-zinc-200",
          mono && "font-mono text-[11px] text-zinc-300",
        )}
        title={title ?? value}
      >
        {value ?? "—"}
        {blend && blend > 0 ? <span className="text-amber-300"> +{blend}</span> : null}
      </span>
    </div>
  );
}

function PersonaRow({
  label,
  persona,
  voicingBlends,
}: {
  label: string;
  persona: { id: string; name: string; effect?: string } | undefined;
  voicingBlends: number;
}) {
  const active = persona !== undefined;
  return (
    <div className="flex flex-col">
      <div className="flex items-baseline justify-between gap-2">
        <span className="shrink-0 text-[11px] text-zinc-500">{label}</span>
        <span
          className={cn(
            "truncate text-right text-[11px]",
            active ? "text-zinc-100" : "text-zinc-600",
          )}
          title={persona?.name}
        >
          {active ? persona!.name : "Style default"}
        </span>
      </div>
      {active && persona!.effect ? (
        <span className="truncate text-right font-mono text-[11px] text-zinc-500" title={persona!.effect}>
          {persona!.effect}
          {voicingBlends > 0 ? " + voicing mix" : ""}
        </span>
      ) : null}
    </div>
  );
}