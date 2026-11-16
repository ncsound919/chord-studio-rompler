import type { JSX, ReactNode } from "react";
import { alpha, color } from "../console-ui/tokens";

const TONES = {
  info: { fg: color.text, bg: alpha(color.text, 0.05), ring: alpha(color.text, 0.1) },
  warning: { fg: color.valueHot, bg: alpha(color.value, 0.1), ring: alpha(color.value, 0.25) },
  error: { fg: color.text, bg: alpha(color.danger, 0.1), ring: alpha(color.danger, 0.25) },
} as const;

/**
 * Inline, non-blocking kit message. `tone` drives colour only; an optional
 * action slot sits at the trailing edge. Errors assert, everything else is a
 * polite status.
 */
export function KitCallout({
  tone = "info",
  children,
  action,
}: {
  tone?: "info" | "warning" | "error";
  children: ReactNode;
  action?: ReactNode;
}): JSX.Element {
  const { fg, bg, ring } = TONES[tone];
  return (
    <div
      role={tone === "error" ? "alert" : "status"}
      style={{
        display: "flex",
        alignItems: "center",
        justifyContent: "space-between",
        gap: 12,
        borderRadius: 8,
        padding: "8px 12px",
        fontSize: 12,
        color: fg,
        backgroundColor: bg,
        boxShadow: `inset 0 0 0 1px ${ring}`,
      }}
    >
      <span style={{ minWidth: 0 }}>{children}</span>
      {action}
    </div>
  );
}
