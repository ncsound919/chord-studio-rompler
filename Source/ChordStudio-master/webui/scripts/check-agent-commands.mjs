#!/usr/bin/env node
// Agent-command vocabulary drift check.
//
// The headless command surface (HeadlessBridge) is a deliberately separate
// vocabulary from the WebView routes[] table, because routes[] cannot be reused
// headlessly (155 of its 188 bodies are a zero-arg delegation to a chooser).
// Separate vocabularies drift. This is the guard.
//
// For every command registered in HeadlessBridge, agent-command-map.json must
// say either which routes[] route it reimplements, or that it is new. A row
// pointing at a route that no longer exists, or a command with no row, fails.
//
// Usage:
//   node scripts/check-agent-commands.mjs          # exit 1 on drift
//   node scripts/check-agent-commands.mjs --list   # show both vocabularies

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');

function die(msg) {
  console.error(`agent-commands: ${msg}`);
  process.exit(1);
}

// --- dispatcher commands: every commands.add("id", ...) in HeadlessBridge.cpp
const bridgePath = path.join(repo, 'Source/app/HeadlessBridge.cpp');
if (!fs.existsSync(bridgePath)) die(`missing ${bridgePath}`);
const bridgeSrc = fs.readFileSync(bridgePath, 'utf8');
const commandIds = [...bridgeSrc.matchAll(/commands\.add\s*\(\s*"([A-Za-z0-9_.]+)"/g)].map((m) => m[1]);
if (commandIds.length === 0) die('no commands.add("id", ...) found in HeadlessBridge.cpp');
const dupes = commandIds.filter((id, i) => commandIds.indexOf(id) !== i);
if (dupes.length) die(`duplicate command ids: ${[...new Set(dupes)].join(', ')}`);

// --- routes[] vocabulary
const routesPath = path.join(repo, 'Source/app/MainComponent_Bridge.cpp');
if (!fs.existsSync(routesPath)) die(`missing ${routesPath}`);
const routesSrc = fs.readFileSync(routesPath, 'utf8');
const table = routesSrc.match(/routes\[\]\s*=\s*\{([\s\S]*?)\n\s*\};/);
if (!table) die('routes[] table not found in MainComponent_Bridge.cpp');
const routeNames = new Set([...table[1].matchAll(/\{\s*"([A-Za-z0-9_]+)"/g)].map((m) => m[1]));

// --- the declared mapping
const mapPath = path.join(repo, 'agent-command-map.json');
if (!fs.existsSync(mapPath)) die(`missing ${mapPath}`);
const mapDoc = JSON.parse(fs.readFileSync(mapPath, 'utf8'));
const map = mapDoc.map ?? {};

const list = process.argv.includes('--list');

const problems = [];

// Every registered command must have a row.
for (const id of commandIds) {
  if (!Object.prototype.hasOwnProperty.call(map, id)) {
    problems.push(`command '${id}' is registered in HeadlessBridge but has no row in agent-command-map.json`);
  }
}

// Every row must either be null (new) or name a route that still exists.
for (const [id, route] of Object.entries(map)) {
  if (route === null) continue;
  if (typeof route !== 'string' || route.length === 0) {
    problems.push(`command '${id}' maps to a non-string value (${JSON.stringify(route)})`);
    continue;
  }
  if (!routeNames.has(route)) {
    problems.push(`command '${id}' maps to route '${route}', which no longer exists in routes[]`);
  }
  if (!commandIds.includes(id)) {
    problems.push(`row '${id}' has no matching command in HeadlessBridge (removed command?)`);
  }
}

// A row may not reference an existing route while registering no command of
// its own; the row check above already catches an unmapped command, so this only
// reports when the row is otherwise valid.
for (const id of Object.keys(map)) {
  if (commandIds.includes(id)) continue;
  const target = map[id];
  if (typeof target !== 'string' || !routeNames.has(target)) continue;
  problems.push(`row '${id}' references a live route '${target}' but registers no command`);
}

if (list) {
  console.log(`routes[] entries            : ${routeNames.size}`);
  console.log(`dispatcher commands        : ${commandIds.length}`);
  console.log(`mapped to an existing route: ${Object.values(map).filter((v) => typeof v === 'string').length}`);
  console.log(`declared new               : ${Object.values(map).filter((v) => v === null).length}`);
  console.log('');
  for (const id of commandIds) {
    const target = map[id];
    const label = target === undefined ? '? UNMAPPED' : target === null ? 'new' : `route: ${target}`;
    console.log(`  ${id.padEnd(28)} ${label}`);
  }
}

if (problems.length) {
  console.error('');
  for (const p of problems) console.error(`  drift: ${p}`);
  console.error(`\nagent-commands: ${problems.length} problem(s). Update agent-command-map.json.`);
  process.exit(1);
}

console.log(`agent-commands: ok (${commandIds.length} commands, ${routeNames.size} routes, no drift)`);
