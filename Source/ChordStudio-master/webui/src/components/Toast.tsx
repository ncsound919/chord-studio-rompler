import type { JSX } from "react";
import { alpha, color } from "../console-ui/tokens";

/**
 * Transient bottom-right notification. Success is announced politely, errors
 * assertively. Colour comes from kit tokens, never Tailwind hue classes.
 */
export function Toast({ success, message }: { success: boolean; message: string }): JSX.Element {
  const accent = success ? color.meterLow : color.danger;
  return (
    <div
      role={success ? "status" : "alert"}
      aria-live={success ? "polite" : "assertive"}
      style={{
        position: "fixed",
        right: 20,
        bottom: 20,
        zIndex: 50,
        maxWidth: 360,
        padding: "12px 16px",
        borderRadius: 12,
        fontSize: 14,
        color: color.text,
        backgroundColor: alpha(accent, 0.15),
        boxShadow: `inset 0 0 0 1px ${alpha(accent, 0.3)}, 0 25px 50px -12px rgba(0, 0, 0, 0.5)`,
        backdropFilter: "blur(8px)",
      }}
    >
      {message}
    </div>
  );
}
