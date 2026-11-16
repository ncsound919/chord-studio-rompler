import type { CSSProperties } from "react";
import { Face, Key, Led } from "../console-ui/Surface";
import { Readout } from "../console-ui/panels/controls";
import { alpha, color } from "../console-ui/tokens";

export interface AppHeaderProps {
  summary: string;
  busy: boolean;
  /**
   * An offline bounce is running in the host. Bounces serialise on the engine's
   * render lock, so offering a second one only produces a queued job that looks
   * like a hang -- the bounce buttons (WAV/MP3/AAC/Stems/Kit) are disabled.
   * MIDI export stays enabled: it rebuilds the sequence and writes the file
   * synchronously, without the render lock.
   */
  exporting?: boolean;
  onGenerate: () => void;
  onAudioSettings: () => void;
  onOpenRating: () => void;
  onExportMidi: () => void;
  onExportWav: () => void;
  onExportMp3: () => void;
  onExportAac: () => void;
  onExportStems: () => void;
  onExportSamples: () => void;
}

const mark: CSSProperties = {
  display: "inline-flex",
  alignItems: "center",
  justifyContent: "center",
  width: 38,
  height: 38,
  flexShrink: 0,
  borderRadius: 10,
  color: color.value,
  background: alpha(color.value, 0.15),
  boxShadow: `inset 0 0 0 1px ${alpha(color.value, 0.3)}`,
};

const generate: CSSProperties = {
  minHeight: 34,
  background: color.value,
  color: color.bg,
  boxShadow: `0 0 18px ${alpha(color.value, 0.35)}`,
};

/**
 * Console-kit rebuild of the legacy `Header`. Same logical content, props and
 * callbacks; Generate is the primary action, and the render-lock-backed bounce
 * exports disable while `exporting` (MIDI stays live).
 */
export function AppHeader({
  summary,
  busy,
  exporting = false,
  onGenerate,
  onAudioSettings,
  onOpenRating,
  onExportMidi,
  onExportWav,
  onExportMp3,
  onExportAac,
  onExportStems,
  onExportSamples,
}: AppHeaderProps) {
  return (
    <Face style={{ flexShrink: 0 }}>
      <header
        style={{
          display: "flex",
          alignItems: "center",
          justifyContent: "space-between",
          gap: 16,
          padding: "10px 14px",
        }}
      >
        <div style={{ display: "flex", minWidth: 0, alignItems: "center", gap: 12 }}>
          <span aria-hidden="true" style={mark}>
            <svg
              viewBox="0 0 24 24"
              width={20}
              height={20}
              fill="none"
              stroke="currentColor"
              strokeWidth="1.8"
              strokeLinecap="round"
            >
              <path d="M9 18V5l10-2v13" />
              <circle cx="6" cy="18" r="3" />
              <circle cx="16" cy="16" r="3" />
            </svg>
          </span>
          <div style={{ minWidth: 0 }}>
            <h1 className="cs-wordmark" style={{ margin: 0, fontSize: 20 }}>
              Chord Studio
            </h1>
            <Readout
              size={11}
              style={{
                color: color.muted,
                overflow: "hidden",
                textOverflow: "ellipsis",
                whiteSpace: "nowrap",
              }}
            >
              {summary}
            </Readout>
          </div>
        </div>

        <div style={{ display: "flex", flexShrink: 0, alignItems: "center", gap: 8 }}>
          <div
            role="group"
            aria-label="Export"
            aria-busy={exporting || undefined}
            style={{ display: "flex", alignItems: "center", gap: 8, marginRight: 8 }}
          >
            <span
              style={{
                display: "inline-flex",
                alignItems: "center",
                gap: 6,
                padding: "0 6px 0 2px",
              }}
            >
              {exporting ? <Led state="on" pulse /> : null}
              <span
                className="cs-sub"
                style={{ color: exporting ? color.value : color.muted }}
              >
                {exporting ? "Exporting" : "Export"}
              </span>
            </span>
            <Key onClick={onExportMidi}>MIDI</Key>
            <Key onClick={onExportWav} disabled={exporting}>
              WAV
            </Key>
            <Key onClick={onExportMp3} disabled={exporting}>
              MP3
            </Key>
            <span title="AAC (.m4a) — imports into Pro Tools">
              <Key onClick={onExportAac} disabled={exporting}>
                AAC
              </Key>
            </span>
            <Key onClick={onExportStems} disabled={exporting}>
              Stems
            </Key>
            <Key onClick={onExportSamples} disabled={exporting}>
              Kit
            </Key>
          </div>
          <span title="Choose your audio device and driver, and enable MIDI inputs. ASIO is supported on Windows.">
            <Key onClick={onAudioSettings}>Audio / MIDI</Key>
          </span>
          <span title="Blind-compare two generated takes and rate them.">
            <Key onClick={onOpenRating}>A/B Rate</Key>
          </span>
          <Key onClick={onGenerate} disabled={busy} style={generate}>
            {busy ? <Led state="on" pulse /> : null}
            {busy ? "Generating..." : "Generate"}
          </Key>
        </div>
      </header>
    </Face>
  );
}
