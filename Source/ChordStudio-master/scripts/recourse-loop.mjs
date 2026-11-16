// recourse-loop.mjs — headless recursive loop between ChordStudio and Recourse.
//
// The in-app RatingPanel is the human loop (ears decide). This script is the
// batch leg: seed variations, pull Elo-ranked parents, evolve children, and
// analyse the ledger to guide ChordEngine defaults. It never fabricates human
// taste: synthetic auto-ratings are labelled origin `synthetic-heuristic` +
// tag `synthetic` and use a diversity proxy (distinct knob regions explore
// more of the space), never a claim about musical quality.
//
// Run: node scripts/recourse-loop.mjs <command> [options]
//   status                          check Recourse reachability + ledger head
//   standings [--source s]          top Elo standings
//   suggest [--source s] [--count n]  ranked parents for the next generation
//   seed [--source s] [--count n]   register random v2 variations (no votes)
//   auto [--source s] [--rounds n]  synthetic bootstrap rounds (labelled)
//   analyze [--source s]            ledger stats -> EngineSettings guidance
//
// Env: RECOURSE_URL (default http://127.0.0.1:3050)
//      RECOURSE_SECRET (optional; sent as X-Api-Secret)
//      CHORDSTUDIO_RECOURSE_URL / CHORDSTUDIO_RECOURSE_SECRET also honoured.

const BASE =
  process.env.RECOURSE_URL ||
  process.env.CHORDSTUDIO_RECOURSE_URL ||
  "http://127.0.0.1:3050";
const SECRET = process.env.RECOURSE_SECRET || process.env.CHORDSTUDIO_RECOURSE_SECRET || "";
const SOURCE_DEFAULT = "chordstudio";

function headers() {
  const h = { "Content-Type": "application/json", Accept: "application/json" };
  if (SECRET) h["X-Api-Secret"] = SECRET.trim();
  return h;
}

async function api(path, init) {
  const res = await fetch(`${BASE}${path}`, {
    ...init,
    headers: { ...headers(), ...init?.headers },
  });
  const text = await res.text();
  let data = null;
  try {
    data = text ? JSON.parse(text) : null;
  } catch {
    throw new Error(`bad response (${res.status}) from ${path}`);
  }
  if (!res.ok) throw new Error(data?.error ?? `HTTP ${res.status} from ${path}`);
  return data;
}

// --- evolution operator (mirrors webui/src/lib/evolve.ts) ---
function mulberry32(seed) {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}
const SCALES = ["major", "minor", "dorian", "mixolydian", "lydian", "phrygian"];
const STYLES = ["isley", "steely", "gospel", "modal", "pop"];
const WRITERS = ["isley", "steely", "beatles", "motown"];
const pick = (rng, arr) => arr[Math.floor(rng() * arr.length)];

function randomSettings(rng) {
  return {
    schema: "chordstudio.v2",
    keyPc: Math.floor(rng() * 12),
    scale: pick(rng, SCALES),
    styleId: pick(rng, STYLES),
    writerId: pick(rng, WRITERS),
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: {
      density: +(rng().toFixed(2)),
      sustain: +(rng().toFixed(2)),
      strum: +(rng().toFixed(2)),
      swing: +((rng() * 2 - 1).toFixed(2)),
      humanize: 0,
    },
    complexity: 1 + Math.floor(rng() * 3),
    reharm: Math.floor(rng() * 4),
    sections: rng() < 0.5 ? 0 : 1 + Math.floor(rng() * 4),
    barsPerSection: rng() < 0.5 ? 0 : 2 + Math.floor(rng() * 6),
    tempo: 70 + Math.floor(rng() * 81),
  };
}

function evolve(parent, seed, rate = 0.3) {
  const rng = mulberry32(seed);
  const roll = () => rng() < rate;
  const next = { ...parent, groove: { ...parent.groove } };
  if (roll()) next.keyPc = Math.floor(rng() * 12);
  if (roll()) next.scale = pick(rng, SCALES);
  if (roll()) {
    next.styleId = pick(rng, STYLES);
    next.styleWeights = {};
  }
  if (roll()) {
    next.writerId = pick(rng, WRITERS);
    next.writerWeights = {};
  }
  if (roll()) next.complexity = 1 + Math.floor(rng() * 3);
  if (roll()) next.reharm = Math.floor(rng() * 4);
  if (roll()) next.tempo = 70 + Math.floor(rng() * 81);
  if (roll()) next.sections = rng() < 0.5 ? 0 : 1 + Math.floor(rng() * 4);
  if (roll()) next.barsPerSection = rng() < 0.5 ? 0 : 2 + Math.floor(rng() * 6);
  return next;
}

/**
 * SYNTHETIC diversity proxy — counts how many knob regions differ. Higher =
 * more exploratory, not better-sounding. Only used to bootstrap ledger
 * coverage before humans rate; labelled as synthetic in every record.
 */
function diversityProxy(a, b) {
  let d = 0;
  for (const k of ["scale", "styleId", "writerId", "complexity", "reharm"]) {
    if (a.params?.[k] !== b.params?.[k]) d++;
  }
  if (Math.abs((a.params?.tempo ?? 0) - (b.params?.tempo ?? 0)) > 10) d++;
  if (Math.abs((a.params?.keyPc ?? 0) - (b.params?.keyPc ?? 0)) > 3) d++;
  return d;
}

function args() {
  const out = { _: [] };
  for (let i = 2; i < process.argv.length; i++) {
    const t = process.argv[i];
    if (t.startsWith("--")) {
      const [k, v] = t.slice(2).split("=");
      out[k] = v ?? process.argv[++i] ?? true;
    } else out._.push(t);
  }
  return out;
}

const a = args();
const cmd = a._[0] || "status";
const source = a.source || SOURCE_DEFAULT;

if (a.help === true || a.h === true || cmd === "help") {
  console.log(`recourse-loop.mjs — headless ChordStudio <-> Recourse loop
Usage: node scripts/recourse-loop.mjs <command> [--source s] [--count n] [--rounds n] [--seed n]
  status | standings | suggest | seed | auto | analyze
Env: RECOURSE_URL (default http://127.0.0.1:3050), RECOURSE_SECRET`);
  process.exit(0);
}

try {
  if (cmd === "status") {
    const ledger = await api("/api/recourse/rating/ledger");
    console.log(`recourse online: ${BASE}`);
    console.log(`ledger valid=${ledger.valid} records=${ledger.records} head=${ledger.head}`);
  } else if (cmd === "standings") {
    const data = await api(`/api/recourse/rating/standings?source=${encodeURIComponent(source)}`);
    for (const s of data.standings.slice(0, 12)) {
      console.log(`${s.elo.toFixed(0).padStart(4)}  ${s.wins}W/${s.losses}L  ${(s.winRate * 100).toFixed(0)}%  ${s.label ?? s.paramHash}`);
    }
    console.log(`(${data.count} rated variations, system ${data.ratingSystem})`);
  } else if (cmd === "suggest") {
    const count = Number(a.count || 8);
    const data = await api(
      `/api/recourse/rating/suggest?source=${encodeURIComponent(source)}&count=${count}`,
    );
    console.log(`coldStart=${data.coldStart} count=${data.count}`);
    console.log(JSON.stringify(data.suggestions, null, 2));
  } else if (cmd === "seed") {
    const count = Number(a.count || 8);
    const rng = mulberry32(Number(a.seed || Date.now() % 100000));
    for (let i = 0; i < count; i++) {
      const params = randomSettings(rng);
      const res = await api("/api/recourse/rating/variation", {
        method: "POST",
        body: JSON.stringify({
          source,
          params,
          label: `${params.scale}/${params.styleId}/${params.tempo}bpm`,
          generation: 0,
          origin: "seed",
        }),
      });
      console.log(`seeded ${res.variation.paramHash} ${res.variation.label ?? ""}`);
    }
  } else if (cmd === "auto") {
    // Synthetic bootstrap: evolve from ranked parents, vote by diversity proxy.
    // Every record carries origin synthetic-heuristic + tag synthetic.
    const rounds = Math.min(50, Math.max(1, Number(a.rounds || 5)));
    const sessionId = `chordstudio-headless-${Date.now()}`;
    for (let i = 0; i < rounds; i++) {
      const sug = await api(
        `/api/recourse/rating/suggest?source=${encodeURIComponent(source)}&count=8`,
      );
      const parents = sug.suggestions.length >= 2 ? sug.suggestions : null;
      const rng = mulberry32(Date.now() % 100000 + i * 7919);
      const mk = (p) =>
        p
          ? evolve(p.params, Date.now() % 100000 + i * 131 + Math.floor(rng() * 1000))
          : randomSettings(rng);
      const pa = mk(parents?.[0]);
      let pb = mk(parents?.[1] ?? parents?.[0]);
      if (JSON.stringify(pa) === JSON.stringify(pb)) pb = { ...pb, tempo: pb.tempo + 7 };
      // Diversity proxy needs variation records; use ephemeral comparison only
      // to pick the more exploratory child, then record ONE pair.
      const dA = parents ? diversityProxy({ params: pa }, parents[0]) : 1;
      const dB = parents ? diversityProxy({ params: pb }, parents[0]) : 1;
      if (dA === dB) {
        console.log(`round ${i}: identical diversity — skipped, no fake vote`);
        continue;
      }
      const winner = dA > dB ? "A" : "B";
      const res = await api("/api/recourse/rating/pair", {
        method: "POST",
        body: JSON.stringify({
          source,
          a: { source, params: pa, generation: i + 1, origin: "synthetic-heuristic" },
          b: { source, params: pb, generation: i + 1, origin: "synthetic-heuristic" },
          winner,
          confidence: 1,
          sessionId,
          dimensions: { tags: ["synthetic"], note: `diversity proxy ${dA} vs ${dB}` },
        }),
      });
      console.log(`round ${i}: diversity ${dA} vs ${dB} -> ${winner} saved (${res.a?.elo?.toFixed(0)} vs ${res.b?.elo?.toFixed(0)})`);
    }
  } else if (cmd === "analyze") {
    const [st, sug] = await Promise.all([
      api(`/api/recourse/rating/standings?source=${encodeURIComponent(source)}`),
      api(`/api/recourse/rating/suggest?source=${encodeURIComponent(source)}&count=20`),
    ]);
    const wins = new Map();
    const bump = (key, won) => {
      const e = wins.get(key) || { w: 0, n: 0 };
      e.n++;
      if (won) e.w++;
      wins.set(key, e);
    };
    for (const s of st.standings) {
      const p = sug.suggestions.find((x) => x.paramHash === s.paramHash)?.params || {};
      if (p.styleId) bump(`style:${p.styleId}`, s.winRate > 0.5);
      if (p.scale) bump(`scale:${p.scale}`, s.winRate > 0.5);
      if (p.complexity !== undefined) bump(`complexity:${p.complexity}`, s.winRate > 0.5);
    }
    console.log(`rated variations: ${st.count}`);
    const rows = [...wins.entries()]
      .map(([k, v]) => ({ k, win: ((v.w / v.n) * 100).toFixed(0), n: v.n }))
      .sort((x, y) => y.n - x.n);
    for (const r of rows) console.log(`${r.k.padEnd(18)} win~${r.win}% over ${r.n}`);
    console.log("\nGuidance: treat regions with n<5 as unexplored, not bad. Feed winners back as evolve parents via `suggest`.");
  } else {
    console.error(`unknown command: ${cmd}`);
    process.exit(1);
  }
} catch (err) {
  console.error(`recourse unreachable at ${BASE}: ${err.message}`);
  console.error("Start Recourse first (npm run dev in C:\\Users\\User\\Downloads\\recourse) or set RECOURSE_URL.");
  process.exit(1);
}
