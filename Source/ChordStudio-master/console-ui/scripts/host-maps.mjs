// Panel keys each overlay-fx plugin's host actually maps (parsed from its
// PluginEditor.cpp / Ids.h), for audits and screenshots "as the host maps it".
import { readFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const fx = resolve(root, "../plugins/overlay-fx/plugins");
/** id-constant name -> id string, from a plugin's Ids.h. */
function ids(plugin) {
  const src = readFileSync(join(fx, plugin, "Source/Ids.h"), "utf8");
  const out = Object.fromEntries([...src.matchAll(/constexpr const char\*\s+(\w+)\s*=\s*"(\w+)"/g)].map((m) => [m[1], m[2]]));
  // Modulator shapers: ids built as shaperPrefixes[s] + suffix in makeLayout().
  const pre = /shaperPrefixes\[\d+\]\s*=\s*\{([^}]*)\}/.exec(src);
  if (pre) {
    const proc = readFileSync(join(fx, plugin, "Source/PluginProcessor.cpp"), "utf8");
    const sufs = [...proc.matchAll(/make\w+\s*\(\s*layout,\s*shaperId\s*\(\s*s\s*,\s*"(\w+)"\s*\)/g)].map((m) => m[1]);
    for (const p of [...pre[1].matchAll(/"(\w+)"/g)].map((m) => m[1])) for (const s of sufs) out[`${p}${s}`] = `${p}${s}`;
  }
  // Master: per-band ids built as <prefix><n><suffix> by eqId()/deqId()/dynId()/excId()/imgId().
  if (/juce::String eqId/.test(src)) {
    const proc = readFileSync(join(fx, plugin, "Source/PluginProcessor.cpp"), "utf8");
    const counts = { eq: Number(/eqBands\s*=\s*(\d+)/.exec(src)?.[1] ?? 0), deq: Number(/deqBands\s*=\s*(\d+)/.exec(src)?.[1] ?? 0), dyn: 4, exc: 4, img: 4 };
    for (const m of proc.matchAll(/make\w+\s*\(\s*layout,\s*(eq|deq|dyn|exc|img)Id\s*\(\s*\w+\s*,\s*"(\w+)"\s*\)/g))
      for (let k = 1; k <= counts[m[1]]; k++) out[`${m[1]}${k}${m[2]}`] = `${m[1]}${k}${m[2]}`;
  }
  return out;
}

/** Panel keys the host maps, from cfg.panelMap = { { "key", idConst }, ... } in PluginEditor.cpp. */
export function hostKeys(plugin) {
  const src = readFileSync(join(fx, plugin, "Source/PluginEditor.cpp"), "utf8");
  const m = /cfg\.panelMap\s*=\s*\{([\s\S]*?)\};/.exec(src);
  const keys = m ? [...m[1].matchAll(/\{\s*"(\w+)"\s*,/g)].map((x) => x[1]) : [];
  // Identity maps built in a loop (Lo-Fi: every parameter; Delay: rhythm ids).
  if (/cfg\.panelMap\.emplace_back\s*\(\s*r->getParameterID\(\)/.test(src)) keys.push(...Object.values(ids(plugin)));
  if (/rhythmPos\s*\(k\)/.test(src)) {
    keys.push("rhythmLength", "rhythmGrid", "rhythmTaps", "rhythmShape", "rhythmPan", "rhythmOne");
    for (let k = 1; k <= 8; k++) keys.push(`rhythmPos${k}`, `rhythmLvl${k}`);
  }
  return [...new Set(keys)];
}

