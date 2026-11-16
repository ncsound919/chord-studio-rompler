// Cross-language contracts between this UI and the native plugins, checked by
// reading the C++ sources (no build needed):
//   1. every bridge call has a native function, and the native never reads an
//      argument the bridge does not send;
//   2. every Console B panel map points panel keys that exist in the panel
//      schema at parameter ids that exist in the plugin;
//   3. choice lists the panel shows match the plugin's choice counts.
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";
import { panels } from "../console-ui/panels";
import { DELAY_TOPO_LABELS } from "../console-ui/panels/DelayPanel";

const FX = resolve(__dirname, "../../..");
const read = (p: string) => readFileSync(resolve(FX, p), "utf8");

// ---------------------------------------------------------------- bridge
function bridgeCalls(): Map<string, number> {
  const src = read("ui/src/lib/bridge.ts");
  const out = new Map<string, number>();
  for (const m of src.matchAll(/call<[^>]*>\("(\w+)"((?:,\s*[\w.]+)*)\)/g)) out.set(m[1], m[2] ? m[2].split(",").length - 1 : 0);
  return out;
}

function nativeFunctions(): Map<string, { maxArg: number; readsArgs: boolean }> {
  const src = read("libs/fx_core/src/WebEditorBase.cpp");
  const parts = src.split(/\.withNativeFunction\s*\(\s*"/).slice(1);
  const out = new Map<string, { maxArg: number; readsArgs: boolean }>();
  for (const part of parts) {
    const name = part.slice(0, part.indexOf('"'));
    const idx = [...part.matchAll(/\ba\[(\d+)\]/g)].map((m) => Number(m[1]));
    out.set(name, { maxArg: idx.length ? Math.max(...idx) : -1, readsArgs: /const Args& a\b/.test(part.slice(0, 200)) });
  }
  return out;
}

// Natives that accept the call but do nothing with it yet (reported, not hidden).
// Empty since the Master rebuild removed the four reference no-ops.
const KNOWN_NOOP_NATIVES: string[] = [];

describe("bridge <-> WebEditorBase", () => {
  const calls = bridgeCalls(), natives = nativeFunctions();

  it("parses both sides", () => {
    expect(calls.size).toBeGreaterThanOrEqual(10);
    expect(natives.size).toBeGreaterThanOrEqual(10);
  });

  it("every bridge call exists natively and reads no argument the bridge does not send", () => {
    for (const [name, argc] of calls) {
      const n = natives.get(name);
      expect(n, `native function "${name}"`).toBeDefined();
      expect(n!.maxArg, `"${name}" reads a[${n!.maxArg}] but the bridge sends ${argc} arg(s)`).toBeLessThan(argc);
    }
  });

  it("no native function is unreachable from the bridge", () => {
    for (const name of natives.keys()) expect(calls.has(name), `native "${name}" has no bridge call`).toBe(true);
  });

  it("natives that ignore the arguments they are sent are exactly the known no-ops", () => {
    const ignoring = [...calls].filter(([name, argc]) => argc > 0 && (natives.get(name)?.maxArg ?? -1) < 0).map(([n]) => n);
    expect(ignoring.sort()).toEqual(KNOWN_NOOP_NATIVES.filter((n) => (calls.get(n) ?? 0) > 0).sort());
  });
});

// ---------------------------------------------------------------- panel maps
function idConstants(plugin: string): Record<string, string> {
  const src = read(`plugins/${plugin}/Source/Ids.h`);
  return Object.fromEntries([...src.matchAll(/constexpr const char\*\s+(\w+)\s*=\s*"(\w+)"/g)].map((m) => [m[1], m[2]]));
}

/** Native parameter ids and literal choice lists, from makeLayout(). */
function nativeLayout(plugin: string) {
  const src = read(`plugins/${plugin}/Source/PluginProcessor.cpp`);
  const consts = idConstants(plugin);
  const ids = new Set<string>();
  const choices = new Map<string, number>();
  // Per-tap rhythm params are created in a loop with computed names.
  for (const fn of ["rhythmPos", "rhythmLvl"])
    if (new RegExp(`make\\w+\\s*\\(\\s*layout,\\s*${fn}\\s*\\(k\\)`).test(src)) for (let k = 1; k <= 8; k++) ids.add(`${fn}${k}`);
  // Modulator shapers: shaperPrefixes[s] + suffix, the Rate choice from shaper::rateNames().
  const pre = /shaperPrefixes\[\d+\]\s*=\s*\{([^}]*)\}/.exec(read(`plugins/${plugin}/Source/Ids.h`));
  if (pre) {
    const engine = read(`plugins/${plugin}/Source/ShaperEngine.h`);
    const rates = (/rateNames\(\)[\s\S]*?StringArray n \{([^}]*)\}/.exec(engine)?.[1].match(/"[^"]*"/g) ?? []).length;
    for (const m of src.matchAll(/make(\w+)\s*\(\s*layout,\s*shaperId\s*\(\s*s\s*,\s*"(\w+)"\s*\)/g))
      for (const p of [...pre[1].matchAll(/"(\w+)"/g)].map((x) => x[1])) {
        ids.add(`${p}${m[2]}`);
        if (m[1] === "Choice" && m[2] === "Rate") choices.set(`${p}${m[2]}`, rates);
      }
  }
  // Option lists returned by small helpers (Master: targetNames(), bandCounts(), channelNames()).
  const listFns = new Map<string, number>();
  for (const m of src.matchAll(/const juce::StringArray&\s+(\w+)\s*\(\)\s*\{\s*static const juce::StringArray n\s*\{([^}]*)\}/g)) listFns.set(m[1], (m[2].match(/"[^"]*"/g) ?? []).length);
  const countOf = (arg: string | undefined) => {
    if (!arg) return undefined;
    if (arg.startsWith("{")) return (arg.match(/"[^"]*"/g) ?? []).length;
    const fn = /^(\w+)\s*\(\)$/.exec(arg.trim());
    return fn ? listFns.get(fn[1]) : undefined;
  };
  for (const m of src.matchAll(/(?:fx::params::)?make(Float|Bool|Choice)\s*\(\s*layout,\s*(\w+)\s*,\s*"[^"]*"\s*,\s*(\{[^}]*\}|\w+\s*\(\))?/g)) {
    const id = consts[m[2]];
    if (!id) continue;
    ids.add(id);
    const n = m[1] === "Choice" ? countOf(m[3]) : undefined;
    if (n !== undefined) choices.set(id, n);
  }
  // Master: per-band ids built as <prefix><n><suffix> by eqId()/deqId()/dynId()/excId()/imgId().
  const ihdr = read(`plugins/${plugin}/Source/Ids.h`);
  const bandCount: Record<string, number> = { eq: Number(/eqBands\s*=\s*(\d+)/.exec(ihdr)?.[1] ?? 0), deq: Number(/deqBands\s*=\s*(\d+)/.exec(ihdr)?.[1] ?? 0), dyn: 4, exc: 4, img: 4 };
  for (const m of src.matchAll(/make(Float|Bool|Choice)\s*\(\s*layout,\s*(eq|deq|dyn|exc|img)Id\s*\(\s*\w+\s*,\s*"(\w+)"\s*\)\s*,[^,]*,\s*(\{[^}]*\}|\w+\s*\(\))?/g)) {
    if (!new RegExp(`juce::String ${m[2]}Id`).test(ihdr)) continue;
    for (let k = 1; k <= bandCount[m[2]]; k++) {
      const id = `${m[2]}${k}${m[3]}`;
      ids.add(id);
      const n = m[1] === "Choice" ? countOf(m[4]) : undefined;
      if (n !== undefined) choices.set(id, n);
    }
  }
  // Integer parameters added directly (Master refIndex).
  for (const m of src.matchAll(/AudioParameterInt>\s*\(\s*juce::ParameterID\s*\{\s*(\w+)\s*,/g)) if (consts[m[1]]) ids.add(consts[m[1]]);
  return { ids, choices, consts };
}

/** panel key -> param id, as PluginEditor.cpp builds cfg.panelMap. */
function hostMap(plugin: string): Record<string, string> {
  const src = read(`plugins/${plugin}/Source/PluginEditor.cpp`);
  const { ids, consts } = nativeLayout(plugin);
  const map: Record<string, string> = {};
  const block = /cfg\.panelMap\s*=\s*\{([\s\S]*?)\};/.exec(src)?.[1] ?? "";
  for (const m of block.matchAll(/\{\s*"(\w+)"\s*,\s*(\w+)\s*\}/g)) map[m[1]] = consts[m[2]] ?? `?${m[2]}`;
  if (/cfg\.panelMap\.emplace_back\s*\(\s*r->getParameterID\(\)/.test(src)) for (const id of ids) map[id] = id;
  if (/rhythmPos\s*\(k\)/.test(src)) for (const id of ids) if (id.startsWith("rhythm")) map[id] = id;
  return map;
}

const PANEL_PLUGINS = [
  { panel: "delay", plugin: "overlay_delay", previewOnly: ["wow", "flutter", "duckKey"] },
  { panel: "lofi", plugin: "overlay_retro_color", previewOnly: [] as string[] },
  { panel: "modulator", plugin: "overlay_modulator", previewOnly: [] as string[] },
  { panel: "master", plugin: "overlay_master", previewOnly: [] as string[] },
];

describe.each(PANEL_PLUGINS)("panel map: $panel <- $plugin", ({ panel, plugin, previewOnly }) => {
  const map = hostMap(plugin);
  const { ids, choices } = nativeLayout(plugin);
  const schema = panels[panel].schema;

  it("the editor names this panel", () => {
    expect(read(`plugins/${plugin}/Source/PluginEditor.cpp`)).toMatch(new RegExp(`cfg\\.panel\\s*=\\s*"${panel}"`));
  });

  it("every mapped key exists in the panel schema and every target id exists in the plugin", () => {
    expect(Object.keys(map).length).toBeGreaterThan(10);
    for (const [key, id] of Object.entries(map)) {
      expect(schema[key], `panel key "${key}"`).toBeDefined();
      expect(ids.has(id), `param id "${id}" (for key "${key}")`).toBe(true);
    }
  });

  it("schema keys the host leaves unmapped are exactly the known preview-only ones", () => {
    const unmapped = Object.keys(schema).filter((k) => !(k in map)).sort();
    expect(unmapped).toEqual([...previewOnly].sort());
  });

  it("panel option lists have the plugin's choice counts", () => {
    let compared = 0;
    for (const [key, id] of Object.entries(map)) {
      const opts = schema[key]?.spec?.options;
      const n = choices.get(id);
      if (opts && n !== undefined) { expect(opts.length, `options of "${key}" vs native "${id}"`).toBe(n); compared++; }
    }
    expect(compared, "choice lists compared").toBeGreaterThanOrEqual(4);
  });
});

describe("modulator curves", () => {
  it("the panel's default curves and rate list are the plugin's", async () => {
    const { SHAPER_DEFAULT_CURVES, SHAPER_RATES } = await import("../console-ui/panels/ModulatorPanel");
    const engine = read("plugins/overlay_modulator/Source/ShaperEngine.h");
    const rates = [.../rateNames\(\)[\s\S]*?StringArray n \{([^}]*)\}/.exec(engine)![1].matchAll(/"([^"]*)"/g)].map((m) => m[1]);
    expect([...SHAPER_RATES]).toEqual(rates);
    const body = /defaultCurveText[\s\S]*?switch \(kind\)([\s\S]*?)\n\s*\}\n/.exec(engine)![1];
    const cases: Record<string, string> = {};
    let pending: string[] = [];
    for (const line of body.split("\n")) {
      const c = [...line.matchAll(/case (\w+):|default:/g)].map((m) => m[1] ?? "default");
      pending.push(...c);
      const r = /return "([^"]+)"/.exec(line);
      if (r) { for (const k of pending) cases[k] = r[1]; pending = []; }
    }
    for (const [k, v] of Object.entries(SHAPER_DEFAULT_CURVES)) expect(cases[k] ?? cases.default, k).toBe(v);
  });

  it("setExtra carries (key, value) and the Modulator editor handles the curve key", () => {
    expect(nativeFunctions().get("setExtra")?.maxArg).toBe(1);
    const ed = read("plugins/overlay_modulator/Source/PluginEditor.cpp");
    expect(ed).toMatch(/cfg\.getExtra\s*=/);
    expect(ed).toMatch(/key != "curve"/);
    expect(ed).toMatch(/value\["shaper"\][\s\S]*value\["text"\]/);
  });
});

describe("custom labels", () => {
  it("the short topology captions line up with the native Style choices", () => {
    expect(DELAY_TOPO_LABELS.length).toBe(nativeLayout("overlay_delay").choices.get("style"));
  });
});
