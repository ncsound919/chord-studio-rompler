import type { AB } from "../../app/history";

export function Footer({ ab, unsaved, notice }: { ab: AB; unsaved: boolean; notice?: string | null }) {
  return (
    <footer className="flex shrink-0 items-center justify-between gap-3 px-1 text-chrome uppercase tracking-[0.14em] text-zinc-600">
      <span>Overlay FX · Bank {ab} {unsaved ? "· edited" : ""}</span>
      {notice ? (
        <span role="status" aria-live="polite" className="truncate text-amber-200/90">{notice}</span>
      ) : null}
      <span className="text-right">48 kHz · 32-bit float · double-click a knob to type a value</span>
    </footer>
  );
}
