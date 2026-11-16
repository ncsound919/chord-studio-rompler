// Imports the MIT-licensed danigb/music-scale dictionary into ChordStudio's
// CSV format (id,name,0;2;4;5;7;9;11). Run: node scripts/import-scales.mjs
import { writeFileSync, mkdirSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const SOURCE =
  "https://raw.githubusercontent.com/danigb/music-scale/master/dict/scales.json";

const MAJOR = { 1: 0, 2: 2, 3: 4, 4: 5, 5: 7, 6: 9, 7: 11 };

function tokenToSemitone(token) {
  const degree = token[0];
  const mod = token.slice(1);
  if (!(degree in MAJOR)) return null;
  let semi = MAJOR[degree];
  if (mod === "b" || mod === "d") semi -= 1;
  else if (mod === "#" || mod === "A") semi += 1;
  return ((semi % 12) + 12) % 12;
}

function slug(name) {
  return name
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^-+|-+$/g, "");
}

const res = await fetch(SOURCE);
if (!res.ok) {
  console.error(`Failed to fetch ${SOURCE}: ${res.status}`);
  process.exit(1);
}

const dict = await res.json();
const rows = ["# Imported from danigb/music-scale (MIT). id,name,semitones"];

for (const [name, spec] of Object.entries(dict)) {
  const semis = [
    ...new Set(
      spec
        .trim()
        .split(/\s+/)
        .map(tokenToSemitone)
        .filter((v) => v !== null),
    ),
  ].sort((a, b) => a - b);

  if (semis.length < 3) continue;
  rows.push(`${slug(name)},${name},${semis.join(";")}`);
}

const out = resolve(dirname(fileURLToPath(import.meta.url)), "../data/scales.csv");
mkdirSync(dirname(out), { recursive: true });
writeFileSync(out, rows.join("\n") + "\n", "utf8");

console.log(`Wrote ${rows.length - 1} scales to ${out}`);
