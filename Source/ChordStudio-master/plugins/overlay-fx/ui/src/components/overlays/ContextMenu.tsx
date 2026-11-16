import { useCallback, useState } from "react";
import type { ParamDef } from "../../types";
import { fmt } from "../../lib/format";
import { spacing } from "../../system/tokens";

function fallbackCopy(text: string): void {
  if (typeof document === "undefined") return;
  const ta = document.createElement("textarea");
  ta.value = text;
  ta.setAttribute("readonly", "");
  ta.style.position = "fixed";
  ta.style.top = "-1000px";
  ta.style.opacity = "0";
  document.body.appendChild(ta);
  ta.select();
  try {
    document.execCommand("copy");
  } catch {
    // Clipboard support is best-effort; the confirmation still shows.
  }
  document.body.removeChild(ta);
}

export function ContextMenu({
  menu, onClose, onChange, onSetDefault,
}: {
  menu: { p: ParamDef; x: number; y: number };
  onClose: () => void;
  onChange: (id: string, value: number) => void;
  onSetDefault: (id: string) => void;
}) {
  const [copied, setCopied] = useState(false);

  const copyValue = useCallback((text: string) => {
    const confirm = () => {
      setCopied(true);
      window.setTimeout(() => setCopied(false), 1200);
    };
    const clip = typeof navigator !== "undefined" ? navigator.clipboard : undefined;
    if (clip?.writeText) {
      clip.writeText(text).then(confirm).catch(() => { fallbackCopy(text); confirm(); });
      return;
    }
    fallbackCopy(text);
    confirm();
  }, []);

  return (
    <>
      <div className="fixed inset-0 z-40" onClick={onClose} onContextMenu={(e) => { e.preventDefault(); onClose(); }} />
      <div className="surface fixed z-50 rounded-xl p-1 text-chrome" style={{ left: menu.x, top: menu.y, minWidth: spacing.contextMenuMin }}>
        <div className="px-2 py-1 text-chrome uppercase tracking-[0.14em] text-zinc-500">{menu.p.name} · {fmt(menu.p)}</div>
        <button type="button" className="block w-full rounded-lg px-2 py-1 text-left text-zinc-300 hover:bg-white/5"
          onClick={() => { if (menu.p.default !== undefined) onChange(menu.p.id, menu.p.default); onClose(); }}>Reset to default</button>
        <button type="button" className="block w-full rounded-lg px-2 py-1 text-left text-zinc-300 hover:bg-white/5"
          onClick={() => { onSetDefault(menu.p.id); onClose(); }}>Set current as default</button>
        <button type="button" className="flex w-full items-center justify-between gap-2 rounded-lg px-2 py-1 text-left text-zinc-300 hover:bg-white/5"
          onClick={() => copyValue(String(menu.p.value))}>
          <span>Copy value</span>
          {copied ? <span role="status" aria-live="polite" className="text-amber-200">copied</span> : null}
        </button>
        <button type="button" disabled aria-disabled="true"
          className="block w-full cursor-not-allowed rounded-lg px-2 py-1 text-left text-zinc-600"
          title="MIDI learn is coming soon">MIDI learn — coming soon</button>
      </div>
    </>
  );
}
