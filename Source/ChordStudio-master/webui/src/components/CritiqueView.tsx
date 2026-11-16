import type { Critique, CriticFinding, Severity } from "../types";
import { Lcd, Module } from "../console-ui/Surface";
import { Meter } from "../console-ui/Meter";
import { Readout, Row } from "../console-ui/panels/controls";
import { color, system } from "../console-ui/tokens";

export interface CritiqueViewProps {
  critique: Critique;
}

const SEVERITY_COLOR: Record<Severity, string> = {
  problem: color.danger,
  warning: color.value,
  suggestion: color.meterLow,
  info: color.mod,
};

const SEVERITY_LED: Record<Severity, "on" | "mod" | "off"> = {
  problem: "on",
  warning: "on",
  suggestion: "mod",
  info: "mod",
};

function severityColor(severity: Severity): string {
  return SEVERITY_COLOR[severity] ?? color.muted;
}

function scoreColor(score: number): string {
  if (score >= 90) return color.meterLow;
  if (score >= 70) return color.value;
  return color.danger;
}

function FindingCard({ finding }: { finding: CriticFinding }) {
  const severity = finding.adjustedSeverity;
  const across = finding.adjustedSeverity !== finding.severity;
  return (
    <Module
      title={finding.category.replace(/_/g, " ")}
      chip={severityColor(severity)}
      led={SEVERITY_LED[severity] ?? "off"}
      style={{ minWidth: 190, maxWidth: 250, flex: "0 0 auto" }}
    >
      <Readout size={11} style={{ color: severityColor(severity) }}>
        {across ? `${finding.severity}→${finding.adjustedSeverity}` : finding.adjustedSeverity} · bar{" "}
        {finding.bar}
      </Readout>
      <p style={{ margin: "4px 0 0", fontSize: 11, lineHeight: 1.35, color: color.text }}>
        {finding.message}
      </p>
      {finding.styleExcused && finding.styleNote ? (
        <p style={{ margin: "4px 0 0", fontSize: 11, lineHeight: 1.35, color: color.muted, fontStyle: "italic" }}>
          style-excused: {finding.styleNote}
        </p>
      ) : null}
    </Module>
  );
}

export function CritiqueView({ critique }: CritiqueViewProps) {
  const score = critique.score;

  return (
    <Module title="Arrangement Critic" chip={system.dynamics} style={{ flexShrink: 0 }}>
      <Row gap={10} justify="flex-start" align="center">
        <Row gap={4} justify="flex-start" align="center">
          <Readout size={20} style={{ color: scoreColor(score) }}>
            {score}
          </Readout>
          <Readout size={11} style={{ color: color.muted }}>
            /100
          </Readout>
        </Row>

        <Meter
          read={() => score / 100}
          segments={20}
          thickness={8}
          length={160}
          label={`Arrangement score ${score} of 100`}
        />

        {critique.contradictions > 0 ? (
          <Readout size={11} style={{ color: color.muted }}>
            {critique.contradictions} style-excused · +{critique.scoreDelta}
          </Readout>
        ) : null}

        <Readout size={11} style={{ color: color.muted, flexGrow: 1 }}>
          {critique.summary}
        </Readout>
      </Row>

      <div style={{ display: "flex", gap: 8, overflowX: "auto", paddingTop: 8, paddingBottom: 4 }}>
        {critique.findings.length === 0 ? (
          <Lcd style={{ flexGrow: 1, minHeight: 34 }}>
            <Readout size={11}>Nothing to critique yet. Generate a progression first.</Readout>
          </Lcd>
        ) : (
          <>
            {critique.findings.slice(0, 24).map((finding) => (
              <FindingCard key={finding.id} finding={finding} />
            ))}
            {critique.findings.length > 24 ? (
              <Readout size={11} style={{ color: color.muted, alignSelf: "center", flexShrink: 0 }}>
                +{critique.findings.length - 24} more
              </Readout>
            ) : null}
          </>
        )}
      </div>
    </Module>
  );
}
