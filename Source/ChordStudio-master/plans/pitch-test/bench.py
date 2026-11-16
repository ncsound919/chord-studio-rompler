"""Benchmark pitch-shift candidates for ChordStudio knobs.

Uses earshot (measure + sfx check) as objective ear + PluginDoctor-style
harmonic analysis emulation (THD sweep, freq response).

Candidates (Python proxies for C++ OSS libs):
  A varispeed_hermite  ~ earshot forge fx.varispeed (libsamplerate-style resample, duration changes)
  B soxr_resample      ~ libsamplerate best sinc (duration changes)
  C resample_poly      ~ scipy polyphase (duration changes)
  D librosa_phasevoc   ~ signalsmith-stretch / rubberband family (duration preserved)
  E naive_linear       ~ worst-case baseline

MIDI transpose / Hz maths tested separately (no DSP).
"""
import os, sys, math, time, json, warnings, pathlib
os.environ["EARSHOT_OFFLINE"] = "1"
sys.path.insert(0, r"D:\assets\earshot-main")
warnings.filterwarnings("ignore")

import numpy as np
import scipy.signal as sig

SR = 48000

# ---------- helpers ----------
def cents_error(f_meas, f_target):
    if f_meas is None or f_meas <= 0 or f_target <= 0:
        return None
    return 1200.0 * math.log2(float(f_meas) / float(f_target))

def thd_harmonic(x, sr=SR, f0=None):
    """THD from FFT: harmonics 2-5 vs fundamental. Lower is better.
    If f0 None, find peak."""
    x = np.asarray(x, dtype=np.float64)
    if x.ndim == 2:
        x = x.mean(axis=1)
    # window
    n = len(x)
    win = np.hanning(n) if n > 10 else None
    if win is None:
        return None
    X = np.abs(np.fft.rfft(x * win))
    freqs = np.fft.rfftfreq(n, 1/sr)
    # find fundamental peak in 50-2000 Hz
    m = (freqs >= 50) & (freqs <= 2000)
    if not np.any(m):
        return None
    idx = np.argmax(X[m])
    f_idx = np.where(m)[0][idx]
    f_meas = freqs[f_idx]
    if f0 is not None:
        # Use known f0 to locate harmonics precisely
        f_meas = f0
        f_idx = int(np.argmin(np.abs(freqs - f0)))
    base = X[f_idx] + 1e-20
    harm = 0.0
    for h in [2,3,4,5]:
        hf = f_meas * h
        if hf > sr/2 - 10:
            break
        hi = int(np.argmin(np.abs(freqs - hf)))
        lo = max(0, hi-2); hi2 = min(len(X), hi+3)
        harm += float(X[lo:hi2].max())**2
    thd = 20*math.log10(math.sqrt(harm)/ (base+1e-20) + 1e-12)
    return round(float(thd), 2), round(float(f_meas), 2)

def hermite_varispeed(x, speed):
    """earshot fx.varispeed clone (linear API)"""
    from earshot.forge import fx
    # fx.varispeed expects mono/stereo array, speed scalar
    return fx.varispeed(np.asarray(x, dtype=np.float64), speed)

def soxr_pitch(x, speed):
    """Pitch up/down by resampling then keeping sr=SR (duration changes).
    speed>1 = pitch up (shorter), speed<1 = pitch down (longer)."""
    import soxr
    x = np.asarray(x, dtype=np.float64)
    # soxr.resample(x, rate_in, rate_out) -> len * rate_out/rate_in
    # to get len/speed, need rate_out = SR / speed (downsample when speed>1)
    y = soxr.resample(x.astype(np.float64), SR, SR / speed)
    return y

def poly_pitch(x, speed):
    x = np.asarray(x, dtype=np.float64)
    # resample_poly up/down to achieve ratio
    if speed == 1.0:
        return x.copy()
    # Use 1000 as up factor approx
    up = 1000
    down = int(round(1000 * speed))
    # Actually to get pitch up by speed, new sr = SR*speed, so effective samples = len/speed
    # resample_poly(x, up, down) -> len * up/down = len / speed when down=up*speed
    return sig.resample_poly(x, up, down)

def librosa_pitch(x, semitones):
    import librosa
    x = np.asarray(x, dtype=np.float32)
    y = librosa.effects.pitch_shift(x, sr=SR, n_steps=semitones)
    return y.astype(np.float64)

def naive_pitch(x, speed):
    x = np.asarray(x, dtype=np.float64)
    # linear interpolation varispeed (worst case)
    n = int(len(x) / float(speed))
    if n <= 0:
        return np.array([])
    pos = np.arange(n) * float(speed)
    i0 = np.floor(pos).astype(int)
    fr = pos - i0
    i0 = np.clip(i0, 0, len(x)-2)
    return x[i0]*(1-fr) + x[i0+1]*fr

def make_tones():
    t = np.arange(SR*1) / SR  # 1 sec
    # sine A4 440
    sine = 0.5*np.sin(2*np.pi*440*t) * np.hanning(len(t))**0.2  # gentle taper to avoid edge click
    # saw A3 220 (harmonics 1/n)
    saw = np.zeros_like(t)
    for h in range(1, 20):
        saw += (0.5/h) * np.sin(2*np.pi*220*h*t)
    saw *= 0.3
    saw *= np.hanning(len(t))**0.2
    # piano-like: harmonic stack with decay envelope + inharmony
    piano = np.zeros_like(t)
    for h, g in [(1,1),(2,0.5),(3,0.25),(4,0.12),(5,0.06)]:
        piano += g * np.sin(2*np.pi*261.63*h*t) * np.exp(-t*2.2)  # C4
    piano *= 0.5
    # vocal-ish: saw through formant (2 resonant peaks)
    vocal_raw = saw.copy()
    # simple formant: peaking filters (very rough via FFT shaping)
    X = np.fft.rfft(vocal_raw)
    f = np.fft.rfftfreq(len(t), 1/SR)
    form = np.ones_like(f)
    for fc, bw, g in [(700, 150, 3.0), (1150, 200, 2.5), (2500, 400, 1.2)]:
        form += (g-1) * np.exp(-0.5*((f-fc)/bw)**2)
    vocal = np.fft.irfft(X*form, n=len(t)) * 0.35
    vocal *= np.hanning(len(t))**0.3
    # fade edges of all to avoid clicks in sfx check baseline
    def fade(y):
        k = int(0.005*SR)
        y = y.copy()
        w = np.linspace(0,1,k) if k>1 else np.array([1.0])
        y[:k] *= w
        y[-k:] *= w[::-1]
        return y
    return {
        "sine440": (fade(sine.copy()), 440.0),
        "saw220": (fade(saw.copy()), 220.0),
        "pianoC4": (fade(piano.copy()), 261.63),
        "vocal220": (fade(vocal.copy()), 220.0),
    }

def shift_methods():
    return {
        "A_varispeed_hermite": lambda x, st: hermite_varispeed(x, 2**(st/12)),
        "B_soxr_resample": lambda x, st: soxr_pitch(x, 2**(st/12)),
        "C_resample_poly": lambda x, st: poly_pitch(x, 2**(st/12)),
        "D_librosa_phasevoc": lambda x, st: librosa_pitch(x, st),
        "E_naive_linear": lambda x, st: naive_pitch(x, 2**(st/12)),
    }

def main():
    from earshot.features import measure
    from earshot.forge import sfx

    tones = make_tones()
    methods = shift_methods()
    shifts = [
        ("+7st", 7.0, "transpose +7"),
        ("-12st", -12.0, "transpose -12"),
        ("+50c", 0.5, "pitch +50c"),
        ("-50c", -0.5, "pitch -50c"),
        ("A440to432", -0.3177, "Hz 440->432 (-31.8c)"),
        ("A440to445", 0.195, "Hz 440->445 (+19.5c)"),
    ]
    out = {"SR": SR, "earshot": "offline, measure light=False, sfx.check", "results": []}

    for tone_name, (x_src, f0_src) in tones.items():
        # baseline
        try:
            bm = measure(x_src, light=True)
        except Exception as e:
            bm = {"error": str(e)}
        out["results"].append({
            "tone": tone_name, "method": "SOURCE", "shift": "0",
            "f0_src": f0_src, "baseline_measure": {k: bm.get(k) for k in ["peak_dbfs","brightness_hz","centroid_hz","flatness","bandwidth_hz"]}
        })

        for shift_label, semitones, shift_desc in shifts:
            ratio = 2**(semitones/12)
            f_target = f0_src * ratio
            for method_name, fn in methods.items():
                t0 = time.perf_counter()
                try:
                    y = fn(x_src.copy(), semitones)
                    # normalize to source peak (PluginDoctor style: same input level)
                    # keep linear, but avoid clipping for measure
                    pk = float(np.abs(y).max()) if len(y) else 0
                    if pk > 0.99:
                        y = y * (0.89/pk)
                    # pad/trim for equal-length comparison is method-dependent; keep as is for duration metric
                    # measure
                    m = measure(y, light=False)
                    # sfx check (no models)
                    try:
                        sc = sfx.check(np.asarray(y, dtype=np.float64).astype("float32") if np.asarray(y).dtype==np.float64 else y)
                        sfx_ok = sc.get("ok", None)
                        sfx_warn = [w.get("code","") for w in sc.get("warnings",[])]
                        sfx_summary = sc.get("summary","")[:200]
                    except Exception as e:
                        sfx_ok = None; sfx_warn=[f"check_err:{e}"]; sfx_summary=""
                    # thd emulation (PluginDoctor harmonic analysis)
                    thd = thd_harmonic(y, SR, f_target)
                    elapsed = (time.perf_counter()-t0)*1000  # ms
                    # pitch accuracy: use measure f0_hz if present (YIN)
                    f_meas = m.get("f0_hz", None)
                    if f_meas is None:
                        # fallback peak
                        _, fpk = thd if thd else (None, None)
                        f_meas = fpk
                    ce = cents_error(f_meas, f_target) if f_meas else None
                    # spectral centroid delta (brightness preservation)
                    bright_src = bm.get("brightness_hz", 0)
                    bright = m.get("brightness_hz", 0)
                    out["results"].append({
                        "tone": tone_name,
                        "method": method_name,
                        "shift": shift_label,
                        "semitones": semitones,
                        "f0_src": f0_src,
                        "f_target": round(float(f_target),2),
                        "f_meas": round(float(f_meas),2) if f_meas else None,
                        "cents_err": round(float(ce),2) if ce is not None else None,
                        "thd_db": thd[0] if thd else None,
                        "duration_s": m.get("duration", len(y)/SR),
                        "duration_ratio": round(float(m.get("duration", len(y)/SR) / (len(x_src)/SR)), 4) if m.get("duration") else None,
                        "peak_dbfs": m.get("peak_dbfs"),
                        "bright_hz": bright,
                        "bright_ratio": round(float(bright/bright_src),3) if bright_src else None,
                        "centroid_hz": m.get("centroid_hz"),
                        "rolloff95_hz": m.get("rolloff95_hz"),
                        "flatness": m.get("flatness"),
                        "bandwidth_hz": m.get("bandwidth_hz"),
                        "harmonic_ratio": m.get("harmonic_ratio"),
                        "noise_floor_dbfs": m.get("noise_floor_dbfs"),
                        "dc": m.get("dc"),
                        "clipped": m.get("clipped_samples"),
                        "sfx_ok": sfx_ok,
                        "sfx_warnings": sfx_warn,
                        "cpu_ms": round(float(elapsed),1),
                    })
                except Exception as e:
                    out["results"].append({
                        "tone": tone_name, "method": method_name, "shift": shift_label,
                        "error": str(e)[:300]
                    })

    # scoring (lower cents err, lower THD, fewer warnings, ratio close to 1 = duration preserved)
    p = pathlib.Path(__file__).parent / "results.json"
    p.write_text(json.dumps(out, indent=1), encoding="utf-8")
    print(json.dumps(out)[:2000])
    print(f"wrote {p} results={len(out['results'])}")
    return out

if __name__ == "__main__":
    main()
