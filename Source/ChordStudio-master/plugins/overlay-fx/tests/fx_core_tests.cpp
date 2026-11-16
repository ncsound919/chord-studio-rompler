// Minimal, dependency-free unit tests for the shared DSP core.
// Run via CTest (see tests/CMakeLists.txt).
#include "fx/Biquad.h"
#include "fx/Compressor.h"
#include "fx/Curve.h"
#include "fx/DynamicEq.h"
#include "fx/Limiter.h"
#include "fx/Lfo.h"
#include "fx/Saturator.h"
#include "fx/ModDelay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace
{
    int failures = 0;
    int checks = 0;

    // const char* (not std::string): a >15-char label would allocate, and
    // MSVC evaluates function arguments right-to-left, so that allocation
    // could land before the condition is evaluated.
    void check (bool condition, const char* label)
    {
        ++checks;
        if (! condition)
        {
            ++failures;
            std::printf ("  FAIL: %s\n", label);
        }
    }

    bool approx (float a, float b, float tol) { return std::abs (a - b) <= tol; }

    // Allocation counter for the C7 allocation-free check. Routed through
    // malloc/free so every heap allocation in the process is counted.
    std::size_t g_allocs = 0;

    void* countedNew (std::size_t sz) { ++g_allocs; return std::malloc (sz); }
}

void* operator new (std::size_t sz) { return countedNew (sz); }
void* operator new[] (std::size_t sz) { return countedNew (sz); }
void* operator new (std::size_t sz, const std::nothrow_t&) noexcept { return countedNew (sz); }
void* operator new[] (std::size_t sz, const std::nothrow_t&) noexcept { return countedNew (sz); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { std::free (p); }

int main()
{
    // --- Biquad low-pass: unity at DC, attenuated at Nyquist ---
    {
        fx::Biquad lp;
        lp.setCoeffs (fx::BiquadCoeffs::from (fx::FilterType::lowPass, 48000.0, 1000.0, 0.707, 0.0));

        float dc = 0.0f;
        for (int i = 0; i < 4096; ++i) dc = lp.process (1.0f);
        check (approx (dc, 1.0f, 0.02f), "lowpass passes DC near unity");

        lp.reset();
        float nyq = 0.0f;
        for (int i = 0; i < 4096; ++i) nyq = lp.process (i % 2 == 0 ? 1.0f : -1.0f);
        check (std::abs (nyq) < 0.1f, "lowpass attenuates Nyquist");
    }

    // --- Compressor reduces gain on a loud signal ---
    {
        fx::Compressor comp;
        comp.prepare (48000.0, 2);
        fx::Compressor::Params params;
        params.thresholdDb = -24.0f;
        params.ratio = 8.0f;
        params.attackMs = 1.0f;
        params.releaseMs = 50.0f;
        params.makeupDb = 0.0f;
        params.mix = 1.0f;
        comp.setParams (params);

        float maxGr = 0.0f;
        for (int i = 0; i < 48000; ++i)
        {
            const auto s = 0.8f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 48000.0f);
            float l = s, r = s;
            comp.process (l, r);
            maxGr = std::max (maxGr, comp.gainReductionDb());
        }
        check (maxGr > 3.0f, "compressor applies gain reduction above threshold");
    }

    // --- Compressor topologies are genuinely different ---
    {
        auto maxGr = [] (fx::Compressor::Type type)
        {
            fx::Compressor c;
            c.prepare (48000.0, 2);
            fx::Compressor::Params params;
            params.thresholdDb = -24.0f;
            params.ratio = 8.0f;
            params.attackMs = 1.0f;
            params.releaseMs = 50.0f;
            params.kneeDb = 6.0f;
            params.makeupDb = 0.0f;
            params.mix = 1.0f;
            params.type = type;
            c.setParams (params);

            float m = 0.0f;
            for (int i = 0; i < 48000; ++i)
            {
                const auto s = 0.8f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 48000.0f);
                float l = s, r = s;
                c.process (l, r);
                m = std::max (m, c.gainReductionDb());
            }
            return m;
        };

        const auto vca = maxGr (fx::Compressor::Type::vca);
        const auto fet = maxGr (fx::Compressor::Type::fet);
        const auto opto = maxGr (fx::Compressor::Type::opto);
        const auto varimu = maxGr (fx::Compressor::Type::varimu);

        check (fet > vca + 0.5f, "FET compresses harder than VCA");
        check (std::abs (opto - vca) > 0.3f || std::abs (varimu - vca) > 0.3f,
               "Opto/VariMu differ from VCA");
    }

    // --- Saturator bounds the output ---
    {
        fx::Saturator sat;
        sat.prepare (48000.0);
        sat.setDriveDb (18.0f);
        sat.setMix (1.0f);
        float peak = 0.0f;
        for (int i = 0; i < 2000; ++i)
        {
            float l = (i % 2 == 0) ? 5.0f : -5.0f;
            float r = l;
            sat.process (l, r);
            peak = std::max (peak, std::abs (l));
        }
        check (peak < 1.5f, "saturator keeps driven output bounded");
    }

    // --- Saturator bias adds even harmonics; tone changes the spectrum ---
    {
        auto rmsAt = [] (bool secondHarmonic, float bias, float tone)
        {
            fx::Saturator s;
            s.prepare (48000.0);
            s.setDriveDb (12.0f);
            s.setMix (1.0f);
            s.setMode (fx::Saturator::Mode::tape);
            s.setBias (bias);
            s.setTone (tone);

            const int N = 48000;
            double re = 0.0, im = 0.0, sumSq = 0.0;

            for (int i = 0; i < N; ++i)
            {
                const auto x = 0.5f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 48000.0f);
                float l = x, r = x;
                s.process (l, r);

                if (i > N / 2)
                {
                    sumSq += (double) r * r;

                    if (secondHarmonic)
                    {
                        const auto t = 2.0 * 3.14159265 * 2000.0 * (double) i / 48000.0;
                        re += r * std::cos (t);
                        im += r * std::sin (t);
                    }
                }
            }

            const auto half = N / 2;

            if (secondHarmonic)
                return (float) (std::sqrt (re * re + im * im) / half);

            return (float) std::sqrt (sumSq / half);
        };

        const auto even = rmsAt (true, 0.5f, 0.0f);
        const auto noEven = rmsAt (true, 0.0f, 0.0f);
        check (even > 0.005f && even > 3.0f * noEven, "bias generates even harmonics");

        std::vector<float> a (512), b (512);
        const auto makeInput = [] (std::vector<float>& v)
        {
            for (size_t i = 0; i < v.size(); ++i)
                v[i] = 0.6f * std::sin (2.0f * 3.14159265f * 3000.0f * (float) i / 48000.0f);
        };
        makeInput (a);
        makeInput (b);

        auto renderTone = [] (std::vector<float>& v, float tone)
        {
            fx::Saturator s;
            s.prepare (48000.0);
            s.setDriveDb (12.0f);
            s.setMix (1.0f);
            s.setTone (tone);

            for (auto& sample : v)
            {
                float l = sample, r = sample;
                s.process (l, r);
                sample = r;
            }
        };

        auto pa = a, pb = b;
        renderTone (pa, 0.8f);
        renderTone (pb, -0.8f);

        float diff = 0.0f;
        for (size_t i = 0; i < pa.size(); ++i)
            diff = std::max (diff, std::abs (pa[i] - pb[i]));

        check (diff > 1.0e-4f, "saturator tone changes the output");
    }

    // --- Saturator oversampling path runs and changes the result ---
    {
        const auto renderOversampled = [] (bool on)
        {
            fx::Saturator s;
            s.prepare (48000.0, 512, 2);
            s.setDriveDb (18.0f);
            s.setMix (1.0f);
            s.setOversample (on);

            juce::AudioBuffer<float> buf (2, 512);

            for (int ch = 0; ch < 2; ++ch)
            {
                auto* p = buf.getWritePointer (ch);

                for (int i = 0; i < 512; ++i)
                    p[i] = 0.7f * std::sin (2.0f * 3.14159265f * 6000.0f * (float) i / 48000.0f);
            }

            s.processBlock (buf, 0, 512);

            std::vector<float> out (512);

            for (int i = 0; i < 512; ++i)
                out[(size_t) i] = buf.getSample (0, i);

            return out;
        };

        const auto plain = renderOversampled (false);
        const auto over = renderOversampled (true);

        float diff = 0.0f, peak = 0.0f;
        for (size_t i = 0; i < plain.size(); ++i)
        {
            diff = std::max (diff, std::abs (plain[i] - over[i]));
            peak = std::max (peak, std::abs (over[i]));
        }

        check (diff > 1.0e-4f, "oversampled saturator differs from non-oversampled");
        check (peak < 1.5f, "oversampled saturator output stays bounded");
    }

    // --- LFO range and periodicity ---
    {
        fx::Lfo lfo;
        lfo.prepare (48000.0);
        lfo.setRate (10.0f);
        lfo.setWave (fx::Lfo::Wave::sine);
        float minV = 1.0f, maxV = -1.0f;
        for (int i = 0; i < 48000; ++i)
        {
            const auto v = lfo.process();
            minV = std::min (minV, v);
            maxV = std::max (maxV, v);
        }
        check (minV >= -1.001f && maxV <= 1.001f, "LFO stays within [-1, 1]");
        check (minV < -0.95f && maxV > 0.95f, "LFO reaches full range");
    }

    // --- ModDelay produces a delayed copy ---
    {
        fx::ModDelay delay;
        delay.prepare (48000.0, 20.0f);
        delay.setTimeMs (5.0f, 0.0f);
        delay.setFeedback (0.0f);
        delay.setMix (1.0f);
        int firstNonZero = -1;
        for (int i = 0; i < 2000; ++i)
        {
            float l = (i == 0) ? 1.0f : 0.0f;
            float r = l;
            delay.process (l, r, 0.0f, 0.0f);
            if (firstNonZero < 0 && std::abs (l) > 0.5f) firstNonZero = i;
        }
        check (firstNonZero > 0, "mod delay outputs a delayed impulse");
    }

    // --- DynamicEq: static bell boost lifts energy at the centre ---
    {
        auto render = [] (bool dynamic, double rangeDb, double toneAmp)
        {
            fx::DynamicEqBand band;
            band.prepare (48000.0, 2, 4);
            fx::EqBandSpec spec;
            spec.shape = fx::EqShape::bell;
            spec.freq = 1000.0;
            spec.gainDb = 12.0;
            spec.q = 1.0;
            spec.order = 1;
            band.setSpec (spec);
            band.setDynamic (dynamic, -20.0, rangeDb, 5.0, 80.0);

            double sumSq = 0.0;
            int n = 0;

            for (int i = 0; i < 48000; ++i)
            {
                const auto x = (float) (toneAmp * std::sin (2.0 * 3.14159265 * 1000.0 * (double) i / 48000.0));
                float l = x, r = x;
                band.process (l, r);

                if (i > 24000)
                {
                    sumSq += (double) l * l;
                    ++n;
                }
            }

            return std::sqrt (sumSq / std::max (1, n));
        };

        const auto in = 0.1;
        const auto boosted = render (false, 4.0, in);
        const auto ratioDb = 20.0 * std::log10 (boosted / in);
        check (ratioDb > 6.0 && ratioDb < 16.0, "static bell gives a real boost at centre");

        const auto dyn = render (true, 12.0, 0.5);
        const auto stat = render (false, 12.0, 0.5);
        check (dyn < stat * 0.9, "dynamic duck reduces the band boost on a loud signal");
    }

    // --- DynamicEq: cut slope steepens with order; all-pass preserves magnitude ---
    {
        auto cutRms = [] (int order)
        {
            fx::DynamicEqBand band;
            band.prepare (48000.0, 2, 4);
            fx::EqBandSpec spec;
            spec.shape = fx::EqShape::lowCut;
            spec.freq = 4000.0;
            spec.q = 0.707;
            spec.order = order;
            band.setSpec (spec);

            double sumSq = 0.0;
            const int n = 24000;

            for (int i = 0; i < n; ++i)
            {
                const auto x = (float) (0.5 * std::sin (2.0 * 3.14159265 * 1000.0 * (double) i / 48000.0));
                float l = x, r = x;
                band.process (l, r);
                if (i > 8000) sumSq += (double) l * l;
            }

            return std::sqrt (sumSq / (n - 8000));
        };

        const auto o1 = cutRms (1);
        const auto o3 = cutRms (3);
        check (o3 < o1 * 0.6f, "higher order cut filter attenuates the stop-band more");

        fx::DynamicEqBand ap;
        ap.prepare (48000.0, 2, 4);
        fx::EqBandSpec apSpec;
        apSpec.shape = fx::EqShape::allPass;
        apSpec.freq = 1000.0;
        apSpec.q = 0.707;
        ap.setSpec (apSpec);

        double inSq = 0.0, outSq = 0.0;

        for (int i = 0; i < 24000; ++i)
        {
            const auto x = (float) (0.5 * std::sin (2.0 * 3.14159265 * 1000.0 * (double) i / 48000.0));
            float l = x, r = x;
            ap.process (l, r);

            if (i > 8000) { inSq += (double) x * x; outSq += (double) l * l; }
        }

        const auto magRatio = std::sqrt (outSq / std::max (1.0e-9, inSq));
        check (magRatio > 0.95 && magRatio < 1.05, "all-pass preserves magnitude");
    }

    // --- Compressor: lookahead delays the audio path ---
    {
        fx::Compressor comp;
        comp.prepare (48000.0, 1);
        fx::Compressor::Params p;
        p.thresholdDb = 0.0f;
        p.ratio = 4.0f;
        p.attackMs = 1.0f;
        p.releaseMs = 100.0f;
        p.kneeDb = 0.1f;
        p.mix = 1.0f;
        p.lookaheadMs = 10.0f;
        comp.setParams (p);

        int firstNonZero = -1;

        for (int i = 0; i < 2000; ++i)
        {
            float l = (i == 0) ? 0.5f : 0.0f;
            float r = l;
            comp.process (l, r);
            if (firstNonZero < 0 && std::abs (l) > 0.01f) firstNonZero = i;
        }

        check (firstNonZero > 400 && firstNonZero < 560, "compressor lookahead delays the signal ~10 ms");
    }

    // --- Compressor: range caps gain reduction ---
    {
        fx::Compressor comp;
        comp.prepare (48000.0, 2);
        fx::Compressor::Params p;
        p.thresholdDb = -40.0f;
        p.ratio = 20.0f;
        p.attackMs = 1.0f;
        p.releaseMs = 100.0f;
        p.kneeDb = 0.1f;
        p.rangeDb = 3.0f;
        p.mix = 1.0f;
        comp.setParams (p);

        float maxGr = 0.0f;

        for (int i = 0; i < 48000; ++i)
        {
            const auto s = 0.9f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 48000.0f);
            float l = s, r = s;
            comp.process (l, r);
            maxGr = std::max (maxGr, comp.gainReductionDb());
        }

        check (maxGr > 2.0f && maxGr <= 3.1f, "compressor range caps gain reduction");
    }

    // --- Compressor: sidechain EQ and auto gain change the outcome ---
    {
        auto maxGr = [] (bool scEq)
        {
            fx::Compressor c;
            c.prepare (48000.0, 2);
            fx::Compressor::Params p;
            p.thresholdDb = -30.0f;
            p.ratio = 4.0f;
            p.attackMs = 1.0f;
            p.releaseMs = 100.0f;
            p.mix = 1.0f;
            if (scEq) { p.scEqFreqHz = 1000.0f; p.scEqGainDb = 18.0f; p.scEqQ = 1.0f; }
            c.setParams (p);

            float m = 0.0f;
            for (int i = 0; i < 48000; ++i)
            {
                const auto s = 0.2f * std::sin (2.0f * 3.14159265f * 1000.0f * (float) i / 48000.0f);
                float l = s, r = s;
                c.process (l, r);
                m = std::max (m, c.gainReductionDb());
            }
            return m;
        };

        check (maxGr (true) > maxGr (false) + 1.0f, "sidechain EQ boosts detector level and gain reduction");
    }

    // --- TruePeakLimiter: output stays at or below the ceiling ---
    {
        fx::TruePeakLimiter lim;
        lim.prepare (48000.0, 2, 512, 4);
        lim.setThresholdDb (-6.0f);
        lim.setCeilingDb (-1.0f);
        lim.setReleaseMs (100.0f);

        const auto ceiling = juce::Decibels::decibelsToGain (-1.0f);
        float peak = 0.0f;
        float gr = 0.0f;

        for (int b = 0; b < 100; ++b)
        {
            juce::AudioBuffer<float> buf (2, 512);

            for (int ch = 0; ch < 2; ++ch)
            {
                auto* w = buf.getWritePointer (ch);
                for (int i = 0; i < 512; ++i)
                {
                    const auto t = (double) (b * 512 + i);
                    w[i] = 1.2f * (float) std::sin (2.0 * 3.14159265 * 997.0 * t / 48000.0);
                }
            }

            lim.processBlock (buf, 0, 512);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    peak = std::max (peak, std::abs (buf.getSample (ch, i)));

            gr = std::max (gr, lim.gainReductionDb());
        }

        check (peak <= ceiling + 1.0e-3f, "limiter output never exceeds the ceiling");
        check (gr > 1.0f, "limiter reports gain reduction on an over-ceiling signal");
    }

    // --- Curve: evaluate at each point returns that point's y (C1) ---
    {
        fx::Curve c;
        c.addPoint (0.25f, 0.8f, fx::Curve::Weight::soft);
        c.addPoint (0.50f, 0.2f, fx::Curve::Weight::medium);
        c.addPoint (0.75f, 0.6f, fx::Curve::Weight::hard);

        check (approx (c.evaluate (0.00f), 0.5f, 1e-6f), "C1 curve evaluate at x=0");
        check (approx (c.evaluate (0.25f), 0.8f, 1e-6f), "C1 curve evaluate at x=0.25");
        check (approx (c.evaluate (0.50f), 0.2f, 1e-6f), "C1 curve evaluate at x=0.5");
        check (approx (c.evaluate (0.75f), 0.6f, 1e-6f), "C1 curve evaluate at x=0.75");
        check (approx (c.evaluate (1.00f), 0.5f, 1e-6f), "C1 curve evaluate at x=1");
    }

    // --- Curve: monotone segments never overshoot (C2) ---
    {
        for (int w = 0; w < 3; ++w)
        {
            fx::Curve c;
            const auto weight = (fx::Curve::Weight) w;
            c.movePoint (0, 0.0f, 0.2f);
            c.setWeight (0, weight);
            c.movePoint (1, 1.0f, 0.8f);

            bool ok = true;
            for (int i = 0; i <= 1000; ++i)
            {
                const auto v = c.evaluate (i / 1000.0f);
                if (! std::isfinite (v) || v < 0.2f - 1e-6f || v > 0.8f + 1e-6f)
                    ok = false;
            }
            check (ok, "C2 curve monotone segment stays within [y0, y1]");
        }
    }

    // --- Curve: phase wrap (C3) ---
    {
        fx::Curve c;
        c.addPoint (0.3f, 0.9f, fx::Curve::Weight::soft);
        c.addPoint (0.7f, 0.1f, fx::Curve::Weight::soft);

        check (approx (c.evaluate (1.0f), c.evaluate (0.0f), 1e-6f), "C3 curve evaluate(1) == evaluate(0)");
        check (approx (c.evaluate (-0.3f), c.evaluate (0.7f), 1e-6f), "C3 curve negative phase wraps");
        check (approx (c.evaluate (2.25f), c.evaluate (0.25f), 1e-6f), "C3 curve phase > 1 wraps");
    }

    // --- Curve: serialize round trip (C4) ---
    {
        fx::Curve c;
        c.addPoint (0.2f, 0.9f, fx::Curve::Weight::soft);
        c.addPoint (0.45f, 0.1f, fx::Curve::Weight::medium);
        c.addPoint (0.7f, 0.55f, fx::Curve::Weight::hard);
        c.movePoint (0, 0.05f, 0.75f);

        const auto text = c.serialize();
        const auto back = fx::Curve::deserialize (text);

        check (back.size() == c.size(), "C4 curve round trip keeps point count");

        bool same = back.size() == c.size();
        for (std::size_t i = 0; same && i < c.size(); ++i)
        {
            same = approx (back.point (i).x, c.point (i).x, 1e-5f)
                 && approx (back.point (i).y, c.point (i).y, 1e-5f)
                 && back.point (i).w == c.point (i).w;
        }
        check (same, "C4 curve round trip is point-for-point");
    }

    // --- Curve: malformed input returns the default curve (C5) ---
    {
        const auto def = fx::Curve::defaultCurve();
        const juce::String bad[] = {
            juce::String(),
            "CV0|2|0,0,0|1,1,0",
            "CV2|2|0,0,0|1,1,0",
            "CV1|2|0,0,0",
            "CV1|999|0,0,0|1,1,0",
            "CV1|2|0,nan,0|1,1,0",
            "CV1|2|0,0,0|1,1,9",
            "CV1|2|0,0,0",
            "garbage",
        };

        bool ok = true;
        for (const auto& text : bad)
        {
            const auto c = fx::Curve::deserialize (text);
            if (c.size() != def.size()) { ok = false; break; }
            for (std::size_t i = 0; i < def.size(); ++i)
                if (! approx (c.point (i).x, def.point (i).x, 1e-6f)
                 || ! approx (c.point (i).y, def.point (i).y, 1e-6f)
                 || c.point (i).w != def.point (i).w) { ok = false; break; }
        }
        check (ok, "C5 curve malformed input returns default");
    }

    // --- Curve: edit invariants under a long random edit sequence (C6) ---
    {
        fx::Curve c;
        std::mt19937 rng (12345);
        std::uniform_real_distribution<float> xy (0.0f, 1.0f);
        std::uniform_int_distribution<int> op (0, 5);

        bool ok = true;
        for (int step = 0; step < 10000 && ok; ++step)
        {
            switch (op (rng))
            {
                case 0: c.addPoint (xy (rng), xy (rng), (fx::Curve::Weight) (rng() % 3)); break;
                case 1: if (c.size() > 0) c.removePoint (rng() % c.size()); break;
                case 2: if (c.size() > 0) c.movePoint (rng() % c.size(), xy (rng), xy (rng)); break;
                case 3: if (c.size() > 0) c.setWeight (rng() % c.size(), (fx::Curve::Weight) (rng() % 3)); break;
                case 4: c.flipH(); break;
                case 5: c.nudge (xy (rng)); break;
            }

            if (c.size() < 2 || c.size() > fx::Curve::Capacity) { ok = false; break; }
            for (std::size_t i = 0; i < c.size(); ++i)
            {
                if (! std::isfinite (c.point (i).x) || ! std::isfinite (c.point (i).y)
                 || c.point (i).x < 0.0f || c.point (i).x > 1.0f
                 || c.point (i).y < 0.0f || c.point (i).y > 1.0f) { ok = false; break; }
                if (i > 0 && c.point (i).x < c.point (i - 1).x) { ok = false; break; }
            }
        }
        check (ok, "C6 curve invariants hold after 10000 random edits");

        bool finite = true;
        for (int i = 0; i <= 2000 && finite; ++i)
            if (! std::isfinite (c.evaluate (i / 2000.0f))) finite = false;
        check (finite, "C6 curve evaluates finite after random edits");
    }

    // --- Curve: evaluate cannot allocate (C7) ---
    {
        fx::Curve c;
        c.addPoint (0.33f, 0.7f, fx::Curve::Weight::soft);

        const auto before = g_allocs;
        float acc = 0.0f;
        for (int i = 0; i < 100000; ++i)
            acc += c.evaluate (i * 0.00001f);
        const bool noAlloc = (g_allocs == before);
        check (noAlloc, "C7 curve evaluate allocates nothing");
        check (std::isfinite (acc), "C7 curve evaluate loop runs");
    }

    // --- Curve: LUT matches direct evaluation (C8) ---
    {
        fx::Curve c;
        c.addPoint (0.2f, 0.9f, fx::Curve::Weight::soft);
        c.addPoint (0.5f, 0.3f, fx::Curve::Weight::soft);
        c.addPoint (0.8f, 0.7f, fx::Curve::Weight::medium);

        float maxErr = 0.0f;
        for (int i = 0; i < 4096; ++i)
        {
            const auto p = i / 4096.0f;
            maxErr = std::max (maxErr, std::abs (c.evaluateFast (p) - c.evaluate (p)));
        }
        check (maxErr < 1e-3f, "C8 curve LUT matches direct evaluate within 1e-3");
    }

    // --- Curve: flip / repeat / nudge (C9) ---
    {
        fx::Curve c;
        c.addPoint (0.25f, 0.8f, fx::Curve::Weight::soft);
        c.addPoint (0.75f, 0.2f, fx::Curve::Weight::hard);

        auto original = c.serialize();

        fx::Curve flipped = c;
        flipped.flipH();
        flipped.flipH();
        check (flipped.serialize() == original, "C9 curve flipH twice returns original");

        fx::Curve rep = c;
        rep.repeat (2);
        check (approx (rep.evaluate (0.25f), rep.evaluate (0.75f), 1e-6f), "C9 curve repeat(2) has period 0.5");

        fx::Curve nudged = c;
        nudged.nudge (0.1f);
        bool ok = true;
        for (int i = 0; i <= 100; ++i)
        {
            const auto p = i / 100.0f;
            const auto shifted = p - 0.1f < 0.0f ? p - 0.1f + 1.0f : p - 0.1f;
            if (! approx (nudged.evaluate (p), c.evaluate (shifted), 1e-5f)) { ok = false; break; }
        }
        check (ok, "C9 curve nudge shifts the waveform cyclically");
    }

    // --- Curve: minimum point count and capacity are enforced ---
    {
        fx::Curve c;
        while (c.size() > 2)
            c.removePoint (c.size() - 1);
        check (c.size() == 2, "curve stops at 2 points");
        check (! c.removePoint (0), "curve remove below 2 points rejected");

        fx::Curve big;
        int added = 0;
        for (int i = 0; i < fx::Curve::Capacity + 50; ++i)
            if (big.addPoint ((i + 1) * 0.001f, 0.5f)) ++added;
        // The default curve already holds 2 points, so Capacity - 2 adds fit.
        check (added == (int) fx::Curve::Capacity - 2, "curve addPoint respects capacity");
        check (big.size() == fx::Curve::Capacity, "curve fills to capacity");
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
