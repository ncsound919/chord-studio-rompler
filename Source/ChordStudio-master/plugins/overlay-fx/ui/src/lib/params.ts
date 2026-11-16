import type { ParamDef } from "../types";

export function paramValue(params: ParamDef[], id: string, fallback = 0): number {
  return params.find((p) => p.id === id)?.value ?? fallback;
}

export function paramByRegex(params: ParamDef[], re: RegExp, fallback = 0): number {
  return params.find((p) => re.test(p.id))?.value ?? fallback;
}
