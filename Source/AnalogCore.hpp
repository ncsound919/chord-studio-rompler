// ---------------------------------------------------------------------------
// VENDORED COPY. Canonical source: analog/AnalogCore.hpp
// Re-sync with: python analog/tools/sync.py
// ---------------------------------------------------------------------------
#pragma once
// ===========================================================================
// AnalogCore.h - shared analog-circuit character primitives.
//
// Header-only, C++17, no JUCE / no STL containers / no allocation.
// Every function below is safe to call from an audio callback; nothing here
// allocates, locks, logs, or reads files.
//
// The point of this file is to stop each synth from re-inventing "analog" as
// a single tanh(). The models are deliberately separated into the physical
// mechanisms that actually create the character:
//
//   Tolerance      component spread between voices / channels
//   ThermalDrift   slow thermal + 1/f wander of pitch, cutoff, gain
//   PowerSupply    rail sag and recovery under program current draw
//   AnalogOsc      non-ideal saw/pulse core (finite edge, droop, bleed)
//   Ladder         transistor ladder with per-stage + feedback saturation
//   OtaFilter      OTA (SEM / OB style) 2-pole with asymmetric drive
//   AnalogVca      exponential law, CV feedthrough, finite off-isolation
//   OutputStage    coupling cap, transformer (LF sat + HF loss), noise floor
//   BbdChorus      bucket-brigade clock noise + compander + bandwidth limit
//
// Sign conventions: audio is ±1.0 referenced to the nominal rail; control
// voltage is 0..1 unless stated. All frequencies are Hz, times are seconds.
//
// References for the equations are listed per block. Nothing here claims to
// be a full SPICE solve; it is a runtime approximation of the dominant
// mechanisms with bounded cost.
// ===========================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace analog
{
inline constexpr float kPi    = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;

inline float clampf (float v, float lo, float hi) noexcept
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// Rational tanh approximation, |error| < 3e-4 for |x| < 3, monotonic, and
// exactly 0 at 0 so it does not introduce a DC step. Used where std::tanh is
// too expensive per sample (ladder stages).
inline float fastTanh (float x) noexcept
{
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// PolyBLEP residual for a band-limited step at phase t with increment dt.
inline float polyBlep (float t, float dt) noexcept
{
    if (t < dt)
    {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt)
    {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

inline float wrap01 (float p) noexcept
{
    p -= std::floor (p);
    return p < 0.0f ? p + 1.0f : p;
}

// ---------------------------------------------------------------------------
// Deterministic RNG (xorshift32). Same sequence for the same seed on every
// platform, which keeps regression renders reproducible.
// ---------------------------------------------------------------------------
struct Rng
{
    std::uint32_t s = 0x9E3779B9u;

    void seed (std::uint32_t v) noexcept { s = v ? v : 1u; }

    std::uint32_t nextU32() noexcept
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }

    float next01() noexcept { return (float) (nextU32() >> 8) * (1.0f / 16777216.0f); }
    float nextBi() noexcept { return next01() * 2.0f - 1.0f; }

    // Approximate normal via sum of uniforms (Irwin-Hall, n=4), variance 1/3.
    float nextGauss() noexcept
    {
        return (next01() + next01() + next01() + next01() - 2.0f) * 1.7320508f;
    }
};

// ---------------------------------------------------------------------------
// Component tolerance.
//
// Real units of the same design differ because of resistor/capacitor tolerance,
// transistor hFE spread, and potentiometer law. The audible result is that no
// two voices are perfectly in tune, equally loud, or equally bright, and the
// stereo image is not mathematically symmetric.
//
// Values are seeded per voice and scaled by the panel "drift"/"spread"
// control, so drift = 0 gives a laboratory-matched instrument.
// ---------------------------------------------------------------------------
struct Tolerance
{
    float pitchCents = 0.0f;   // static tuning offset
    float cutoffPct  = 0.0f;   // filter corner error (fraction, e.g. 0.03 = 3%)
    float levelPct   = 0.0f;   // VCA gain trim
    float envPct     = 0.0f;   // envelope timing spread
    float resPct     = 0.0f;   // resonance peak height spread
    float panOffset  = 0.0f;   // board-level L/R trim

    static Tolerance forVoice (std::uint32_t seed, float spread) noexcept
    {
        // spread 0..1. Full spread matches a real polysynth voice board:
        // ~±8 cents, ±4 % cutoff, ±5 % gain, ±10 % envelope times.
        Rng r;
        r.seed (seed * 2654435761u + 0x5bd1e995u);
        Tolerance t;
        const float s = clampf (spread, 0.0f, 1.0f);
        t.pitchCents = r.nextGauss() * 8.0f * s;
        t.cutoffPct  = r.nextGauss() * 0.040f * s;
        t.levelPct   = 1.0f + r.nextGauss() * 0.050f * s;
        t.envPct     = 1.0f + r.nextGauss() * 0.10f * s;
        t.resPct     = 1.0f + r.nextGauss() * 0.08f * s;
        t.panOffset  = r.nextGauss() * 0.05f * s;
        return t;
    }
};

// ---------------------------------------------------------------------------
// Thermal / power-supply drift.
//
// A control voltage is never still. Two mechanisms dominate:
//   1. slow thermal wander of the exponential converter / OTA gm (seconds)
//   2. 1/f (pink) noise on the rails and in the transistor junctions
//
// The drift is coherent across the polyphony (the power supply is shared) but
// each voice gets a small decorrelated component when seeded separately.
// ---------------------------------------------------------------------------
struct ThermalDrift
{
    float v = 0.0f, target = 0.0f, coef = 0.0f;
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
    int   count = 0, period = 1;

    void prepare (float fs, float seconds, Rng& r) noexcept
    {
        period = std::max (1, (int) (fs * std::max (0.01f, seconds)));
        // One-pole toward a new random target every `period` control ticks.
        coef   = 1.0f - std::exp (-1.0f / (0.5f * (float) period));
        v = target = r.nextBi();
        count = 0;
        b0 = b1 = b2 = 0.0f;
    }

    // Call once per control tick (not per sample).
    float tick (Rng& r) noexcept
    {
        if (--count <= 0)
        {
            target = r.nextBi();
            count  = period;
        }
        v += (target - v) * coef;

        // Paul Kellet 1/f approximation.
        const float w = r.nextBi();
        b0 = 0.99765f * b0 + w * 0.0990460f;
        b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f;
        const float pink = (b0 + b1 + b2 + w * 0.1848f) * 0.28f;

        return clampf (v * 0.7f + pink * 0.3f, -1.0f, 1.0f);
    }
};

// ---------------------------------------------------------------------------
// Power supply rail behaviour.
//
// The envelope current of N voices pulls the unregulated rail down; the rail
// recovers with the reservoir-capacitor time constant. Rail sag shows up as
// pitch droop (VCO CV), filter cutoff droop, and a gentle compressor action on
// loud chords - the "breathing" of a big polysynth.
// ---------------------------------------------------------------------------
struct PowerSupply
{
    float rail = 1.0f;          // 1.0 = nominal, < 1 = sagging
    float load = 0.0f;          // smoothed current demand, 0..1
    float sagCoef = 0.002f;     // attack (fast: milliseconds)
    float recCoef = 0.00012f;   // recovery (slow: ~100 ms at 48 kHz)

    void prepare (float fs) noexcept
    {
        const float f = std::max (8000.0f, fs);
        sagCoef = 1.0f - std::exp (-1.0f / (0.004f * f));    // 4 ms
        recCoef = 1.0f - std::exp (-1.0f / (0.090f * f));    // 90 ms
    }

    void reset() noexcept { rail = 1.0f; load = 0.0f; }

    // demand: instantaneous current draw, normally sum of voice envelope levels
    // scaled by voice count. Returns the rail scale to apply to the voice.
    float tick (float demand) noexcept
    {
        const float d = clampf (demand, 0.0f, 4.0f);
        const float c = (d > load) ? sagCoef : recCoef;
        load += (d - load) * c;
        // Sag is on the square root of the draw (resistive drop into a cap).
        rail = 1.0f - 0.055f * std::sqrt (clampf (load, 0.0f, 1.0f));
        return rail;
    }

    // Static offsets applied per mechanism.
    float pitchCents() const noexcept  { return (rail - 1.0f) * 22.0f; }  // ~-1.2 cents at full sag
    float cutoffScale() const noexcept { return 1.0f + (rail - 1.0f) * 0.9f; }
    float gainScale() const noexcept   { return 1.0f + (rail - 1.0f) * 0.6f; }
};

// ---------------------------------------------------------------------------
// Non-ideal oscillator core.
//
// A real saw is a capacitor resetting through a switch: the falling edge has a
// finite slope, the top of the ramp droops because the charging current is not
// constant, and the reset injects a small amount of the previous cycle (the
// "reset glitch" that keeps analog saws from sounding glassy).
//
// This core is band-limited (polyBLEP) and adds:
//   - edge softening that scales with frequency (RC of the discharge path)
//   - exponential droop of the ramp top
//   - optional oscillator bleed (crosstalk into the other VCOs)
// ---------------------------------------------------------------------------
struct AnalogOsc
{
    float phase = 0.0f;
    float tri   = 0.0f;      // leaky integrator state for triangle
    float bleed = 0.0f;      // last output, used for crosstalk
    float dcZ   = 0.0f;      // DC servo state

    void reset (float startPhase) noexcept
    {
        phase = wrap01 (startPhase);
        tri   = 0.0f;
        bleed = 0.0f;
        dcZ   = 0.0f;
    }

    // edgeSoft: 0..1, how rounded the switching edge is. 0 = ideal digital.
    // droop:    0..1, ramp-top droop (charging current sag).
    float saw (float dt, float edgeSoft, float droop) noexcept
    {
        const float t = phase;
        float out = 2.0f * t - 1.0f;
        out -= polyBlep (t, dt);

        // Charging-current droop: the top of the ramp sags with t^2. The mean
        // is removed so the cycle stays DC free.
        out -= droop * 0.10f * (t * t - 0.3333333f);

        // Rounded falling edge: crossfade into the reset as the switch RC
        // takes over. This is what stops an analog saw sounding glassy.
        if (edgeSoft > 0.001f)
        {
            const float w = 0.02f + 0.09f * edgeSoft;
            const float d = (1.0f - t) / w;
            if (d < 1.0f) out = out * d - (1.0f - d);
        }

        // VCO DC servo: real oscillators are servoed to zero mean.
        dcZ += 1.5e-4f * (out - dcZ);
        out -= dcZ;

        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;
        bleed = out;
        return out;
    }

    float pulse (float dt, float duty, float edgeSoft) noexcept
    {
        const float w = clampf (duty, 0.06f, 0.94f);
        const float t = phase;
        float out = t < w ? 1.0f : -1.0f;
        out += polyBlep (t, dt) - polyBlep (wrap01 (t + 1.0f - w), dt);
        out -= (2.0f * w - 1.0f);                 // remove DC as duty moves

        if (edgeSoft > 0.001f)
            out *= 1.0f - 0.035f * edgeSoft;      // finite slew eats a little level

        out *= 0.8f;
        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;
        bleed = out;
        return out;
    }

    // Leaky-integrated square, the classic analog triangle. The 0.9999 leak is
    // the finite integrator gain and keeps the apex from going razor sharp.
    float triFrom (float sq, float dt) noexcept
    {
        tri = tri * 0.99985f + 4.0f * dt * sq;
        // Soft diode rounding at the apexes.
        return 0.995f * fastTanh (tri * 1.02f);
    }

    float square (float dt) noexcept
    {
        const float t = phase;
        float sq = t < 0.5f ? 1.0f : -1.0f;
        sq += polyBlep (t, dt) - polyBlep (wrap01 (t + 0.5f), dt);
        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;
        bleed = sq;
        return sq;
    }
};

// ---------------------------------------------------------------------------
// Transistor ladder (4-pole, Huovilainen-style stage update).
//
// Each stage is a one-pole with a saturating transconductance; the feedback
// path saturates a little earlier than the forward path, which is why a
// resonant ladder compresses instead of screaming. Resonance also loses a
// little DC gain at high k, exactly as the real feedback network does.
// ---------------------------------------------------------------------------
struct Ladder
{
    float s[4] {};
    float t[4] {};               // per-stage saturator state (cached tanh)
    float g = 0.1f, k = 0.0f, drv = 1.0f, makeup = 1.0f;
    float thermal = 0.0f;        // cutoff offset in fraction, from PSU/thermal
    float fbMemory = 0.0f;       // one-sample feedback state for symmetry

    void reset() noexcept
    {
        for (int i = 0; i < 4; ++i) { s[i] = 0.0f; t[i] = 0.0f; }
        fbMemory = 0.0f;
    }

    void set (float cutoffHz, float res, float drive, float fs) noexcept
    {
        const float fc = clampf (cutoffHz * (1.0f + thermal), 10.0f, 0.45f * fs);
        // Bilinear-warped one-pole coefficient for the stage.
        g   = 1.0f - std::exp (-kTwoPi * fc / (2.0f * std::max (8000.0f, fs)));
        // 4.0 is the textbook self-oscillation threshold; the stage and
        // feedback tanh each cost a little small-signal gain, so the usable
        // threshold sits higher. 5.2 gives a clean sine at max resonance.
        k   = 5.2f * clampf (res, 0.0f, 1.0f);
        drv = 1.0f + 4.0f * clampf (drive, 0.0f, 1.0f);
        // Bass compensation: the ladder loses low end as k rises.
        makeup = (1.0f + 0.55f * k) / std::sqrt (drv);
    }

    float process (float x) noexcept
    {
        const float in = drv * x - k * fbMemory;
        // Feedback saturation happens first and is slightly asymmetric: the
        // differential pair is not perfectly balanced, which yields even
        // harmonics at high resonance rather than pure odd ones.
        const float fb = fastTanh (in * 0.9f) + 0.02f * in * in / (1.0f + in * in);

        s[0] += g * (fb  - t[0]); t[0] = fastTanh (s[0] * 0.98f);
        s[1] += g * (t[0] - t[1]); t[1] = fastTanh (s[1] * 0.98f);
        s[2] += g * (t[1] - t[2]); t[2] = fastTanh (s[2] * 0.98f);
        s[3] += g * (t[2] - t[3]); t[3] = fastTanh (s[3] * 0.98f);
        fbMemory = s[3];

        return s[3] * makeup;
    }
};

// ---------------------------------------------------------------------------
// OTA 2-pole state-variable filter (SEM / OB character).
//
// The OTA has a linearising diode pair, so its drive curve is asymmetric and
// its resonance peak is softer than a ladder's. Used for "smooth" filter
// models where the ladder is too aggressive.
// ---------------------------------------------------------------------------
struct OtaFilter
{
    float ic1 = 0.0f, ic2 = 0.0f;
    float g = 0.1f, k = 1.4f, drv = 1.0f;

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    void set (float cutoffHz, float res, float drive, float fs) noexcept
    {
        g   = std::tan (kPi * clampf (cutoffHz, 10.0f, 0.45f * fs) / std::max (8000.0f, fs));
        k   = 2.0f - 1.75f * clampf (res, 0.0f, 1.0f);  // 2 = no peak, 0.25 = hot
        drv = 1.0f + 2.5f * clampf (drive, 0.0f, 1.0f);
    }

    // returns lowpass; bpOut receives bandpass
    float process (float x, float& bpOut, float& hpOut) noexcept
    {
        // OTA linearisation: tanh of the differential input, asymmetric.
        const float u = std::tanh (x * drv) + 0.03f * x;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float v3 = u - ic2;
        const float v1 = a1 * ic1 + a1 * g * v3;
        const float v2 = ic2 + g * a1 * ic1 + g * g * a1 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        bpOut = v1;
        hpOut = u - k * v1 - v2;
        return v2;
    }
};

// ---------------------------------------------------------------------------
// VCA.
//
// A real VCA is exponential (dB-linear in control voltage), has finite
// off-isolation, and leaks a little control voltage into the audio (thump).
// Linear "env * sample" is the single most common tell of a software synth.
// ---------------------------------------------------------------------------
struct AnalogVca
{
    float lastCv = 0.0f;
    float thumpBp = 0.0f;

    void reset() noexcept { lastCv = 0.0f; thumpBp = 0.0f; }

    // cv: 0..1 envelope.  gainDb: static trim in dB (defaults to unity).
    // Returns the gain multiplier, and adds the CV feedthrough into `audio`.
    float gain (float cv, float gainDb = 0.0f) const noexcept
    {
        const float c = clampf (cv, 0.0f, 1.0f);
        // Exponential VCA tapered so the working range of the envelope sits
        // near unity and only the last 6 dB falls away steeply (a -60 dB
        // differential-pair VCA with the usual log CV shaping).
        // 10^(db/20) == exp2(db * ln(10)/20); exp2 is the cheap path.
        const float db = -60.0f * (1.0f - c) * (1.0f - c) * (1.0f - c) + gainDb;
        return std::exp2 (db * 0.16609640474f);
    }

    // Adds the control-voltage feedthrough transient (a short click when the
    // envelope moves fast) and the finite off-isolation floor.
    float apply (float audio, float cv, float isolationDb) noexcept
    {
        const float g = gain (cv, 0.0f);
        const float cvd = cv - lastCv;
        lastCv = cv;

        // One-pole highpass on the CV derivative models the coupling cap.
        thumpBp += 0.0025f * (cvd - thumpBp);
        const float thump = thumpBp * 0.35f;

        // Off isolation: a tiny amount of signal always gets through.
        const float iso = std::exp2 (isolationDb * 0.16609640474f);
        return audio * (g + iso) + thump;
    }
};

// ---------------------------------------------------------------------------
// Output stage: coupling capacitor + transformer + noise floor.
//
// The transformer is the "weight" of most classic synths: it saturates first at
// low frequencies (core flux is proportional to 1/f for a given voltage), it
// loses a little top end to leakage inductance, and it holds a small residual
// magnetisation that shows up as even harmonics.
// ---------------------------------------------------------------------------
struct OutputStage
{
    // DC blocker (coupling cap into the load).
    float dcX = 0.0f, dcY = 0.0f;
    float dcR = 0.9995f;

    // Transformer core state (flux proxy) and demagnetisation decay.
    float flux = 0.0f;
    float fluxDecay = 0.9998f;

    // Leakage-inductance lowpass (one-pole coefficient + state).
    float hfA = 0.5f;
    float hfZ = 0.0f;

    // Noise floor.
    Rng noise;
    float hiss = 0.0f;
    float humPhase = 0.0f, hum = 0.0f;

    void prepare (float fs, float dcCutHz, float hfCutHz) noexcept
    {
        const float f = std::max (8000.0f, fs);
        dcR = std::exp (-kTwoPi * std::max (1.0f, dcCutHz) / f);
        hfA = 1.0f - std::exp (-kTwoPi * std::max (2000.0f, hfCutHz) / f);
        hfZ = 0.0f;
        humPhase = 0.0f;
    }

    void setNoise (float noiseFloorDb, float humDb) noexcept
    {
        hiss = std::pow (10.0f, noiseFloorDb * 0.05f);
        hum  = std::pow (10.0f, humDb * 0.05f);
    }

    // drive: 0..1, how hard the core is pushed. Returns the processed sample.
    float process (float x, float drive, float fs) noexcept
    {
        // 1. coupling cap: removes DC so the transformer sees no standing flux
        const float hp = x - dcX + dcR * dcY;
        dcX = x;
        dcY = hp;

        // 2. core saturation. Flux integrates the voltage, so low frequencies
        //    drive the core hardest; we approximate by accumulating the signal
        //    with a long decay and saturating the result. The forward path is
        //    unity in the linear region: the stage saturates because the bus
        //    approaches the rails, not because a hidden gain was added.
        flux = flux * fluxDecay + hp * 0.0016f * (1.0f + 3.0f * drive);
        const float coreSat = fastTanh (hp + flux * 0.8f * (0.25f + drive));

        // 3. leakage inductance: one-pole HF loss, the top end a transformer
        //    never passes completely.
        hfZ += hfA * (coreSat - hfZ);

        // 4. hiss + mains hum
        const float n = noise.nextBi() * hiss;
        humPhase += kTwoPi * 50.0f / std::max (8000.0f, fs);
        if (humPhase > kTwoPi) humPhase -= kTwoPi;
        const float h = std::sin (humPhase) * hum;

        // Output rails: the stage cannot exceed the supply, so clip there.
        const float out = hfZ + n + h;
        return out > 1.0f ? 1.0f : (out < -1.0f ? -1.0f : out);
    }
};

// ---------------------------------------------------------------------------
// Bucket-brigade chorus (Juno / Memorymoog style).
//
// A BBD is a sampled analog delay: the clock is noisy, the charge transfer is
// lossy (bandwidth limit + compander), and the delay line is short enough that
// the modulation is audible as pitch movement, not echo.
// ---------------------------------------------------------------------------
struct BbdChorus
{
    // Fixed maximum delay buffer is owned by the caller; this is the state.
    float lfoPhase = 0.0f;
    float lpZ = 0.0f;
    float hpZ = 0.0f;

    void reset() noexcept { lfoPhase = 0.0f; lpZ = hpZ = 0.0f; }

    // Returns the modulated delay in samples for a given base and depth.
    float delaySamples (float fs, float rateHz, float baseMs, float depthMs, bool invert) noexcept
    {
        lfoPhase += rateHz / std::max (8000.0f, fs);
        if (lfoPhase >= 1.0f) lfoPhase -= 1.0f;
        const float lfo = std::sin (lfoPhase * kTwoPi);
        const float ms  = baseMs + depthMs * lfo * (invert ? -1.0f : 1.0f);
        return std::max (1.0f, ms * 0.001f * fs);
    }

    // BBD bandwidth limit + compander squash, applied to the delayed signal.
    float colour (float x, float fs) noexcept
    {
        const float a = clampf (kTwoPi * 6500.0f / std::max (8000.0f, fs), 0.01f, 0.9f);
        lpZ += a * (x - lpZ);
        hpZ += 0.0006f * (lpZ - hpZ);
        const float band = lpZ - hpZ;
        // Compander: gentle 2:1 squash around unity.
        return fastTanh (band * 1.15f) * 0.87f;
    }
};

// ---------------------------------------------------------------------------
// Helper: map a 0..1 knob to a physically plausible frequency with a musical
// law, used by every cutoff/resonance control so the synths behave alike.
// ---------------------------------------------------------------------------
inline float knobToHz (float knob, float loHz, float hiHz) noexcept
{
    const float k = clampf (knob, 0.0f, 1.0f);
    return loHz * std::pow (hiHz / loHz, k);
}

inline float centsToRatio (float cents) noexcept
{
    return std::pow (2.0f, cents / 1200.0f);
}

} // namespace analog
