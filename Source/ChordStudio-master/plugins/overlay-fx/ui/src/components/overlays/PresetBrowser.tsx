import { useState } from "react";
import type { PresetInfo } from "../../types";
import { cn } from "../../lib/utils";
import { spacing } from "../../system/tokens";

export function PresetBrowser({
  presets, index, notes, onPick, onClose, favorites, onFav,
}: {
  presets: PresetInfo[];
  index: number;
  notes: string;
  onPick: (i: number) => void;
  onClose: () => void;
  favorites: Record<string, boolean>;
  onFav: (name: string) => void;
}) {
  const [q, setQ] = useState("");
  const [cat, setCat] = useState("All");
  const cats = ["All", ...Array.from(new Set(presets.map((p) => p.category)))];
  const list = presets
    .map((p, i) => ({ p, i }))
    .filter(({ p }) => cat === "All" || p.category === cat)
    .filter(({ p }) =>
      !q || `${p.name} ${p.category} ${p.tags.join(" ")}`.toLowerCase().includes(q.toLowerCase()));

  return (
    <div className="absolute inset-0 z-40 flex items-center justify-center bg-black/70 p-6 backdrop-blur-sm">
      <div className="surface flex h-full w-full flex-col overflow-hidden rounded-2xl"
        style={{ maxWidth: spacing.browserMaxW, maxHeight: spacing.browserMaxH }}>
        <div className="flex items-center gap-3 border-b border-white/5 px-4 py-3">
          <span className="text-chrome font-semibold uppercase tracking-[0.16em] text-zinc-400">Preset browser</span>
          <input autoFocus value={q} onChange={(e) => setQ(e.target.value)} placeholder="Search name, genre, technique…"
            aria-label="Search presets"
            className="h-7 flex-1 rounded-lg bg-studio-800 px-2.5 text-chrome text-zinc-100 ring-1 ring-white/10 outline-none focus:ring-2 focus:ring-[var(--color-amber-glow)]/50" />
          <button type="button" onClick={onClose} className="text-chrome text-zinc-500 hover:text-zinc-200">Close</button>
        </div>
        <div className="flex min-h-0 flex-1">
          <div className="flex w-36 shrink-0 flex-col gap-0.5 border-r border-white/5 p-2">
            {cats.map((c) => (
              <button key={c} type="button" onClick={() => setCat(c)}
                aria-pressed={cat === c}
                className={cn("rounded-lg px-2 py-1 text-left text-chrome transition-colors",
                  cat === c ? "bg-[var(--color-amber-glow)]/15 text-amber-100" : "text-zinc-400 hover:bg-white/5")}>
                {c}
              </button>
            ))}
          </div>
          <div className="min-h-0 flex-1 overflow-y-auto p-2">
            {list.map(({ p, i }) => {
              const fav = favorites[p.name] || p.favorite;
              return (
                <div key={p.name}
                  className={cn("mb-0.5 flex w-full items-center gap-2 rounded-lg px-2 py-1.5 text-left transition-colors",
                    i === index ? "bg-[var(--color-amber-glow)]/12 ring-1 ring-[var(--color-amber-glow)]/30" : "hover:bg-white/5")}>
                  <button type="button" onClick={() => onFav(p.name)}
                    aria-label={`${fav ? "Unfavorite" : "Favorite"} preset ${p.name}`}
                    aria-pressed={!!fav}
                    className={cn("text-xs", fav ? "text-amber-300" : "text-zinc-600")}>★</button>
                  <button type="button" onClick={() => onPick(i)}
                    onDoubleClick={() => { onPick(i); onClose(); }}
                    aria-label={`Load preset ${p.name}`}
                    className="flex flex-1 items-center gap-2 text-left">
                    <span className="text-chrome font-medium text-zinc-200">{p.name}</span>
                    <span className="ml-auto flex gap-1">
                      {p.tags.map((t) => (
                        <span key={t} className="rounded bg-studio-700 px-1.5 py-0.5 text-chrome uppercase tracking-wide text-zinc-400">{t}</span>
                      ))}
                    </span>
                  </button>
                </div>
              );
            })}
            {!list.length ? <div className="p-3 text-chrome text-zinc-600">No presets match.</div> : null}
          </div>
        </div>
        <div className="border-t border-white/5 px-4 py-2 text-chrome leading-relaxed text-zinc-400">
          <span className="font-semibold uppercase tracking-[0.14em] text-zinc-500">Notes · </span>
          {notes || "—"}
        </div>
      </div>
    </div>
  );
}
