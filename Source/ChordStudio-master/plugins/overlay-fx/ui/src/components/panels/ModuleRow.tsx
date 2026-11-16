import { useMemo, useState, type DragEvent, type KeyboardEvent, type ReactNode } from "react";
import type { ParamDef, VizState } from "../../types";
import { cn } from "../../lib/utils";
import { bypassParam } from "../../lib/groups";
import { shadow } from "../../system/tokens";
import { Knob } from "../Knob";

export interface ParameterGroup {
  group: string;
  params: ParamDef[];
}

function moveItem(order: string[], from: string, to: number): string[] {
  const next = order.filter((g) => g !== from);
  const at = Math.max(0, Math.min(next.length, to));
  next.splice(at, 0, from);
  return next;
}

function ModuleChip({
  name, on, canBypass, selected, level, dragging, onClick, onToggle,
  onDragStart, onDragEnd, onDragOver, onDrop, onKeyDown,
}: {
  name: string;
  on: boolean;
  /** False when the module has no real bypass param: no toggle is drawn. */
  canBypass: boolean;
  selected: boolean;
  level: number;
  dragging: boolean;
  onClick: () => void;
  onToggle: () => void;
  onDragStart: (e: DragEvent<HTMLDivElement>) => void;
  onDragEnd: () => void;
  onDragOver: (e: DragEvent<HTMLDivElement>) => void;
  onDrop: (e: DragEvent<HTMLDivElement>) => void;
  onKeyDown: (e: KeyboardEvent<HTMLButtonElement>) => void;
}) {
  return (
    <div
      draggable
      onDragStart={onDragStart}
      onDragEnd={onDragEnd}
      onDragOver={onDragOver}
      onDrop={onDrop}
      className={cn(
        "group relative flex shrink-0 items-center gap-2 rounded-xl px-3 py-1.5 ring-1 transition-all",
        selected
          ? "bg-gradient-to-b from-studio-700 to-studio-800 ring-[var(--color-amber-glow)]/45"
          : "bg-studio-850 ring-white/10 hover:bg-studio-800",
        dragging && "opacity-40",
      )}
      style={selected ? { boxShadow: shadow.moduleSelected } : undefined}
    >
      {canBypass ? (
        // 32 px hit area around a 12 px LED: the dot alone was too small to hit.
        <button type="button" onClick={(e) => { e.stopPropagation(); onToggle(); }} title={on ? `Bypass ${name}` : `Enable ${name}`}
          aria-label={on ? `Bypass ${name}` : `Enable ${name}`}
          aria-pressed={on}
          className="-my-1 -ml-2 flex h-10 w-10 shrink-0 items-center justify-center rounded-lg hover:bg-white/5">
          <span
            className={cn("h-3 w-3 rounded-full ring-1 transition-all",
              on ? "bg-[var(--color-amber-glow)] ring-[var(--color-amber-glow)]/60"
                : "bg-studio-700 ring-white/15")}
            style={on ? { boxShadow: shadow.knobDot } : undefined} />
        </button>
      ) : null}
      <button
        type="button"
        onClick={onClick}
        onKeyDown={onKeyDown}
        className="flex min-h-10 min-w-11 cursor-grab flex-col items-start justify-center active:cursor-grabbing"
        aria-label={`Select ${name} module`}
        title={`${name} — drag to reorder, Alt+Arrow to move`}
      >
        <span className={cn("text-chrome font-semibold tracking-tight", selected ? "text-amber-50" : on ? "text-zinc-300" : "text-zinc-500")}>{name}</span>
        <span className="mt-0.5 h-0.5 w-full overflow-hidden rounded-full bg-white/5">
          <span className="block h-full rounded-full transition-[width] duration-100"
            style={{ width: `${Math.min(1, level) * 100}%`, background: on ? "var(--color-amber-glow)" : "transparent" }} />
        </span>
      </button>
    </div>
  );
}

export function ModuleRow({
  groups, activeGroup, onSelect, onToggle, meters, macroParams, onChange, onMenu,
  order, onReorder, centerSlot, plugin,
}: {
  groups: ParameterGroup[];
  activeGroup: string;
  onSelect: (group: string) => void;
  onToggle: (id: string, value: number) => void;
  meters: VizState["meters"];
  macroParams: ParamDef[];
  onChange: (id: string, value: number) => void;
  onMenu: (p: ParamDef, x: number, y: number) => void;
  order?: string[];
  onReorder: (order: string[]) => void;
  /** Controls shown in the gap between the module chips and the macro knobs. */
  centerSlot?: ReactNode;
  /** Plugin id from the host state; picks the explicit bypass param per group. */
  plugin?: string;
}) {
  const [dragName, setDragName] = useState<string | null>(null);

  const ordered = useMemo(() => {
    const remaining = new Map(groups.map((g) => [g.group, g] as const));
    const out: ParameterGroup[] = [];
    for (const name of order ?? []) {
      const g = remaining.get(name);
      if (g) {
        out.push(g);
        remaining.delete(name);
      }
    }
    for (const g of groups) if (remaining.has(g.group)) out.push(g);
    return out;
  }, [groups, order]);

  const bridgeOf = (g: ParameterGroup) => bypassParam(plugin, g.group, g.params);
  // Only gain-reduction modules have a real per-module level (the GR meter).
  // Anything else would just be the plugin output level again, so no bar.
  const levelOf = (g: ParameterGroup) => {
    const br = bridgeOf(g);
    if (!meters || (br && br.value < 0.5)) return 0;
    if (/dynam|comp|maxim/i.test(g.group)) return (meters.gr ?? 0) / 24;
    return 0;
  };

  const names = ordered.map((g) => g.group);

  return (
    <nav className="flex shrink-0 items-stretch gap-1.5 overflow-x-auto">
      {ordered.map((g, idx) => {
        const br = bridgeOf(g);
        return (
          <ModuleChip
            key={g.group}
            name={g.group}
            on={br ? br.value > 0.5 : true}
            canBypass={Boolean(br)}
            selected={g.group === activeGroup}
            level={levelOf(g)}
            dragging={dragName === g.group}
            onClick={() => onSelect(g.group)}
            onToggle={() => br && onToggle(br.id, br.value > 0.5 ? 0 : 1)}
            onDragStart={(e) => {
              setDragName(g.group);
              e.dataTransfer.effectAllowed = "move";
              e.dataTransfer.setData("text/plain", g.group);
            }}
            onDragEnd={() => setDragName(null)}
            onDragOver={(e) => {
              e.preventDefault();
              e.dataTransfer.dropEffect = "move";
            }}
            onDrop={(e) => {
              e.preventDefault();
              const from = e.dataTransfer.getData("text/plain") || dragName;
              setDragName(null);
              if (from) onReorder(moveItem(names, from, idx));
            }}
            onKeyDown={(e) => {
              if (!e.altKey) return;
              if (e.key !== "ArrowLeft" && e.key !== "ArrowRight") return;
              e.preventDefault();
              onReorder(moveItem(names, g.group, idx + (e.key === "ArrowRight" ? 1 : -1)));
            }}
          />
        );
      })}
      {centerSlot}
      <div className="ml-auto flex items-center gap-1.5 pr-1">
        <span className="text-chrome uppercase tracking-[0.14em] text-zinc-600">Macros</span>
        {macroParams.map((mc) => (<Knob key={mc.id} def={mc} onChange={onChange} size={40} onMenu={onMenu} />))}
      </div>
    </nav>
  );
}
