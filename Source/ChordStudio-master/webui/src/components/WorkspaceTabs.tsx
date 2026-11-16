import type { JSX, KeyboardEvent as ReactKeyboardEvent } from "react";
import { useRef } from "react";
import { alpha, color } from "../console-ui/tokens";

export interface WorkspaceTabsProps {
  tabs: { id: string; label: string; hint: string }[];
  active: string;
  onSelect: (id: string) => void;
}

/**
 * Console-kit workspace tab row. The active tab carries `aria-current="page"`
 * (matching the legacy nav) plus the kit accent treatment; the active tab's
 * hint is echoed at the right. Arrow keys move focus; Enter/Space are native.
 */
export function WorkspaceTabs({ tabs, active, onSelect }: WorkspaceTabsProps): JSX.Element {
  const refs = useRef<(HTMLButtonElement | null)[]>([]);
  const activeTab = tabs.find((t) => t.id === active);

  const focusTab = (index: number): void => {
    if (tabs.length === 0) return;
    const next = ((index % tabs.length) + tabs.length) % tabs.length;
    refs.current[next]?.focus();
  };

  const onKeyDown = (event: ReactKeyboardEvent<HTMLElement>): void => {
    if (event.key !== "ArrowLeft" && event.key !== "ArrowRight") return;
    const current = refs.current.findIndex((el) => el === document.activeElement);
    if (current === -1) return;
    event.preventDefault();
    focusTab(event.key === "ArrowRight" ? current + 1 : current - 1);
  };

  return (
    <nav
      className="cs-seg"
      aria-label="Workspace"
      onKeyDown={onKeyDown}
      style={{ alignItems: "center" }}
    >
      {tabs.map((t, index) => {
        const isActive = t.id === active;
        return (
          <button
            key={t.id}
            ref={(el) => {
              refs.current[index] = el;
            }}
            type="button"
            aria-current={isActive ? "page" : undefined}
            onClick={() => onSelect(t.id)}
            style={
              isActive
                ? {
                    background: `linear-gradient(180deg, ${alpha(color.value, 0.22)}, ${alpha(color.value, 0.08)})`,
                    color: color.lcdText,
                    boxShadow: `inset 0 0 0 1px ${alpha(color.value, 0.55)}, 0 0 10px ${alpha(color.value, 0.25)}`,
                  }
                : undefined
            }
          >
            {t.label}
          </button>
        );
      })}
      <span
        style={{
          marginLeft: "auto",
          flexShrink: 0,
          padding: "0 10px",
          fontSize: 11,
          letterSpacing: ".08em",
          textTransform: "uppercase",
          color: color.muted,
          whiteSpace: "nowrap",
        }}
      >
        {activeTab ? `${activeTab.hint} \u00B7 press 1\u20137` : ""}
      </span>
    </nav>
  );
}
