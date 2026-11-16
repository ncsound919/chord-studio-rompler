import type { CSSProperties } from "react";
import { Face, Key } from "../console-ui/Surface";
import { Readout } from "../console-ui/panels/controls";
import { alpha, color } from "../console-ui/tokens";

interface FirstRunPanelProps {
  audioDevice?: string;
  audioDeviceReady?: boolean;
  sampleFolderCount: number;
  hasComposition: boolean;
  onAudioSettings: () => void;
  onAddSampleFolder: () => void;
  onGenerate: () => void;
  onDismiss: () => void;
}

interface StepProps {
  done: boolean;
  index: number;
  title: string;
  detail: string;
  action: { label: string; onClick: () => void };
}

const bubble = (done: boolean): CSSProperties => ({
  marginTop: 2,
  display: "inline-flex",
  alignItems: "center",
  justifyContent: "center",
  width: 20,
  height: 20,
  flexShrink: 0,
  borderRadius: "50%",
  fontSize: 11,
  fontWeight: 700,
  fontFamily: "var(--cs-font-mono)",
  color: done ? color.meterLow : color.muted,
  background: done ? alpha(color.meterLow, 0.18) : "rgba(255,255,255,.05)",
  boxShadow: `inset 0 0 0 1px ${done ? alpha(color.meterLow, 0.3) : "rgba(255,255,255,.1)"}`,
});

function Step({ done, index, title, detail, action }: StepProps) {
  return (
    <li style={{ display: "flex", alignItems: "flex-start", gap: 12 }}>
      <span aria-hidden="true" style={bubble(done)}>
        {done ? "\u2713" : index}
      </span>
      <div style={{ minWidth: 0, flex: 1 }}>
        <p style={{ margin: 0, fontSize: 12, fontWeight: 600, color: color.text }}>{title}</p>
        <p style={{ margin: 0, fontSize: 11, color: color.muted }}>{detail}</p>
      </div>
      <Key onClick={action.onClick} style={{ flexShrink: 0 }}>
        {done ? "Change" : action.label}
      </Key>
    </li>
  );
}

/**
 * The first five minutes, unaided: pick an audio device, point at a sample
 * folder, generate something. Shown once (the native `firstRun` flag), and
 * dismissible at any point rather than blocking the app.
 */
export function FirstRunPanel({
  audioDevice,
  audioDeviceReady,
  sampleFolderCount,
  hasComposition,
  onAudioSettings,
  onAddSampleFolder,
  onGenerate,
  onDismiss,
}: FirstRunPanelProps) {
  return (
    <Face style={{ flexShrink: 0 }}>
      <section
        aria-labelledby="first-run-title"
        style={{ display: "flex", flexDirection: "column", gap: 12, padding: 14 }}
      >
        <div style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 12 }}>
          <div>
            <h2 id="first-run-title" className="cs-mt" style={{ margin: 0 }}>
              Welcome to ChordStudio
            </h2>
            <Readout size={11} style={{ color: color.muted }}>
              Three steps to your first progression. You can change any of this later.
            </Readout>
          </div>
          <Key onClick={onDismiss} label="Dismiss the first-run guide">
            Skip
          </Key>
        </div>

        <ol style={{ display: "flex", flexDirection: "column", gap: 12, margin: 0, padding: 0, listStyle: "none" }}>
          <Step
            index={1}
            done={audioDeviceReady === true}
            title="Choose an audio output device"
            detail={
              audioDeviceReady
                ? `Playing through ${audioDevice || "the selected device"}.`
                : "No output device is open yet — you will not hear anything until one is selected."
            }
            action={{ label: "Audio settings", onClick: onAudioSettings }}
          />
          <Step
            index={2}
            done={sampleFolderCount > 0}
            title="Point at a folder of one-shots"
            detail={
              sampleFolderCount > 0
                ? `${sampleFolderCount} sample folder${sampleFolderCount === 1 ? "" : "s"} indexed.`
                : "Optional, but it is what fills the drum and synth browsers."
            }
            action={{ label: "Add folder", onClick: onAddSampleFolder }}
          />
          <Step
            index={3}
            done={hasComposition}
            title="Generate a progression"
            detail="Then edit chords on the Compose tab and export MIDI, audio or stems."
            action={{ label: "Generate", onClick: onGenerate }}
          />
        </ol>
      </section>
    </Face>
  );
}
