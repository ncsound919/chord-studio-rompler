import type { DrumPadState } from "../types";

export const DRUM_BANKS = ["A", "B", "C", "D", "E", "F", "G", "H"] as const;
export const PADS_PER_BANK = 16;

/** Filter shapes the per-pad sampler filter offers, indexed by csFilterShape. */
export const DRUM_FILTER_SHAPES = [
  "Off",
  "LP 2-pole",
  "LP 4-pole",
  "BP",
  "HP",
  "Band-reject",
] as const;

export function padIndex(bank: number, slot: number): number {
  return bank * PADS_PER_BANK + slot;
}

export function bankOf(pad: number): number {
  return Math.floor(pad / PADS_PER_BANK);
}

/**
 * Largest sample accepted for upload, in bytes of the original file.
 *
 * The file is base64-encoded into a JS string (4/3 expansion), copied across the
 * bridge as a string, then decoded natively into a MemoryOutputStream on the
 * JUCE *message* thread. A 500 MB drop therefore cost well over a gigabyte of
 * resident memory and froze the UI. Drum one-shots do not need to be large.
 */
export const MAX_SAMPLE_UPLOAD_BYTES = 48 * 1024 * 1024;

export function isWithinUploadLimit(file: File): boolean {
  return file.size <= MAX_SAMPLE_UPLOAD_BYTES;
}

/** Base64-encodes a dropped/selected file for the native upload bridge. */
export async function fileToBase64(file: File): Promise<string> {
  if (!isWithinUploadLimit(file)) {
    throw new Error(
      `${file.name} is ${(file.size / (1024 * 1024)).toFixed(1)} MB; the limit is ` +
        `${MAX_SAMPLE_UPLOAD_BYTES / (1024 * 1024)} MB`,
    );
  }

  const bytes = new Uint8Array(await file.arrayBuffer());
  let binary = "";
  const chunk = 0x8000;

  for (let i = 0; i < bytes.length; i += chunk) {
    const end = Math.min(bytes.length, i + chunk);
    let piece = "";

    for (let j = i; j < end; j++) piece += String.fromCharCode(bytes[j]);

    binary += piece;
  }

  return btoa(binary);
}

export function padCaption(pad: DrumPadState | undefined, slot: number): string {
  if (!pad) return String(slot + 1);
  if (pad.sample) return pad.sample;
  return `#${pad.note}`;
}

export function isAudioFile(file: File): boolean {
  if (file.type.startsWith("audio/")) return true;
  return /\.(wav|aif|aiff|flac|ogg|mp3)$/i.test(file.name);
}

/** "1, 5" -> [1, 5, 0, 0]: four 1-based pad slots (MPC simult/mute targets), 0 = empty. */
export function parsePadTargets(text: string): number[] {
  const pads = text
    .split(/[\s,]+/)
    .map((t) => Number(t))
    .filter((n) => Number.isInteger(n) && n >= 1 && n <= 128)
    .slice(0, 4);

  return [...pads, 0, 0, 0, 0].slice(0, 4);
}

/** [1, 5, 0, 0] -> "1, 5". */
export function formatPadTargets(targets: number[] | undefined): string {
  return (targets ?? []).filter((t) => t > 0).join(", ");
}
