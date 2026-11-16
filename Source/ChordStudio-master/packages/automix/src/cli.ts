#!/usr/bin/env node
// CLI: automix stems/*.wav --bpm 140 --profile guru [--target -9] [--out dir]
// Reads one WAV per stem (file name = track id), writes mix.wav, plan.json.
// --overlay also writes overlay-session.json (calibrated Overlay FX mapping) + IR wavs.
import { readFile, writeFile, mkdir } from "node:fs/promises";
import { basename, dirname, extname, join } from "node:path";
import { automix } from "./engine/automix.js";
import { serializeMixPlan } from "./plan/schema.js";
import { readWav, writeWav } from "./io/wav.js";
import { renderMix } from "./render/mix.js";
import { mapToOverlay, serializeOverlaySession } from "./adapters/overlay/overlay.js";

function arg(flag: string, fallback?: string): string | undefined {
  const i = process.argv.indexOf(flag);
  if (i < 0) return fallback;
  return process.argv[i + 1] ?? fallback;
}

async function main(): Promise<void> {
  const raw = process.argv.slice(2);
  const files: string[] = [];
  for (let i = 0; i < raw.length; i++) {
    if (raw[i] === "--overlay") continue;
    if (raw[i] === "--bpm" || raw[i] === "--profile" || raw[i] === "--target" || raw[i] === "--out") {
      i++; // skip the flag's value
      continue;
    }
    if (raw[i].startsWith("--")) {
      console.error(`unknown flag ${raw[i]}`);
      process.exit(1);
    }
    files.push(raw[i]);
  }
  const bpm = Number(arg("--bpm", "120"));
  const profile = arg("--profile", "guru") ?? "guru";
  const target = Number(arg("--target", "-9"));
  const outDir = arg("--out", "automix-out") ?? "automix-out";
  if (files.length === 0 || !Number.isFinite(bpm)) {
    console.error("usage: automix <stems...wav> --bpm 140 [--profile guru] [--target -9] [--out dir] [--overlay]");
    process.exit(1);
  }
  const tracks = [];
  let sampleRate = 0;
  for (const f of files) {
    const raw = await readFile(f);
    const wav = readWav(new Uint8Array(raw.buffer, raw.byteOffset, raw.byteLength));
    if (sampleRate === 0) sampleRate = wav.sampleRate;
    if (wav.sampleRate !== sampleRate) throw new Error(`sample-rate mismatch in ${f}`);
    tracks.push({
      id: basename(f, extname(f)),
      name: basename(f, extname(f)),
      channels: wav.channels,
      sampleRate: wav.sampleRate,
    });
  }
  const { plan, report } = automix({ tracks, bpm, sampleRate }, { profile, masterTargetLufs: target });
  const sources = new Map(tracks.map((t) => [t.id, t.channels] as [string, Float32Array[]]));
  const { mix } = renderMix(plan, sources, sampleRate);
  await mkdir(outDir, { recursive: true });
  await writeFile(join(outDir, "mix.wav"), writeWav([mix[0], mix[1]], sampleRate));
  await writeFile(join(outDir, "plan.json"), serializeMixPlan(plan));
  await writeFile(join(outDir, "report.json"), JSON.stringify(report, null, 2));
  if (process.argv.includes("--overlay")) {
    // --out/ir is for auditioning the IR without a host; the host ignores it and
    // writes its own copy beside the project, then rewrites irPath to match.
    const session = mapToOverlay({ plan, report }, sources);
    await mkdir(join(outDir, "ir"), { recursive: true });
    for (const f of session.files) await writeFile(join(outDir, "ir", f.path), writeWav(f.channels, f.sampleRate));
    // The host's wire form: `channels` becomes the channel count beside the 16-bit `pcm16` audio.
    await writeFile(join(outDir, "overlay-session.json"), serializeOverlaySession(session, 2));
    console.log(`overlay: ${session.gaps.length} gap(s), ${session.approximations.length} approximation(s) -> overlay-session.json`);
  }
  console.log(`mix ${report.mixLufs.toFixed(2)} LUFS, TP ${report.mixTruePeakDbtp.toFixed(2)} dBTP -> ${dirname(join(outDir, "x"))}`);
}

void main().catch((e: unknown) => {
  console.error(e instanceof Error ? e.message : e);
  process.exit(1);
});
