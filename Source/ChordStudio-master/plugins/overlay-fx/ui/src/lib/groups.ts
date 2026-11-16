import type { ParamDef } from "../types";

/** Native group names differ per plugin ("EQ" on the strip, "Equalizer" on
 *  Master). Match what WebEditorBase actually sends, not a name typed here. */
export function isEqGroup(group: string | null | undefined): boolean {
  return group === "EQ" || group === "Equalizer";
}

/** Explicit bypass switch per plugin + group. Never "the first bool in the
 *  group": on the channel strip that flipped hpfOn / dynPreEq / mono instead
 *  of bypassing the module. Groups without a real bypass get no chip toggle. */
const BYPASS: Record<string, Record<string, string>> = {
  channel_strip: { EQ: "eqOn", Dynamics: "compOn", Saturation: "satOn" },
  master: {
    Equalizer: "eqOn", EQ: "eqOn", Saturation: "satOn", Dynamics: "dynOn",
    "Dynamic EQ": "deqOn", "Dyn EQ": "deqOn", Imager: "imgOn", Maximizer: "maxOn", Dither: "ditherOn",
  },
  modulator: {
    Ring: "ringOn", Filter: "fmodOn", Chorus: "chorusOn", Flanger: "flangerOn",
    Phaser: "phaserOn", Tremolo: "tremOn", Pan: "panOn", Rotary: "rotaryOn",
  },
  retro_color: {
    Noise: "noiseOn", Wobble: "wobbleOn", Distort: "distortOn", Digital: "digitalOn",
    Space: "spaceOn", Magnetic: "magneticOn",
  },
};

export function bypassParam(plugin: string | undefined, group: string, params: ParamDef[]): ParamDef | undefined {
  const id = plugin ? BYPASS[plugin]?.[group] : undefined;
  return id ? params.find((p) => p.id === id && p.type === "bool") : undefined;
}
