import type { ReactNode } from "react";
import { cn } from "../lib/utils";

export function IconButton({
  children, active, onClick, title, disabled, ariaLabel,
}: {
  children: ReactNode;
  active?: boolean;
  onClick?: () => void;
  title?: string;
  disabled?: boolean;
  ariaLabel?: string;
}) {
  return (
    <button
      type="button"
      title={title}
      aria-label={ariaLabel ?? title}
      onClick={onClick}
      disabled={disabled}
      className={cn(
        "flex h-9 min-w-11 items-center justify-center rounded-lg px-3 text-chrome font-medium ring-1 transition-colors",
        active
          ? "bg-[var(--color-amber-glow)]/15 text-amber-100 ring-[var(--color-amber-glow)]/40"
          : "bg-studio-800 text-zinc-400 ring-white/10 hover:bg-studio-700 hover:text-zinc-100",
        disabled && "cursor-default opacity-40 hover:bg-studio-800",
      )}
    >
      {children}
    </button>
  );
}
