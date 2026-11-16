// Runs the cramped-UI audit over every panel in every state we ship, including
// each overlay-fx plugin's REAL host map (parsed from its PluginEditor.cpp /
// Ids.h), so "hidden because unmapped" layouts are audited too.
//   node scripts/audit-all.mjs [base-url]      (default http://localhost:5188)
//   AUDIT_SKIP=modulator node scripts/audit-all.mjs   skip panels (comma list)
import { spawnSync } from "node:child_process";
import { hostKeys } from "./host-maps.mjs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const base = process.argv[2] ?? "http://localhost:5188";
const skip = new Set((process.env.AUDIT_SKIP ?? "").split(",").filter(Boolean));

const p = (id, q = "") => `${base}/?p=${id}${q}`;
const delayHost = hostKeys("overlay_delay").join(",");
const lofiHost = hostKeys("overlay_retro_color").join(",");
const modHost = hostKeys("overlay_modulator").join(",");
const masterHost = hostKeys("overlay_master").join(",");

const states = {
  delay: [
    p("delay"), p("delay", "&live=1"),
    p("delay", "&set=topology:0"), p("delay", "&set=topology:0.25"), p("delay", "&set=topology:0.75"),
    p("delay", "&set=topology:1"), p("delay", "&set=topology:1,rhythmTaps:1,rhythmGrid:1,duck:0.5"),
    p("delay", "&set=mode:0.6,sync:0"), p("delay", "&set=mode:1"),
    p("delay", `&only=${delayHost}`), p("delay", `&only=${delayHost}&set=topology:1,rhythmTaps:1`), p("delay", `&only=${delayHost}&live=1`),
  ],
  lofi: [
    p("lofi"), p("lofi", "&live=1"), p("lofi", "&set=noiseType:0.6667"),
    p("lofi", "&set=noiseOn:0,wobbleOn:0,distortOn:0,digitalOn:0,spaceOn:0,magneticOn:0"),
    p("lofi", `&only=${lofiHost}`), p("lofi", `&only=${lofiHost}&live=1`),
  ],
  reverb: [p("reverb"), p("reverb", "&live=1")],
  vibebox: [p("vibebox")],
  master: ["eq", "deq", "dyn", "exc", "img", "max"].flatMap((m) => [p("master", `&module=${m}`), p("master", `&module=${m}&live=1&refs=1`), p("master", `&module=${m}&only=${masterHost}&live=1`)])
    .concat([p("master", "&set=dynBands:0,excBands:0.3333,imgBands:0.6667&module=dyn"), p("master", "&set=eq3Type:0.6,eq3Slope:1&module=eq"), p("master", "&set=eq3Type:1") + "@@tab:5"]),
  strip: [p("strip"), p("strip", "&live=1")],
  modulator: [
    p("modulator"), p("modulator", "&live=1"), p("modulator", "&page=classic"),
    // Per-shaper decks (tab names carry state: preview has Filter on at 1 bar, Crush/Drive off at 1/4).
    p("modulator") + "@@tab:Filter shaper, on, 1 bar", p("modulator") + "@@tab:Crush shaper, off, 1/4", p("modulator", "&live=1") + "@@tab:Drive shaper, off, 1/4",
    p("modulator", "&set=shVolOn:0,shFltOn:0,shPanOn:0"), p("modulator", "&set=trigMode:1"),
    p("modulator", `&only=${modHost}`), p("modulator", `&only=${modHost}&live=1`), p("modulator", `&only=${modHost}&page=classic`),
  ],
  sampler: ["record", "trim", "chop", "program", "sequence", "browse", "perform"].map((m) => p("sampler", `&mode=${m}`))
    .concat([p("sampler", "&mode=chop&input=0"), p("sampler", "&mode=program&page=map")]),
};

const urls = Object.entries(states).filter(([k]) => !skip.has(k)).flatMap(([, v]) => v);
const r = spawnSync(process.execPath, [join(root, "scripts/audit-ui.mjs"), ...urls], { stdio: "inherit", env: process.env });
process.exitCode = r.status ?? 1;
