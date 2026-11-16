// Channel utilities: the single mono-downmix used by analysis, render and
// orchestration. Float32Array in/out (rendering precision); analysis stages
// that need Float64 convert at their boundary.
export function monoAverage(channels: Float32Array[]): Float32Array {
  const n = channels[0]?.length ?? 0;
  const out = new Float32Array(n);
  for (const ch of channels) for (let i = 0; i < n; i++) out[i] += ch[i];
  if (channels.length > 1) for (let i = 0; i < n; i++) out[i] /= channels.length;
  return out;
}
