#!/usr/bin/env python3
"""Validate, convert and catalogue the SCI Drumtraks one-shot EPROM samples.

The archive's `preview/` folder holds WAV rips of the Sequential Circuits
Drumtraks sound EPROMs.  This tool, in order:

1. parses each RIFF/WAVE file itself (no third-party deps), validating the
   container, the `fmt ` chunk, the `data` chunk bounds and the declared
   frame count;
2. decodes the samples and measures peak / RMS / DC offset so the kit
   definition can state what is actually in the file;
3. writes a 32-bit float mono WAV next to the source-derived asset, which is
   the project's internal drum sample format (`cs::Sample::buffer` is float;
   the engine converts on load);
4. emits `kit.json`: pad assignment, provenance (source file, byte offsets,
   SHA-256) and a rejection list with a reason for every unusable file.

No sample is normalised, trimmed, faded or DC-corrected: that would change the
ROM content.  The tool records the measured values instead so a later processor
can decide.

Usage
-----
    python tools/rom_extract_drums.py
    python tools/rom_extract_drums.py --check
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys

DEFAULT_ARCHIVE = r"C:\Users\Asus\Downloads\sounds"
PREVIEW_DIR = "preview"

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSET_DIR = os.path.join(PROJECT_ROOT, "assets", "drums", "sci_drumtraks")
KIT_JSON = os.path.join(ASSET_DIR, "kit.json")

# Pad / note assignment.  Notes in the GM percussion range are used where the
# sound has a GM equivalent; the three sounds with no GM slot (SNAPS, MOUTH,
# talking_drum) get notes above the GM range and are named "Custom".
#   (source file, pad, pad note, pad name)
PAD_MAP = [
    ("SCI_BASS.wav",    0, 36, "Bass Drum"),
    ("SCI_RIM.wav",     1, 37, "Side Stick"),
    ("SCI_SNARE.wav",   2, 38, "Snare"),
    ("CONGSLAP.wav",    3, 39, "Hand Clap"),
    ("SCI_TOM.wav",     4, 41, "Low Floor Tom"),
    ("SCI_HAT.wav",     5, 42, "Closed Hi-Hat"),
    ("SCI_PERC1A.wav",  6, 43, "Perc 1A"),
    ("SCI_PERC1B.wav",  7, 44, "Perc 1B"),
    ("SCI_PERC2A.wav",  8, 45, "Perc 2A"),
    ("SCI_PERC2B.wav",  9, 46, "Perc 2B"),
    ("timpani.wav",    10, 47, "Timpani"),
    ("sci_crash.wav",  11, 49, "Crash"),
    ("sci_ride.wav",   12, 51, "Ride"),
    ("AF_BELL.wav",    13, 53, "Bell"),
    ("AGOGO.wav",      14, 67, "Agogo"),
    ("WOODBLK.wav",    15, 76, "Wood Block"),
    ("SNAPS.wav",      16, 82, "Custom Snap"),
    ("MOUTH.wav",      17, 83, "Custom Mouth"),
    ("talking_drum.wav", 18, 84, "Custom Talking Drum"),
]

# Files a Drumtraks set must have but that we cannot use, if any appear.
SUPPORTED_BITS = {8, 16, 24, 32}
SUPPORTED_FORMATS = {1: "PCM", 3: "IEEE float"}


class WavError(ValueError):
    pass


def read_wav(path: str) -> dict:
    """Minimal RIFF/WAVE parser.  Returns chunks + format + raw data."""
    with open(path, "rb") as f:
        data = f.read()

    if len(data) < 12:
        raise WavError("file is shorter than a RIFF header")
    if data[0:4] != b"RIFF":
        raise WavError(f"missing RIFF magic (got {data[0:4]!r})")
    if data[8:12] != b"WAVE":
        raise WavError(f"missing WAVE form type (got {data[8:12]!r})")

    declared = struct.unpack_from("<I", data, 4)[0] + 8
    if declared != len(data):
        raise WavError(f"RIFF size field says {declared} bytes, file is {len(data)}")

    pos = 12
    fmt = None
    fmt_offset = None
    data_offset = None
    data_size = None
    chunks = []

    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        csize = struct.unpack_from("<I", data, pos + 4)[0]
        body = pos + 8
        end = body + csize

        if end > len(data):
            raise WavError(f"chunk {cid!r} overruns the file "
                           f"(needs {end}, file is {len(data)})")

        # RIFF pads odd-sized chunks to an even boundary.
        advance = csize + (csize & 1)
        chunks.append({"id": cid.decode("latin-1"), "offset": pos, "size": csize})

        if cid == b"fmt ":
            if csize < 16:
                raise WavError("fmt chunk is shorter than 16 bytes")
            fmt_offset = body
            (audio_format, channels, sample_rate, byte_rate,
             block_align, bits) = struct.unpack_from("<HHIIHH", data, body)
            fmt = {
                "audioFormat": audio_format,
                "channels": channels,
                "sampleRate": sample_rate,
                "byteRate": byte_rate,
                "blockAlign": block_align,
                "bitsPerSample": bits,
            }
        elif cid == b"data":
            data_offset = body
            data_size = csize

        pos = body + advance

    if fmt is None:
        raise WavError("no fmt chunk")
    if data_offset is None:
        raise WavError("no data chunk")

    if fmt["audioFormat"] not in SUPPORTED_FORMATS:
        raise WavError(f"unsupported audio format {fmt['audioFormat']} "
                       f"(only PCM/float are handled)")
    if fmt["channels"] < 1:
        raise WavError("zero channels")
    if fmt["sampleRate"] < 1000:
        raise WavError(f"implausible sample rate {fmt['sampleRate']}")
    if fmt["bitsPerSample"] not in SUPPORTED_BITS:
        raise WavError(f"unsupported bit depth {fmt['bitsPerSample']}")
    if fmt["blockAlign"] != fmt["channels"] * fmt["bitsPerSample"] // 8:
        raise WavError("block alignment does not match channels x bit depth")

    frame_bytes = fmt["blockAlign"]
    if data_size % frame_bytes != 0:
        raise WavError(f"data size {data_size} is not a whole number of frames")
    frames = data_size // frame_bytes
    if frames <= 0:
        raise WavError("data chunk is empty")

    return {
        "data": data,
        "fmt": fmt,
        "frames": frames,
        "dataOffset": data_offset,
        "dataSize": data_size,
        "fmtOffset": fmt_offset,
        "chunks": chunks,
    }


def decode_mono(info: dict) -> list[float]:
    """Decode to float in [-1, 1); multi-channel is averaged to mono."""
    fmt = info["fmt"]
    data = info["data"]
    start = info["dataOffset"]
    bits = fmt["bitsPerSample"]
    channels = fmt["channels"]
    frames = info["frames"]
    out = [0.0] * frames

    if fmt["audioFormat"] == 3 and bits == 32:
        for f in range(frames):
            acc = 0.0
            for c in range(channels):
                acc += struct.unpack_from("<f", data, start + (f * channels + c) * 4)[0]
            out[f] = acc / channels
        return out

    if bits == 16:
        for f in range(frames):
            acc = 0
            for c in range(channels):
                acc += struct.unpack_from("<h", data, start + (f * channels + c) * 2)[0]
            out[f] = acc / channels / 32768.0
        return out

    if bits == 8:   # unsigned
        for f in range(frames):
            acc = 0
            for c in range(channels):
                acc += data[start + f * channels + c] - 128
            out[f] = acc / channels / 128.0
        return out

    if bits == 24:
        for f in range(frames):
            acc = 0
            for c in range(channels):
                o = start + (f * channels + c) * 3
                v = data[o] | (data[o + 1] << 8)
                v |= (~0 << 16) if v & 0x8000 else 0
                acc += v
            out[f] = acc / channels / 8388608.0
        return out

    if bits == 32:  # 32-bit PCM
        for f in range(frames):
            acc = 0
            for c in range(channels):
                acc += struct.unpack_from("<i", data, start + (f * channels + c) * 4)[0]
            out[f] = acc / channels / 2147483648.0
        return out

    raise WavError(f"no decoder for {bits}-bit {SUPPORTED_FORMATS[fmt['audioFormat']]}")


def measure(samples: list[float]) -> dict:
    peak = 0.0
    energy = 0.0
    dc = 0.0
    first_nonzero = None
    last_nonzero = None

    for i, s in enumerate(samples):
        a = abs(s)
        peak = max(peak, a)
        energy += s * s
        dc += s
        if a > 1e-6:
            if first_nonzero is None:
                first_nonzero = i
            last_nonzero = i

    n = len(samples)
    return {
        "peak": peak,
        "rms": (energy / n) ** 0.5 if n else 0.0,
        "dcOffset": dc / n if n else 0.0,
        "firstNonZero": first_nonzero,
        "lastNonZero": last_nonzero,
        "clippedSamples": sum(1 for s in samples if abs(s) >= 0.999969),
    }


def write_float_wav(path: str, samples: list[float], sample_rate: int) -> None:
    """32-bit IEEE float, mono.  Lossless for the 16-bit source values.

    A `fact` chunk carries the frame count, as the WAVE spec requires for
    non-PCM formats; some readers reject float WAVs without it.
    """
    payload = bytearray()
    for s in samples:
        payload.extend(struct.pack("<f", s))

    fmt = struct.pack("<HHIIHH", 3, 1, sample_rate, sample_rate * 4, 4, 32)
    fact = struct.pack("<I", len(samples))
    riff_size = 4 + (8 + 16) + (8 + 4) + (8 + len(payload))

    with open(path, "wb") as f:
        f.write(b"RIFF")
        f.write(struct.pack("<I", riff_size))
        f.write(b"WAVE")
        f.write(b"fmt ")
        f.write(struct.pack("<I", 16))
        f.write(fmt)
        f.write(b"fact")
        f.write(struct.pack("<I", 4))
        f.write(fact)
        f.write(b"data")
        f.write(struct.pack("<I", len(payload)))
        f.write(bytes(payload))


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def build(archive: str) -> dict:
    preview = os.path.join(archive, PREVIEW_DIR)
    if not os.path.isdir(preview):
        raise FileNotFoundError(preview)

    entries = []
    rejected = []

    for source_name, pad, pad_note, pad_name in PAD_MAP:
        source_path = os.path.join(preview, source_name)

        if not os.path.exists(source_path):
            rejected.append({"file": source_name, "pad": pad,
                             "reason": "file not present in the preview folder"})
            continue

        try:
            info = read_wav(source_path)
            samples = decode_mono(info)
        except (WavError, struct.error) as exc:
            rejected.append({"file": source_name, "pad": pad, "reason": str(exc)})
            continue

        metrics = measure(samples)
        fmt = info["fmt"]
        out_name = os.path.splitext(source_name)[0] + ".wav"
        out_path = os.path.join(ASSET_DIR, out_name)

        entries.append({
            "pad": pad,
            "padNote": pad_note,
            "padName": pad_name,
            "name": os.path.splitext(source_name)[0],
            "sourceFile": source_name,
            "convertedFile": out_name,
            "sampleRate": fmt["sampleRate"],
            "sourceBits": fmt["bitsPerSample"],
            "sourceChannels": fmt["channels"],
            "sourceFormat": SUPPORTED_FORMATS[fmt["audioFormat"]],
            "frames": info["frames"],
            "durationSeconds": info["frames"] / fmt["sampleRate"],
            "dataOffset": info["dataOffset"],
            "dataBytes": info["dataSize"],
            "sourceSha256": sha256_file(source_path),
            "peak": metrics["peak"],
            "rms": metrics["rms"],
            "dcOffset": metrics["dcOffset"],
            "clippedSamples": metrics["clippedSamples"],
            "_samples": samples,
            "_outPath": out_path,
        })

    return {
        "kit": "SCI Drumtraks (EPROM preview set)",
        "description": ("One-shots ripped from the Sequential Circuits Drumtraks "
                        "sound EPROMs. Native 24 kHz / 16-bit mono; converted to "
                        "32-bit float mono without altering the sample values."),
        "engine": ("cs::DrumEngine::loadSample(pad, juce::File) per entry; "
                   "padNote drives cs::DrumEngine::padForNote."),
        "provenance": {
            "archive": archive,
            "previewFolder": PREVIEW_DIR,
            "format": "RIFF/WAVE, PCM 16-bit mono, 24000 Hz",
        },
        "samples": entries,
        "rejected": rejected,
    }


def strip_private(entry: dict) -> dict:
    return {k: v for k, v in entry.items() if not k.startswith("_")}


def expected_document(result: dict) -> dict:
    return {
        "kit": result["kit"],
        "description": result["description"],
        "engine": result["engine"],
        "provenance": result["provenance"],
        "samples": [strip_private(e) for e in result["samples"]],
        "rejected": result["rejected"],
    }


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--archive", default=DEFAULT_ARCHIVE)
    parser.add_argument("--check", action="store_true",
                        help="verify the generated kit and WAVs are up to date")
    args = parser.parse_args(argv)

    try:
        result = build(args.archive)
    except (FileNotFoundError, WavError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print(f"SCI Drumtraks: {len(result['samples'])} accepted, "
          f"{len(result['rejected'])} rejected")
    print(f"  {'pad':>3} {'note':>4}  {'file':20s} {'frames':>7} {'rate':>6} "
          f"{'bits':>4} {'peak':>7} {'dc':>10}")
    for e in result["samples"]:
        print(f"  {e['pad']:3d} {e['padNote']:4d}  {e['sourceFile']:20s} "
              f"{e['frames']:7d} {e['sampleRate']:6d} {e['sourceBits']:4d} "
              f"{e['peak']:7.4f} {e['dcOffset']:+10.2e}")

    for r in result["rejected"]:
        print(f"  REJECTED {r['file']}: {r['reason']}")

    if args.check:
        ok = True

        if not os.path.exists(KIT_JSON):
            print(f"MISSING {KIT_JSON}")
            return 2

        with open(KIT_JSON, "r", encoding="utf-8") as f:
            on_disk = json.load(f)

        expected = expected_document(result)
        recorded = {e["sourceFile"]: e.get("convertedSha256")
                    for e in on_disk.get("samples", [])}

        for e in on_disk.get("samples", []):
            e.pop("convertedSha256", None)

        if on_disk != expected:
            print("STALE kit.json")
            ok = False

        for e in result["samples"]:
            path = e["_outPath"]

            if not os.path.exists(path):
                print(f"MISSING {path}")
                ok = False
                continue

            actual = sha256_file(path)
            if recorded.get(e["sourceFile"]) != actual:
                print(f"STALE {path}")
                ok = False

        print("kit is current" if ok else "kit is stale")
        return 0 if ok else 2

    os.makedirs(ASSET_DIR, exist_ok=True)

    document = expected_document(result)

    for e, out in zip(document["samples"], result["samples"]):
        write_float_wav(out["_outPath"], out["_samples"], out["sampleRate"])
        e["convertedSha256"] = sha256_file(out["_outPath"])

        # Read the file back and compare against the decoded source: the float
        # WAV must be a lossless container for the 16-bit words.
        round_trip = decode_mono(read_wav(out["_outPath"]))
        source = out["_samples"]
        if len(round_trip) != len(source) or any(
                abs(a - b) > 1.0e-7 for a, b in zip(round_trip, source)):
            print(f"error: round-trip mismatch for {out['_outPath']}", file=sys.stderr)
            return 1

    with open(KIT_JSON, "w", encoding="utf-8") as f:
        json.dump(document, f, indent=1)

    print(f"wrote {KIT_JSON}")
    for e in result["samples"]:
        print(f"  wrote {os.path.basename(e['_outPath'])} "
              f"({e['frames']} frames @ {e['sampleRate']} Hz)")

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
