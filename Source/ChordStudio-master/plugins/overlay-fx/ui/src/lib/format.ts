import type { ParamDef } from "../types";

export function fmt(p: ParamDef, v = p.value): string {
  const range = p.max - p.min || 1;
  const d = range > 100 ? 0 : range > 10 ? 1 : 2;
  return `${v.toFixed(d)}${p.unit ? ` ${p.unit}` : ""}`;
}

const TESTS: [RegExp, string][] = [
  [/hpf|high ?pass|low ?cut/i, "High-pass filter — removes everything below the cutoff."],
  [/lpf|low ?pass|high ?cut/i, "Low-pass filter — removes everything above the cutoff."],
  [/thresh/i, "Level where the processor starts acting. Lower = more control."],
  [/ratio/i, "How hard signal above the threshold is compressed."],
  [/attack/i, "How fast it clamps down. Slower lets transients through."],
  [/release/i, "How quickly gain recovers after a peak."],
  [/knee/i, "Softness of the transition into compression."],
  [/makeup/i, "Output gain added to compensate for compression."],
  [/mix|blend|balance/i, "Parallel blend between dry and processed."],
  [/drive|gain/i, "Drive amount — more harmonics and colour."],
  [/mode|type/i, "Character or voicing of the processor."],
  [/freq/i, "Centre frequency."],
  [/q\b/i, "Bandwidth. Higher Q = narrower."],
  [/rate/i, "Modulation speed."],
  [/depth/i, "Modulation intensity."],
  [/width/i, "Stereo width. 0% mono, 100% natural, 200% wide."],
  [/ceiling/i, "Maximum output level (true-peak)."],
  [/input|output/i, "Level trim."],
  [/decay|space/i, "Reverb tail length."],
  [/bit/i, "Bit depth reduction — lower is grittier."],
];

export function describe(p: ParamDef): string {
  if (p.description) return p.description;
  const hit = TESTS.find(([re]) => re.test(p.id));
  if (hit) return hit[1];
  return `${p.group} parameter. Range ${p.min}–${p.max}${p.unit ? ` ${p.unit}` : ""}.`;
}
