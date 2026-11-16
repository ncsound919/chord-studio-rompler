// Minimal WAV I/O: 16-bit PCM + 32-bit float read, 32-bit float write.
// Mono or interleaved stereo+; deterministic.
export interface WavData {
  channels: Float32Array[];
  sampleRate: number;
}

function readAscii(view: DataView, offset: number, len: number): string {
  let s = "";
  for (let i = 0; i < len; i++) s += String.fromCharCode(view.getUint8(offset + i));
  return s;
}

export function readWav(bytes: Uint8Array): WavData {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (readAscii(view, 0, 4) !== "RIFF" || readAscii(view, 8, 4) !== "WAVE") {
    throw new Error("not a WAV file");
  }
  let fmtAudio = 1;
  let numCh = 1;
  let fs = 44100;
  let bits = 16;
  let dataOff = -1;
  let dataLen = 0;
  let off = 12;
  while (off + 8 <= view.byteLength) {
    const id = readAscii(view, off, 4);
    const size = view.getUint32(off + 4, true);
    if (id === "fmt ") {
      fmtAudio = view.getUint16(off + 8, true);
      numCh = view.getUint16(off + 10, true);
      fs = view.getUint32(off + 12, true);
      bits = view.getUint16(off + 22, true);
    } else if (id === "data") {
      dataOff = off + 8;
      dataLen = size;
      break;
    }
    off += 8 + size + (size % 2);
  }
  if (dataOff < 0) throw new Error("WAV has no data chunk");
  const bytesPerSample = bits / 8;
  // Clamp to bytes actually present: a truncated file must error, not
  // over-read into a RangeError deep in DataView.
  const available = view.byteLength - dataOff;
  if (available < 0) throw new Error("WAV data chunk extends past end of file");
  const declared = Math.floor(dataLen / (bytesPerSample * numCh));
  const frames = Math.floor(available / (bytesPerSample * numCh));
  if (frames < declared) throw new Error("WAV data chunk is truncated");
  const channels: Float32Array[] = Array.from({ length: numCh }, () => new Float32Array(frames));
  for (let f = 0; f < frames; f++) {
    for (let c = 0; c < numCh; c++) {
      const o = dataOff + (f * numCh + c) * bytesPerSample;
      let v: number;
      if (fmtAudio === 3 && bits === 32) v = view.getFloat32(o, true);
      else if (fmtAudio === 1 && bits === 16) v = view.getInt16(o, true) / 32768;
      else if (fmtAudio === 1 && bits === 24) {
        const b0 = view.getUint8(o);
        const b1 = view.getUint8(o + 1);
        const b2 = view.getInt8(o + 2);
        v = (b2 * 65536 + b1 * 256 + b0) / 8388608;
      } else throw new Error(`unsupported WAV format (${fmtAudio}, ${bits}-bit)`);
      channels[c][f] = v;
    }
  }
  return { channels, sampleRate: fs };
}

// ---------------------------------------------------------------------------------------------
// PCM16 payloads, for carrying an impulse response inside a JSON session document.
//
// The host that consumes the session needs the audio itself, not just a path: it
// has no way to know where "ir/plate.wav" was meant to point. 16-bit is the
// right width here — an IR is a decaying tail, so 96 dB of SNR is far more than
// convolution accuracy needs, and it halves the base64 the host has to parse.

const toBase64 = (bytes: Uint8Array): string => {
  const CHUNK = 0x8000; // String.fromCharCode.apply blows the arg limit past this
  let out = "";
  for (let i = 0; i < bytes.length; i += CHUNK) {
    out += String.fromCharCode(...bytes.subarray(i, i + CHUNK));
  }
  return btoa(out);
};

const fromBase64 = (text: string): Uint8Array => {
  const bin = atob(text);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
};

/** Interleaved signed 16-bit little-endian PCM, as base64. Clamps rather than wraps. */
export function encodePcm16Base64(channels: Float32Array[]): string {
  const numCh = channels.length;
  const frames = channels[0]?.length ?? 0;
  const bytes = new Uint8Array(frames * numCh * 2);
  const view = new DataView(bytes.buffer);
  let o = 0;
  for (let f = 0; f < frames; f++) {
    for (let c = 0; c < numCh; c++) {
      // −32768..32767, so a full-scale +1.0 does not wrap to −32768.
      view.setInt16(o, Math.max(-32768, Math.min(32767, Math.round(channels[c][f] * 32767))), true);
      o += 2;
    }
  }
  return toBase64(bytes);
}

/** Inverse of {@link encodePcm16Base64}. `numChannels` is not carried in the payload. */
export function decodePcm16Base64(text: string, numChannels: number): Float32Array[] {
  const bytes = fromBase64(text);
  if (numChannels <= 0) throw new Error("PCM16 payload needs at least one channel");
  if (bytes.length % (2 * numChannels) !== 0) {
    throw new Error(`PCM16 payload is ${bytes.length} bytes, not a whole number of ${numChannels}-channel frames`);
  }
  const frames = bytes.length / (2 * numChannels);
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const channels: Float32Array[] = Array.from({ length: numChannels }, () => new Float32Array(frames));
  let o = 0;
  for (let f = 0; f < frames; f++) {
    for (let c = 0; c < numChannels; c++) {
      channels[c][f] = view.getInt16(o, true) / 32768;
      o += 2;
    }
  }
  return channels;
}

export function writeWav(channels: Float32Array[], sampleRate: number): Uint8Array {
  const numCh = channels.length;
  const frames = channels[0]?.length ?? 0;
  const header = 44;
  const out = new Uint8Array(header + frames * numCh * 4);
  const view = new DataView(out.buffer);
  const ascii = (o: number, s: string) => {
    for (let i = 0; i < s.length; i++) view.setUint8(o + i, s.charCodeAt(i));
  };
  ascii(0, "RIFF");
  view.setUint32(4, 36 + frames * numCh * 4, true);
  ascii(8, "WAVE");
  ascii(12, "fmt ");
  view.setUint32(16, 16, true);
  view.setUint16(20, 3, true);
  view.setUint16(22, numCh, true);
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * numCh * 4, true);
  view.setUint16(32, numCh * 4, true);
  view.setUint16(34, 32, true);
  ascii(36, "data");
  view.setUint32(40, frames * numCh * 4, true);
  let o = 44;
  for (let f = 0; f < frames; f++) {
    for (let c = 0; c < numCh; c++) {
      view.setFloat32(o, channels[c][f], true);
      o += 4;
    }
  }
  return out;
}
