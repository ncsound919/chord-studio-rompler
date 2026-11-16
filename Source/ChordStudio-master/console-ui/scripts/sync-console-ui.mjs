#!/usr/bin/env node
// Copies packages/console-ui/src into each consumer's source tree so every repo
// (overlay-fx is its own git repo) still builds standalone.
//   node scripts/sync-console-ui.mjs          write copies
//   node scripts/sync-console-ui.mjs --check  exit 1 if any copy has drifted (CI)
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const src = join(root, "src");
const check = process.argv.includes("--check");
const cfg = JSON.parse(readFileSync(join(root, "console-ui.sync.json"), "utf8"));

function walk(dir) {
  return readdirSync(dir).flatMap((n) => {
    const p = join(dir, n);
    if (statSync(p).isDirectory()) return n === "test" ? [] : walk(p);
    return /\.(ts|tsx|css)$/.test(n) && !/\.test\.tsx?$/.test(n) ? [p] : [];
  });
}

const header = (file) => {
  const note = "GENERATED from console-ui — edit there, then run `npm run sync`.";
  return file.endsWith(".css") ? `/* ${note} */\n` : `// ${note}\n`;
};

// The repo sets `* text=auto`, so a Windows checkout has CRLF while the
// canonical copies are LF. Normalise everything to LF before hashing,
// comparing and writing, or `--check` false-positives on Windows.
const lf = (s) => s.replace(/\r\n/g, "\n");

const files = walk(src).sort();
const digest = createHash("sha256");
for (const f of files) digest.update(relative(src, f)).update(lf(readFileSync(f, "utf8")));
const hash = digest.digest("hex").slice(0, 16);

let drift = 0;
for (const t of cfg.targets) {
  if (t.enabled === false) { console.log(`skip  ${t.name} (disabled)`); continue; }
  // A target in its own git repo is absent from this repo's CI
  // checkout; its copy is checked there. Locally, where it exists, it is synced.
  // `plugins/overlay-fx` is a gitlink, so a checkout can leave an EMPTY
  // directory behind; treat that as "not checked out" too, or every copy would
  // be reported missing.
  const repoDir = t.repo ? resolve(root, t.repo) : null;
  const repoPresent = repoDir !== null && existsSync(repoDir) && readdirSync(repoDir).length > 0;
  if (t.repo && !repoPresent) { console.log(`skip  ${t.name} (separate repo, not checked out)`); continue; }
  const dest = resolve(root, t.dest);
  for (const f of files) {
    const out = join(dest, relative(src, f));
    const body = header(f) + lf(readFileSync(f, "utf8"));
    if (check) {
      const actual = existsSync(out) ? lf(readFileSync(out, "utf8")) : null;
      if (actual !== body) { console.error(`drift ${t.name}: ${relative(dest, out)}`); drift++; }
      continue;
    }
    mkdirSync(dirname(out), { recursive: true });
    writeFileSync(out, body);
  }
  const versionBody = `${hash}\n`;
  const versionFile = join(dest, "VERSION");
  if (check) {
    const actualVersion = existsSync(versionFile) ? lf(readFileSync(versionFile, "utf8")) : null;
    if (actualVersion !== versionBody) { console.error(`drift ${t.name}: VERSION`); drift++; }
  } else {
    writeFileSync(versionFile, versionBody);
    console.log(`sync  ${t.name} → ${relative(root, dest)} (${files.length} files, ${hash})`);
  }
}
if (check && drift) { console.error(`${drift} file(s) out of sync — run npm run sync`); process.exit(1); }
if (check) console.log("console-ui copies are in sync");
