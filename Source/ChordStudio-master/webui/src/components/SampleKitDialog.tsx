import { useEffect, useState, type CSSProperties } from "react";
import type {
  GenSection,
  NormalizeMode,
  RoleInfo,
  SampleKitOptions,
} from "../types";
import { Key, Module, Seg } from "../console-ui/Surface";
import { Slider } from "../console-ui/Slider";
import { Readout, Row } from "../console-ui/panels/controls";
import { color, system } from "../console-ui/tokens";

interface SampleKitDialogProps {
  sections: GenSection[];
  roles: RoleInfo[];
  initialTrack: number;
  onCancel: () => void;
  onExport: (options: SampleKitOptions) => void;
}

const ONE_SHOT_LENGTHS = [
  { value: 0.5, label: "1/2 beat (stab)" },
  { value: 1, label: "1 beat" },
  { value: 2, label: "2 beats" },
  { value: 4, label: "4 beats" },
];

const NORMALIZE_OPTIONS: readonly { id: NormalizeMode; label: string }[] = [
  { id: "off", label: "Off" },
  { id: "peak", label: "Peak (0 dBFS)" },
  { id: "lufs", label: "Integrated LUFS" },
];

const field: CSSProperties = { display: "flex", flexDirection: "column", gap: 4 };
const selectStyle: CSSProperties = {
  height: 30,
  padding: "0 8px",
  fontSize: 12,
  width: "100%",
  outline: "none",
};

export function SampleKitDialog({
  sections,
  roles,
  initialTrack,
  onCancel,
  onExport,
}: SampleKitDialogProps) {
  const [scope, setScope] = useState("full");
  const [track, setTrack] = useState(initialTrack);
  const [oneShotBeats, setOneShotBeats] = useState(2);
  const [normalize, setNormalize] = useState<NormalizeMode>("peak");
  const [targetLufs, setTargetLufs] = useState(-14);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape") onCancel();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [onCancel]);

  const totalBars = sections.reduce((sum, s) => sum + s.lengthBars, 0);
  const lufsNorm = (targetLufs + 24) / 19;

  return (
    <div
      style={{
        position: "fixed",
        inset: 0,
        zIndex: 50,
        display: "flex",
        alignItems: "center",
        justifyContent: "center",
        padding: 16,
        background: "rgba(0,0,0,.7)",
      }}
      onClick={onCancel}
    >
      <div
        role="dialog"
        aria-modal="true"
        aria-label="Sample kit export"
        onClick={(e) => e.stopPropagation()}
        style={{
          position: "relative",
          width: "100%",
          maxWidth: 460,
          borderRadius: 14,
          background: "var(--cs-panel)",
          border: "1px solid rgba(255,255,255,.1)",
        }}
      >
        <Module title="Sample kit export" chip={system.out} style={{ borderRadius: 14 }}>
          <div style={{ display: "flex", flexDirection: "column", gap: 14, padding: 16 }}>
            <Readout size={11} style={{ color: color.muted, whiteSpace: "normal", lineHeight: 1.4 }}>
              Bar-exact loops plus chord one-shots, bundled with a manifest and a zip.
            </Readout>

            <label style={field}>
              <span className="cs-sub">Loop scope</span>
              <select
                className="cs-lcd"
                aria-label="Loop scope"
                value={scope}
                onChange={(e) => setScope(e.target.value)}
                style={selectStyle}
              >
                <option value="full">Full progression · {totalBars} bars</option>
                {sections.map((s, i) => (
                  <option key={s.id} value={String(i)}>
                    {s.name} ({s.roleLabel}) · {s.lengthBars} bars
                  </option>
                ))}
              </select>
            </label>

            <label style={field}>
              <span className="cs-sub">One-shot instrument</span>
              <select
                className="cs-lcd"
                aria-label="One-shot instrument"
                value={track}
                onChange={(e) => setTrack(Number(e.target.value))}
                style={selectStyle}
              >
                {roles.map((r) => (
                  <option key={r.index} value={r.index}>
                    {r.roleName}
                  </option>
                ))}
              </select>
            </label>

            <div style={field}>
              <span className="cs-sub">One-shot length</span>
              <Seg
                label="One-shot length"
                value={String(oneShotBeats)}
                options={ONE_SHOT_LENGTHS.map((l) => ({ id: String(l.value), label: l.label }))}
                onChange={(id) => setOneShotBeats(Number(id))}
              />
            </div>

            <div style={field}>
              <span className="cs-sub">Normalize</span>
              <Seg
                label="Normalize"
                value={normalize}
                options={NORMALIZE_OPTIONS}
                onChange={(id) => setNormalize(id)}
              />
            </div>

            {normalize === "lufs" ? (
              <Slider
                label="Target LUFS"
                value={lufsNorm}
                defaultValue={10 / 19}
                onChange={(v) =>
                  setTargetLufs(Math.max(-24, Math.min(-5, Math.round(-24 + v * 19))))
                }
                spec={{ min: -24, max: -5, decimals: 0 }}
                width={200}
              />
            ) : null}

            <Row gap={8} justify="flex-end" align="center">
              <Key onClick={onCancel}>Cancel</Key>
              <Key
                onClick={() =>
                  onExport({
                    sectionIndex: scope === "full" ? -1 : Number(scope),
                    oneShotTrack: track,
                    normalize,
                    targetLufs,
                    oneShotBeats,
                  })
                }
                style={{ color: color.valueHot }}
              >
                Export kit
              </Key>
            </Row>
          </div>
        </Module>
      </div>
    </div>
  );
}
