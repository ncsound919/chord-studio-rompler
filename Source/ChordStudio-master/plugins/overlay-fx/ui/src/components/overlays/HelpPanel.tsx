import type { ParamDef } from "../../types";
import { describe, fmt } from "../../lib/format";
import { spacing } from "../../system/tokens";

export function HelpPanel({
  title, params, onClose,
}: {
  title: string;
  params: ParamDef[];
  onClose: () => void;
}) {
  return (
    <div className="absolute inset-0 z-40 flex items-center justify-center bg-black/70 p-6 backdrop-blur-sm">
      <div className="surface flex h-full w-full flex-col overflow-hidden rounded-2xl"
        style={{ maxWidth: spacing.helpMaxW, maxHeight: spacing.helpMaxH }}>
        <div className="flex items-center justify-between border-b border-white/5 px-4 py-3">
          <span className="text-chrome font-semibold uppercase tracking-[0.16em] text-zinc-400">Tutorial · {title}</span>
          <button type="button" onClick={onClose} className="text-chrome text-zinc-500 hover:text-zinc-200">Close</button>
        </div>
        <div className="min-h-0 flex-1 overflow-y-auto p-4">
          {params.map((p) => (
            <div key={p.id} className="mb-3 flex gap-3">
              <span className="mt-0.5 h-1.5 w-1.5 shrink-0 rounded-full bg-zinc-600" />
              <div>
                <div className="text-chrome font-semibold text-zinc-200">
                  {p.name}
                  <span className="ml-2 font-mono text-chrome font-normal text-zinc-500">{fmt(p)}</span>
                </div>
                <div className="text-chrome leading-relaxed text-zinc-400">{describe(p)}</div>
              </div>
            </div>
          ))}
        </div>
      </div>
    </div>
  );
}
