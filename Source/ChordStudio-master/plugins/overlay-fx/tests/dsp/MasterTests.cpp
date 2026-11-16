// Overlay Master: metering against EBU Tech 3341 / 3342 cases (synthesised
// here, same signals as the EBU test set), then the Master's modules.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "fx/Crossover.h"
#include "fx/Dither.h"
#include "fx/Loudness.h"
#include "fx/MasterLimiter.h"
#include "../../plugins/overlay_master/Source/PluginProcessor.h"
#include "../../plugins/overlay_master/Source/Presets.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

juce::AudioProcessorEditor* overlay::master::MasterProcessor::createEditor() { return nullptr; }

namespace
{
    int checks = 0, failures = 0;

    void check (bool ok, const juce::String& what)
    {
        ++checks;
        if (! ok) ++failures;
        std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    }

    constexpr double pi = 3.14159265358979323846;

    // A run of 1 kHz stereo sine segments: { dBFS (peak), seconds }.
    struct Seg { double dbfs, seconds; };

    std::vector<std::vector<float>> tones (const std::vector<Seg>& segs, double sr, double hz = 1000.0, double phase = 0.0)
    {
        std::vector<float> l;
        double t = 0.0;
        for (const auto& s : segs)
        {
            const double a = std::pow (10.0, s.dbfs / 20.0);
            const auto n = (size_t) std::llround (s.seconds * sr);
            for (size_t i = 0; i < n; ++i, t += 1.0)
                l.push_back ((float) (a * std::sin (2.0 * pi * hz * t / sr + phase)));
        }
        return { l, l };
    }

    template <class F>
    void feed (fx::LoudnessMeter& m, const std::vector<std::vector<float>>& x, int block, F&& atBlock)
    {
        const int n = (int) x[0].size();
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            const float* ch[2] = { x[0].data() + pos, x[1].data() + pos };
            m.process (ch, 2, len);
            atBlock (pos + len);
        }
    }

    struct Result
    {
        float i, l, tp;
        float integrated() const { return i; }
        float lra() const { return l; }
        float truePeakMaxDbtp() const { return tp; }
    };

    Result measure (const std::vector<std::vector<float>>& x, double sr, int block = 512)
    {
        auto m = std::make_unique<fx::LoudnessMeter>();
        m->prepare (sr, 2);
        feed (*m, x, block, [] (int) {});
        return { m->integrated(), m->lra(), m->truePeakMaxDbtp() };
    }

    juce::String f2 (double v) { return juce::String (v, 2); }

    void metering()
    {
        std::printf ("\n== Loudness metering (EBU Tech 3341 / 3342, synthesised) ==\n");

        for (double sr : { 48000.0, 44100.0 })
        {
            const auto tag = " @ " + juce::String ((int) sr) + " Hz";
            {   // 3341 case 1 / 2: steady -23 and -33 dBFS tones.
                for (double lvl : { -23.0, -33.0 })
                {
                    auto mp = std::make_unique<fx::LoudnessMeter>(); auto& m = *mp; m.prepare (sr, 2);
                    float mom = 0, st = 0;
                    feed (m, tones ({ { lvl, 20.0 } }, sr), 480, [&] (int) { mom = m.momentary(); st = m.shortTerm(); });
                    check (std::abs (mom - lvl) < 0.1 && std::abs (st - lvl) < 0.1 && std::abs (m.integrated() - lvl) < 0.1,
                           "1 kHz at " + f2 (lvl) + " dBFS: M " + f2 (mom) + ", S " + f2 (st) + ", I " + f2 (m.integrated()) + " LUFS" + tag);
                }
            }
            {   // 3341 case 3: -36 / -23 / -36 -> I = -23 (relative gate drops the quiet parts).
                auto m = measure (tones ({ { -36, 10 }, { -23, 60 }, { -36, 10 } }, sr), sr);
                check (std::abs (m.integrated() + 23.0f) < 0.1f, "3341 case 3 (relative gate): I " + f2 (m.integrated()) + tag);
            }
            {   // 3341 case 4: -72 / -36 / -23 / -36 / -72 -> I = -23 (absolute + relative gate).
                auto m = measure (tones ({ { -72, 10 }, { -36, 10 }, { -23, 60 }, { -36, 10 }, { -72, 10 } }, sr), sr);
                check (std::abs (m.integrated() + 23.0f) < 0.1f, "3341 case 4 (absolute gate): I " + f2 (m.integrated()) + tag);
            }
            {   // 3341 case 5: -26 / -20 / -26 -> I = -23.
                auto m = measure (tones ({ { -26, 20 }, { -20, 20.1 }, { -26, 20 } }, sr), sr);
                check (std::abs (m.integrated() + 23.0f) < 0.1f, "3341 case 5: I " + f2 (m.integrated()) + tag);
            }
        }

        {   // Tech 3342 LRA cases (tolerance +-1 LU).
            struct L { std::vector<Seg> s; double want; const char* name; };
            for (const auto& c : { L { { { -20, 20 }, { -30, 20 } }, 10, "case 1" }, L { { { -20, 20 }, { -15, 20 } }, 5, "case 2" },
                                   L { { { -40, 20 }, { -20, 20 } }, 20, "case 3" },
                                   L { { { -50, 20 }, { -35, 20 }, { -20, 20 }, { -35, 20 }, { -50, 20 } }, 15, "case 4" } })
            {
                auto m = measure (tones (c.s, 48000.0), 48000.0);
                check (std::abs (m.lra() - c.want) <= 1.0, juce::String ("3342 ") + c.name + ": LRA " + f2 (m.lra()) + " LU (want " + f2 (c.want) + ")");
            }
        }

        {   // True peak: fs/4 sine at 45 degrees -> samples sit at 0.707 of the real peak.
            const double sr = 48000.0;
            auto x = tones ({ { -6.0, 1.0 } }, sr, sr / 4.0, pi / 4.0);
            float samplePeak = 0; for (float v : x[0]) samplePeak = std::max (samplePeak, std::abs (v));
            auto m = measure (x, sr);
            check (std::abs (m.truePeakMaxDbtp() + 6.0f) < 0.15f && 20.0f * std::log10 (samplePeak) < -8.8f,
                   "true peak of an inter-sample-peak tone: " + f2 (m.truePeakMaxDbtp()) + " dBTP (analytic -6.00; sample peak "
                       + f2 (20.0 * std::log10 (samplePeak)) + " dBFS)");
            auto y = tones ({ { -1.0, 1.0 } }, sr, 997.0);
            auto m2 = measure (y, sr);
            check (std::abs (m2.truePeakMaxDbtp() + 1.0f) < 0.1f, "true peak of a -1 dBFS 997 Hz tone: " + f2 (m2.truePeakMaxDbtp()) + " dBTP");
        }

        {   // Block size does not change anything.
            auto x = tones ({ { -30, 5 }, { -18, 5 } }, 48000.0);
            auto a = measure (x, 48000.0, 64), b = measure (x, 48000.0, 4096);
            check (a.integrated() == b.integrated() && a.lra() == b.lra() && a.truePeakMaxDbtp() == b.truePeakMaxDbtp(),
                   "block size 64 vs 4096: identical I / LRA / TP");
        }

        {   // resetIntegrated starts over.
            auto mp = std::make_unique<fx::LoudnessMeter>(); auto& m = *mp; m.prepare (48000.0, 2);
            feed (m, tones ({ { -30, 10 } }, 48000.0), 512, [] (int) {});
            m.resetIntegrated();
            feed (m, tones ({ { -20, 10 } }, 48000.0), 512, [] (int) {});
            check (std::abs (m.integrated() + 20.0f) < 0.15f, "reset integrated: " + f2 (m.integrated()) + " LUFS after reset (want -20)");
        }
    }
}

namespace
{
    // Magnitude (dB) of a real signal's DFT at bin k (direct sum; test-only).
    double dftDb (const std::vector<double>& x, int k)
    {
        double re = 0, im = 0; const double n = (double) x.size();
        for (size_t i = 0; i < x.size(); ++i) { re += x[i] * std::cos (2 * pi * k * (double) i / n); im -= x[i] * std::sin (2 * pi * k * (double) i / n); }
        return 20.0 * std::log10 (std::max (1e-12, std::sqrt (re * re + im * im)));
    }

    std::vector<float> noise (int n, uint32_t seed, float amp)
    {
        std::vector<float> v ((size_t) n);
        for (auto& x : v) { seed = seed * 1664525u + 1013904223u; x = amp * ((float) (seed >> 8) / 8388608.0f - 1.0f); }
        return v;
    }

    // Noise band-limited to 20 kHz like released music (12th-order Butterworth).
    std::vector<float> musicNoise (int n, uint32_t seed, float amp, double sr)
    {
        auto v = noise (n, seed, amp);
        auto coeffs = juce::dsp::FilterDesign<float>::designIIRLowpassHighOrderButterworthMethod (20000.0f, sr, 12);
        for (auto& c : coeffs)
        {
            juce::dsp::IIR::Filter<float> f (c);
            for (auto& x : v) x = f.processSample (x);
        }
        return v;
    }

    // Drum-like test program: decaying 60 Hz / 180 Hz hits every 250 ms over
    // noise (band-limited to 20 kHz unless fullBand).
    std::vector<std::vector<float>> program (double sr, double seconds, float level, bool fullBand = false)
    {
        const int n = (int) (sr * seconds);
        auto l = fullBand ? noise (n, 11u, 0.15f * level) : musicNoise (n, 11u, 0.15f * level, sr);
        auto r = fullBand ? noise (n, 23u, 0.15f * level) : musicNoise (n, 23u, 0.15f * level, sr);
        for (int i = 0; i < n; ++i)
        {
            const double t = std::fmod ((double) i / sr, 0.25);
            const float hit = (float) (level * std::exp (-t * 18.0) * (0.8 * std::sin (2 * pi * 60 * t) + 0.3 * std::sin (2 * pi * 180 * t)));
            l[(size_t) i] += hit; r[(size_t) i] += hit * 0.9f;
        }
        return { l, r };
    }

    float tpOf (const std::vector<std::vector<float>>& x, double sr)
    {
        auto m = std::make_unique<fx::LoudnessMeter>(); m->prepare (sr, 2);
        feed (*m, x, 512, [] (int) {});
        return m->truePeakMaxDbtp();
    }

    // Independent true-peak check: JUCE's 8x FIR equiripple oversampler (a
    // different design from the meter's and the limiter's interpolator).
    float independentTpDb (const std::vector<std::vector<float>>& x)
    {
        juce::dsp::Oversampling<float> os (2, 3, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        const int block = 1024;
        os.initProcessing ((size_t) block);
        float peak = 0.0f;
        juce::AudioBuffer<float> buf (2, block);
        for (size_t pos = 0; pos < x[0].size(); pos += (size_t) block)
        {
            const int n = (int) std::min ((size_t) block, x[0].size() - pos);
            buf.clear();
            for (int c = 0; c < 2; ++c) std::copy (x[(size_t) c].begin() + (long) pos, x[(size_t) c].begin() + (long) pos + n, buf.getWritePointer (c));
            juce::dsp::AudioBlock<float> blk (buf);
            auto up = os.processSamplesUp (blk.getSubBlock (0, (size_t) n));
            for (int c = 0; c < 2; ++c) for (size_t i = 0; i < up.getNumSamples(); ++i) peak = std::max (peak, std::abs (up.getChannelPointer ((size_t) c)[i]));
        }
        return 20.0f * std::log10 (std::max (1e-9f, peak));
    }

    std::vector<std::vector<float>> limit (const std::vector<std::vector<float>>& in, fx::LookaheadLimiter::Params prm, int detect = 4, int block = 512)
    {
        auto lim = std::make_unique<fx::LookaheadLimiter>();
        lim->prepare (48000.0); lim->setDetectFactor (detect); lim->setParams (prm);
        auto out = in;
        for (size_t pos = 0; pos < out[0].size(); pos += (size_t) block)
        {
            const int n = (int) std::min ((size_t) block, out[0].size() - pos);
            lim->process (out[0].data() + pos, out[1].data() + pos, n);
        }
        return out;
    }

    void blocks()
    {
        std::printf ("\n== Crossover ==\n");
        for (int bands = 1; bands <= 4; ++bands)
        {
            fx::Crossover x; x.prepare (48000.0); x.setBands (bands, 120.0f, 1000.0f, 6000.0f);
            const int n = 8192;
            std::vector<double> sum ((size_t) n);
            float out[4];
            for (int i = 0; i < n; ++i) { x.split (0, i == 0 ? 1.0f : 0.0f, out); double s = 0; for (int b = 0; b < bands; ++b) s += out[b]; sum[(size_t) i] = s; }
            double worst = 0;
            for (int k : { 1, 3, 10, 20, 50, 100, 170, 300, 700, 1000, 2000, 3000, 4000 }) worst = std::max (worst, std::abs (dftDb (sum, k)));
            check (worst < 0.01, juce::String (bands) + " band(s): bands sum flat within " + juce::String (worst, 4) + " dB (20 Hz - 23 kHz)");
        }
        {
            fx::Crossover x; x.prepare (48000.0); x.setBands (4, 120.0f, 1000.0f, 6000.0f);
            double e[4] {};
            float out[4];
            for (int i = 0; i < 48000; ++i) { x.split (0, (float) std::sin (2 * pi * 400.0 * i / 48000.0), out); if (i > 4800) for (int b = 0; b < 4; ++b) e[b] += out[b] * out[b]; }
            const double tot = e[0] + e[1] + e[2] + e[3];
            check (e[1] / tot > 0.95, "400 Hz tone lands in band 2 of 120/1000/6000: " + juce::String (100.0 * e[1] / tot, 1) + " % of its energy");
        }

        std::printf ("\n== Maximizer (look-ahead true-peak limiter) ==\n");
        const double sr = 48000.0;
        auto prog = program (sr, 6.0, 0.5f);
        for (int mode = 0; mode < 3; ++mode)
            for (int det : { 4, 16 })
            {
                fx::LookaheadLimiter::Params p; p.thresholdDb = -12.0f; p.ceilingDb = -1.0f; p.mode = (fx::LookaheadLimiter::Mode) mode;
                auto out = limit (prog, p, det);
                float sp = 0; for (auto& c : out) for (float v : c) sp = std::max (sp, std::abs (v));
                const float tp = tpOf (out, sr), tpInd = independentTpDb (out);
                check (tp <= -0.9f && tpInd <= -0.9f && 20 * std::log10 (sp) <= -1.0f + 1e-3f,
                       juce::String ("mode ") + (mode == 0 ? "Clean" : mode == 1 ? "Smooth" : "Punch") + ", " + juce::String (det) + "x detect, +12 dB drive: output "
                           + f2 (tp) + " dBTP (8x FIR check " + f2 (tpInd) + "), sample peak " + f2 (20 * std::log10 (sp)) + " dBFS (ceiling -1)");
            }
        {   // Known limit, reported not failed: white noise with full energy up to
            // 24 kHz is where any finite interpolator under-reads.
            fx::LookaheadLimiter::Params p; p.thresholdDb = -12.0f; p.ceilingDb = -1.0f;
            auto out = limit (program (sr, 6.0, 0.5f, true), p);
            std::printf ("    (info) full-band white noise (energy to 24 kHz): 8x FIR check %s dBTP, ceiling -1\n", f2 (independentTpDb (out)).toRawUTF8());
        }
        {   // Latency: an impulse comes out exactly latencySamples() later, untouched below the ceiling.
            fx::LookaheadLimiter lim; lim.prepare (sr);
            fx::LookaheadLimiter::Params p; p.ceilingDb = -1.0f; lim.setParams (p);
            std::vector<float> l (1024, 0.0f), r (1024, 0.0f); l[10] = r[10] = 0.5f;
            lim.process (l.data(), r.data(), 1024);
            const int at = (int) (std::max_element (l.begin(), l.end()) - l.begin());
            check (at == 10 + lim.latencySamples() && std::abs (l[(size_t) at] - 0.5f) < 1e-6f,
                   "latency: impulse out at +" + juce::String (at - 10) + " samples (reports " + juce::String (lim.latencySamples()) + "), unchanged below the ceiling");
        }
        {   // Stereo link: loud left only.
            std::vector<std::vector<float>> in { program (sr, 2.0, 0.9f)[0], std::vector<float> ((size_t) (sr * 2.0), 0.0f) };
            for (size_t i = 0; i < in[1].size(); ++i) in[1][i] = 0.1f * (float) std::sin (2 * pi * 500.0 * (double) i / sr);
            fx::LookaheadLimiter::Params p; p.thresholdDb = -6.0f; p.ceilingDb = -1.0f;
            p.link = 1.0f; auto linked = limit (in, p);
            p.link = 0.0f; auto free = limit (in, p);
            auto rms = [] (const std::vector<float>& v) { double s = 0; for (float x : v) s += x * x; return std::sqrt (s / (double) v.size()); };
            const double drivenR = 0.1 * 2.0 / std::sqrt (2.0);
            check (rms (free[1]) > 0.99 * drivenR && rms (linked[1]) < 0.9 * drivenR,
                   "stereo link: quiet right channel RMS " + juce::String (rms (free[1]), 4) + " unlinked vs " + juce::String (rms (linked[1]), 4) + " linked");
        }
        {   // Transient emphasis raises the crest factor of the limited output.
            fx::LookaheadLimiter::Params p; p.thresholdDb = -10.0f; p.ceilingDb = -1.0f;
            auto crest = [] (const std::vector<std::vector<float>>& v) { double s = 0, pk = 0; for (float x : v[0]) { s += x * x; pk = std::max (pk, (double) std::abs (x)); } return 20 * std::log10 (pk / std::sqrt (s / (double) v[0].size())); };
            auto a = limit (prog, p); p.transient = 1.0f; auto b = limit (prog, p);
            check (crest (b) > crest (a) + 0.5, "transient emphasis: crest factor " + f2 (crest (a)) + " -> " + f2 (crest (b)) + " dB");
        }
        {   // Block size independence.
            fx::LookaheadLimiter::Params p; p.thresholdDb = -12.0f; p.mode = fx::LookaheadLimiter::Mode::smooth; p.transient = 0.5f;
            auto a = limit (prog, p, 4, 64), b = limit (prog, p, 4, 4096);
            float d = 0; for (size_t i = 0; i < a[0].size(); ++i) d = std::max (d, std::abs (a[0][i] - b[0][i]));
            check (d < 1e-6f, "block size 64 vs 4096: max difference " + juce::String (d, 8));
        }

        std::printf ("\n== Dither ==\n");
        {
            const int n = 1 << 15;
            std::vector<double> errFlat ((size_t) n), errShaped ((size_t) n);
            bool onGrid = true;
            for (int shaped = 0; shaped < 2; ++shaped)
            {
                fx::Dither d; d.setBits (16); d.setShaped (shaped == 1);
                for (int i = 0; i < n; ++i)
                {
                    const float x = 0.25f * (float) std::sin (2 * pi * 1000.0 * i / 48000.0);
                    const float y = d.processSample (0, x);
                    const double k = (double) y * 32768.0;
                    onGrid = onGrid && std::abs (k - std::round (k)) < 1e-6;
                    (shaped ? errShaped : errFlat)[(size_t) i] = (double) y - (double) x;
                }
            }
            auto bandPower = [&] (const std::vector<double>& e, double lo, double hi)
            {
                double s = 0; int cnt = 0;
                for (int k = (int) (lo / 48000.0 * n); k < (int) (hi / 48000.0 * n); k += 7) { s += std::pow (10.0, dftDb (e, k) / 10.0); ++cnt; }
                return 10 * std::log10 (s / cnt);
            };
            const double lowFlat = bandPower (errFlat, 200, 3000), lowShaped = bandPower (errShaped, 200, 3000);
            const double hiFlat = bandPower (errFlat, 18000, 23000), hiShaped = bandPower (errShaped, 18000, 23000);
            check (onGrid, "16-bit output lies exactly on the 1/32768 grid");
            check (lowShaped < lowFlat - 10.0 && hiShaped > hiFlat, "noise shaping: 0.2-3 kHz noise " + f2 (lowShaped - lowFlat) + " dB vs flat TPDF, 18-23 kHz " + f2 (hiShaped - hiFlat) + " dB");
        }
    }
}

namespace
{
    using Master = overlay::master::MasterProcessor;
    using Sig = std::vector<std::vector<float>>;

    void setP (Master& m, const juce::String& id, float real)
    {
        auto* prm = dynamic_cast<juce::RangedAudioParameter*> (m.apvts.getParameter (id));
        if (prm == nullptr) { std::printf ("  [FAIL] unknown param %s\n", id.toRawUTF8()); ++failures; return; }
        prm->setValueNotifyingHost (prm->convertTo0to1 (real));
    }

    // The plugin's factory defaults leave the EQ and the maximizer on, and the
    // maximizer's input drive is -threshold (default -4 dB) with 60 samples of
    // look-ahead. A module test must therefore start from an explicit bypass:
    // built from the defaults it would measure the EQ and +4 dB of maximizer
    // drive on top of the module it turned on.
    void bypassAll (Master& m)
    {
        for (auto id : { "eqOn", "deqOn", "dynOn", "excOn", "imgOn", "maxOn", "ditherOn", "compare", "refMonitor" })
            setP (m, id, 0.0f);
        for (int n = 1; n <= 8; ++n)
            setP (m, "eq" + juce::String (n) + "On", 0.0f);
    }

    Sig run (Master& m, const Sig& in, int block = 512, double sr = 48000.0)
    {
        m.setPlayConfigDetails (2, 2, sr, block);
        m.prepareToPlay (sr, block);
        Sig out = in;
        juce::MidiBuffer midi;
        for (size_t pos = 0; pos < out[0].size(); pos += (size_t) block)
        {
            const int n = (int) std::min ((size_t) block, out[0].size() - pos);
            float* ch[2] = { out[0].data() + pos, out[1].data() + pos };
            juce::AudioBuffer<float> buf (ch, 2, n);
            m.processBlock (buf, midi);
        }
        return out;
    }

    Sig sine (double hz, double dbfs, double seconds, double sr = 48000.0, bool antiPhase = false)
    {
        const double a = std::pow (10.0, dbfs / 20.0);
        const int n = (int) (sr * seconds);
        Sig s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
        for (int i = 0; i < n; ++i) { const float v = (float) (a * std::sin (2 * pi * hz * i / sr)); s[0][(size_t) i] = v; s[1][(size_t) i] = antiPhase ? -v : v; }
        return s;
    }

    Sig add (const Sig& a, const Sig& b)
    {
        Sig o = a;
        for (int c = 0; c < 2; ++c) for (size_t i = 0; i < o[0].size(); ++i) o[(size_t) c][i] += b[(size_t) c][i];
        return o;
    }

    // Level (dB) of the component at `hz` in channel c over the last `seconds` (quadrature demodulation).
    double toneDb (const Sig& x, double hz, int c = 0, double seconds = 0.5, double sr = 48000.0)
    {
        const auto& v = x[(size_t) c];
        const size_t n = (size_t) (seconds * sr), start = v.size() - n;
        double re = 0, im = 0;
        for (size_t i = 0; i < n; ++i) { const double ph = 2 * pi * hz * (double) (start + i) / sr; re += v[start + i] * std::cos (ph); im += v[start + i] * std::sin (ph); }
        return 20 * std::log10 (std::max (1e-12, 2 * std::sqrt (re * re + im * im) / (double) n));
    }

    double rmsDb (const std::vector<float>& v, size_t from = 0)
    {
        double s = 0; for (size_t i = from; i < v.size(); ++i) s += (double) v[i] * v[i];
        return 10 * std::log10 (std::max (1e-20, s / (double) (v.size() - from)));
    }

    void masterModules()
    {
        std::printf ("\n== Overlay Master modules ==\n");
        const double sr = 48000.0;

        {   // Everything off: bit-exact pass-through, no latency.
            Master m; bypassAll (m);
            auto in = add (sine (440, -12, 1), Sig { noise (48000, 5u, 0.05f), noise (48000, 9u, 0.05f) });
            auto out = run (m, in);
            float d = 0; for (int c = 0; c < 2; ++c) for (size_t i = 0; i < in[0].size(); ++i) d = std::max (d, std::abs (out[(size_t) c][i] - in[(size_t) c][i]));
            check (d == 0.0f && m.getLatencySamples() == 0, "all modules off: bit-exact pass-through, latency " + juce::String (m.getLatencySamples()));
        }

        {   // EQ: bell, mid/side routing, low cut, and the display curve matches the audio.
            Master m; bypassAll (m); setP (m, "eqOn", 1); setP (m, "eq4On", 1); setP (m, "eq4Type", 0); setP (m, "eq4Freq", 1000); setP (m, "eq4Gain", 6); setP (m, "eq4Q", 1);
            auto out = run (m, sine (1000, -20, 1));
            const double g = toneDb (out, 1000) + 20.0;
            check (std::abs (g - 6.0) < 0.1, "EQ bell +6 dB at 1 kHz: measured " + f2 (g) + " dB");
            overlay::master::dsp::EqModule disp; disp.prepare (sr); disp.setBands (m.eqBandsNow());
            check (std::abs (disp.responseDb (1000, 0) - g) < 0.05 && std::abs (disp.responseDb (250, 0) - (toneDb (run (m, sine (250, -20, 1)), 250) + 20)) < 0.05,
                   "EQ display curve = measured gain (1 kHz " + f2 (disp.responseDb (1000, 0)) + " dB, 250 Hz " + f2 (disp.responseDb (250, 0)) + " dB)");

            setP (m, "eq4Ch", 2);   // side only
            const double mono = toneDb (run (m, sine (1000, -20, 1)), 1000) + 20, anti = toneDb (run (m, sine (1000, -20, 1, sr, true)), 1000) + 20;
            check (std::abs (mono) < 0.05 && std::abs (anti - 6.0) < 0.1, "side-only band: mono tone " + f2 (mono) + " dB, anti-phase tone " + f2 (anti) + " dB");
            setP (m, "eq4Ch", 1);   // mid only
            const double mono2 = toneDb (run (m, sine (1000, -20, 1)), 1000) + 20, anti2 = toneDb (run (m, sine (1000, -20, 1, sr, true)), 1000) + 20;
            check (std::abs (mono2 - 6.0) < 0.1 && std::abs (anti2) < 0.05, "mid-only band: mono tone " + f2 (mono2) + " dB, anti-phase tone " + f2 (anti2) + " dB");

            Master c; bypassAll (c); setP (c, "eqOn", 1); setP (c, "eq1On", 1); setP (c, "eq1Type", 3); setP (c, "eq1Freq", 100); setP (c, "eq1Slope", 1);
            const double at50 = toneDb (run (c, sine (50, -20, 1)), 50) + 20, at400 = toneDb (run (c, sine (400, -20, 1)), 400) + 20;
            check (at50 < -18.0 && std::abs (at400) < 0.2, "low cut 100 Hz, 24 dB/oct: 50 Hz " + f2 (at50) + " dB, 400 Hz " + f2 (at400) + " dB");
        }

        {   // Dynamic EQ: cuts only when the band is loud.
            auto dyn = [&] (double level)
            {
                Master m; bypassAll (m); setP (m, "deqOn", 1); setP (m, "deq1On", 1); setP (m, "deq1Freq", 3000); setP (m, "deq1Q", 1.5f);
                setP (m, "deq1Thresh", -30); setP (m, "deq1Range", -6); setP (m, "deq3On", 0);
                return toneDb (run (m, sine (3000, level, 1.5)), 3000) - level;
            };
            const double loud = dyn (-6), quiet = dyn (-50);
            check (loud < -5.5 && loud > -6.5 && std::abs (quiet) < 0.1, "dynamic EQ -6 dB range: loud 3 kHz " + f2 (loud) + " dB, quiet " + f2 (quiet) + " dB");
        }

        {   // Multiband dynamics: only the band over its threshold moves; neutral bands sum flat.
            Master m; bypassAll (m); setP (m, "dynOn", 1); setP (m, "dyn1Thresh", -30); setP (m, "dyn1Ratio", 4);
            const auto in = add (sine (60, -10, 2), sine (5000, -10, 2));
            const auto out = run (m, in);
            const double low = toneDb (out, 60) + 10, high = toneDb (out, 5000) + 10;
            check (low < -10.0 && std::abs (high) < 0.1, "band 1 at 4:1, -30 dB: 60 Hz " + f2 (low) + " dB, 5 kHz " + f2 (high) + " dB");
            Master n; bypassAll (n); setP (n, "dynOn", 1); setP (n, "dynMix", 0.5f);
            double worst = 0; for (double f : { 120.0, 1000.0, 6000.0, 300.0 }) worst = std::max (worst, std::abs (toneDb (run (n, sine (f, -20, 1)), f) + 20));
            check (worst < 0.02, "neutral bands, 50 % mix: flat at the crossovers within " + juce::String (worst, 3) + " dB");
        }

        {   // Exciter: harmonics only from the band that is driven; latency reported.
            Master m; bypassAll (m); setP (m, "excOn", 1); setP (m, "exc2Mix", 1); setP (m, "exc2Drive", 18);
            const auto out = run (m, sine (500, -12, 1.5));
            const double h3 = toneDb (out, 1500) - toneDb (out, 500);
            const auto out2 = run (m, sine (4000, -12, 1.5));
            const double h3b = toneDb (out2, 12000) - toneDb (out2, 4000);
            check (h3 > -40.0 && h3b < -90.0, "exciter band 2 driven: 500 Hz 3rd harmonic " + f2 (h3) + " dBc; 4 kHz tone (band 3, amount 0) " + f2 (h3b) + " dBc");
            check (m.getLatencySamples() > 0, "exciter latency reported: " + juce::String (m.getLatencySamples()) + " samples");
        }

        {   // Imager: width 0 = mono, 2 = double side; mono-below removes low side only.
            Sig st { noise (96000, 3u, 0.2f), noise (96000, 7u, 0.2f) };
            Master a; bypassAll (a); setP (a, "imgOn", 1); for (int k = 1; k <= 4; ++k) setP (a, "img" + juce::String (k) + "Width", 0.0f);
            const auto mono = run (a, st);
            float d = 0; for (size_t i = 0; i < mono[0].size(); ++i) d = std::max (d, std::abs (mono[0][i] - mono[1][i]));
            Master b; bypassAll (b); setP (b, "imgOn", 1); for (int k = 1; k <= 4; ++k) setP (b, "img" + juce::String (k) + "Width", 2.0f);
            const auto wide = run (b, st);
            auto sideDb = [] (const Sig& x) { std::vector<float> s (x[0].size()); for (size_t i = 0; i < s.size(); ++i) s[i] = 0.5f * (x[0][i] - x[1][i]); return rmsDb (s, 4800); };
            check (d == 0.0f && std::abs (sideDb (wide) - sideDb (st) - 6.02) < 0.1, "imager: width 0 gives L == R; width 200 % side +" + f2 (sideDb (wide) - sideDb (st)) + " dB");
            Master c; bypassAll (c); setP (c, "imgOn", 1); setP (c, "imgMono", 150);
            const double lowSide = toneDb (run (c, sine (50, -12, 1, sr, true)), 50) + 12, midSide = toneDb (run (c, sine (1000, -12, 1, sr, true)), 1000) + 12;
            check (lowSide < -15 && std::abs (midSide) < 0.1, "mono below 150 Hz: side at 50 Hz " + f2 (lowSide) + " dB, at 1 kHz " + f2 (midSide) + " dB");
        }

        {   // Maximizer in the processor: louder, ceiling held, latency reported.
            Master m; bypassAll (m); setP (m, "maxOn", 1); setP (m, "maxThresh", -10); setP (m, "maxCeiling", -1);
            auto in = program (sr, 6.0, 0.3f);
            const auto out = run (m, in);
            const float tp = tpOf (out, sr), inLufs = measure (in, sr).integrated(), outLufs = measure (out, sr).integrated();
            check (tp <= -0.9f && outLufs > inLufs + 6.0f && m.getLatencySamples() > 0,
                   "maximizer -10 dB: " + f2 (inLufs) + " -> " + f2 (outLufs) + " LUFS, " + f2 (tp) + " dBTP, latency " + juce::String (m.getLatencySamples()));
            check (std::abs (m.outputMeter().integrated() - outLufs) < 0.15f, "plugin's own integrated meter agrees: " + f2 (m.outputMeter().integrated()) + " vs offline " + f2 (outLufs));
        }

        {   // Latency adds up and Compare stays aligned + loudness-matched.
            Master m; bypassAll (m); setP (m, "excOn", 1); setP (m, "maxOn", 1); setP (m, "maxThresh", -12);
            auto in = program (sr, 8.0, 0.2f);
            run (m, in);
            Master ex; bypassAll (ex); setP (ex, "excOn", 1); run (ex, sine (1000, -20, 0.1));
            Master mx; bypassAll (mx); setP (mx, "maxOn", 1); setP (mx, "maxThresh", -12); run (mx, sine (1000, -20, 0.1));
            check (m.getLatencySamples() == ex.getLatencySamples() + mx.getLatencySamples(), "latency = exciter " + juce::String (ex.getLatencySamples()) + " + maximizer "
                       + juce::String (mx.getLatencySamples()) + " = " + juce::String (m.getLatencySamples()));
            setP (m, "compare", 1);
            m.setPlayConfigDetails (2, 2, sr, 512);
            Sig out = in;
            juce::MidiBuffer midi;
            float processedLufs = m.outputMeter().shortTerm();
            for (size_t pos = 0; pos < out[0].size(); pos += 512)
            {
                const int n = (int) std::min ((size_t) 512, out[0].size() - pos);
                float* ch[2] = { out[0].data() + pos, out[1].data() + pos };
                juce::AudioBuffer<float> buf (ch, 2, n);
                m.processBlock (buf, midi);
            }
            processedLufs = m.outputMeter().shortTerm();
            Sig tail { std::vector<float> (out[0].end() - 144000, out[0].end()), std::vector<float> (out[1].end() - 144000, out[1].end()) };
            const float heard = measure (tail, sr).integrated();
            // Heard signal = the input, delayed by the latency, times the match gain.
            const int lat = m.getLatencySamples();
            const float gain = juce::Decibels::decibelsToGain (m.compareMatchDb());
            float err = 0; for (size_t i = out[0].size() - 48000; i < out[0].size(); ++i) err = std::max (err, std::abs (out[0][i] - in[0][i - (size_t) lat] * gain));
            check (std::abs (heard - processedLufs) < 0.5f && err < 1e-3f, "compare: heard " + f2 (heard) + " LUFS vs master " + f2 (processedLufs)
                       + " LUFS; it is the input delayed " + juce::String (lat) + " samples x " + f2 (m.compareMatchDb()) + " dB (max error " + juce::String (err, 5) + ")");
        }

        {   // Module order matters and survives save/restore.
            auto render = [&] (const juce::StringArray& order)
            {
                Master m; bypassAll (m); setP (m, "eqOn", 1); setP (m, "eq4On", 1); setP (m, "eq4Gain", 12); setP (m, "eq4Freq", 800);
                setP (m, "excOn", 1); setP (m, "exc2Mix", 1); setP (m, "exc2Drive", 12);
                m.setChainOrder (order);
                return run (m, sine (800, -12, 1));
            };
            const auto a = render ({ "eq", "deq", "dyn", "exc", "img" }), b = render ({ "exc", "eq", "deq", "dyn", "img" });
            float d = 0; for (size_t i = 0; i < a[0].size(); ++i) d = std::max (d, std::abs (a[0][i] - b[0][i]));
            Master s; s.setChainOrder ({ "img", "exc" });
            juce::MemoryBlock mb; s.getStateInformation (mb);
            Master t; t.setStateInformation (mb.getData(), (int) mb.getSize());
            check (d > 0.01f && t.chainOrder().joinIntoString (",") == "img,exc,eq,deq,dyn",
                   "EQ before vs after the exciter differs (max " + juce::String (d, 3) + "); order restored as " + t.chainOrder().joinIntoString (","));
        }

        {   // Dither in the processor: 16-bit grid.
            Master m; bypassAll (m); setP (m, "ditherOn", 1); setP (m, "ditherBits", 0);
            const auto out = run (m, sine (1000, -20, 0.5));
            bool grid = true; for (float v : out[0]) { const double k = (double) v * 32768.0; grid = grid && std::abs (k - std::round (k)) < 1e-6; }
            check (grid, "dither 16-bit: every output sample on the 1/32768 grid");
        }

        {   // Whole chain: block-size independent, finite, and its cost.
            auto full = [&] (int block)
            {
                Master m;
                for (auto id : { "eqOn", "deqOn", "dynOn", "excOn", "imgOn", "maxOn" }) setP (m, id, 1);
                setP (m, "eq3Gain", 3); setP (m, "dyn2Thresh", -24); setP (m, "exc3Mix", 0.3f); setP (m, "img4Width", 1.4f); setP (m, "maxThresh", -8);
                setP (m, "maxOversample", 3);
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                auto out = run (m, program (sr, 10.0, 0.3f), block);
                return std::make_pair (out, (juce::Time::getMillisecondCounterHiRes() - t0) / 10000.0);
            };
            const auto a = full (64), b = full (512);
            float d = 0; bool finite = true;
            for (size_t i = 0; i < a.first[0].size(); ++i) { d = std::max (d, std::abs (a.first[0][i] - b.first[0][i])); finite = finite && std::isfinite (a.first[0][i]); }
            check (d < 1e-5f && finite, "all modules on: block 64 vs 512 max difference " + juce::String (d, 7));
            std::printf ("    (info) all modules on, 16x true-peak detection: %.1f %% of real time (one core, this machine)\n", b.second * 100.0);
        }

        {   // Presets load without unknown ids (the contract test checks values).
            int unknown = 0;
            for (int i = 0; i < overlay::master::getNumPresets(); ++i)
            {
                const auto& pr = overlay::master::getPresets()[i];
                Master m;
                for (int k = 0; k < pr.numValues; ++k) if (m.apvts.getParameter (pr.values[k].id) == nullptr) { ++unknown; std::printf ("    unknown %s in %s\n", pr.values[k].id, pr.name); }
            }
            check (unknown == 0, juce::String (overlay::master::getNumPresets()) + " presets, every id exists");
        }
    }

    void writeWav (const juce::File& f, const Sig& x, double sr)
    {
        f.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), sr, 2, 24, {}, 0));
        const float* ch[2] = { x[0].data(), x[1].data() };
        w->writeFromFloatArrays (ch, 2, (int) x[0].size());
    }

    void references()
    {
        std::printf ("\n== References ==\n");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("overlay_master_tests");
        dir.createDirectory();
        const auto f = dir.getChildFile ("ref_44k.wav");
        writeWav (f, sine (1000, -20, 4, 44100.0), 44100.0);

        overlay::master::ReferenceLibrary lib;
        juce::String err;
        auto ref = lib.analyse (f, 48000.0, err);
        const auto& a = ref->audio;
        Sig rs { std::vector<float> (a.getReadPointer (0), a.getReadPointer (0) + a.getNumSamples()), std::vector<float> (a.getReadPointer (1), a.getReadPointer (1) + a.getNumSamples()) };
        rs[0].resize (rs[0].size() - 4800); rs[1].resize (rs[1].size() - 4800);   // skip the interpolator's tail
        const double at1000 = toneDb (rs, 1000.0, 0, 1.0), at1088 = toneDb (rs, 1088.4, 0, 1.0);
        check (err.isEmpty() && std::abs (a.getNumSamples() - 4 * 48000) <= 2 && std::abs (at1000 + 20.0) < 0.1 && at1088 < -50.0,
               "44.1 kHz file at a 48 kHz session: " + juce::String (a.getNumSamples()) + " samples; 1000 Hz at " + f2 (at1000) + " dB, 1088 Hz (unresampled pitch) " + f2 (at1088) + " dB");
        check (std::abs (ref->lufs + 20.0f) < 0.15f && std::abs (ref->truePeak + 20.0f) < 0.1f, "reference analysis: " + f2 (ref->lufs) + " LUFS, " + f2 (ref->truePeak) + " dBTP (want -20 / -20)");
        const int peakBand = (int) (std::max_element (ref->tonal.begin(), ref->tonal.end()) - ref->tonal.begin());
        check (overlay::master::TonalBalance::bandLowHz (peakBand) <= 1000.0f && overlay::master::TonalBalance::bandLowHz (peakBand + 1) >= 1000.0f,
               "tonal balance of a 1 kHz tone peaks in the band holding 1 kHz (" + f2 (overlay::master::TonalBalance::bandLowHz (peakBand)) + " - "
                   + f2 (overlay::master::TonalBalance::bandLowHz (peakBand + 1)) + " Hz)");
        lib.analyse (dir.getChildFile ("missing.wav"), 48000.0, err);
        check (err.contains ("missing.wav"), "missing file reports: " + err);

        // Processor: load (async), monitor with level match, save / restore by path.
        Master m;
        m.setPlayConfigDetails (2, 2, 48000.0, 512);
        m.prepareToPlay (48000.0, 512);
        m.loadReference (f);
        for (int i = 0; i < 100 && m.references().count() == 0; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        setP (m, "refMonitor", 1); setP (m, "refMatch", 1); setP (m, "target", 0);
        auto out = run (m, sine (200, -30, 2));
        const double heard = toneDb (out, 1000) - toneDb (out, 200);
        // A stereo sine's LUFS is its peak dBFS at 1 kHz, so the matched peak should equal the master's integrated loudness.
        const float master = m.outputMeter().integrated();
        check (m.references().count() == 1 && heard > 40.0 && std::abs (toneDb (out, 1000) - master) < 0.3,
               "monitor plays only the reference, level-matched to the master: 1 kHz at " + f2 (toneDb (out, 1000)) + " dB vs master " + f2 (master) + " LUFS");
        juce::MemoryBlock mb; m.getStateInformation (mb);
        Master t;
        t.setPlayConfigDetails (2, 2, 48000.0, 512);
        t.prepareToPlay (48000.0, 512);
        t.setStateInformation (mb.getData(), (int) mb.getSize());
        for (int i = 0; i < 100 && t.references().count() == 0; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        check (t.references().count() == 1 && t.references().get (0)->path == f.getFullPathName(), "session reopens with the reference (by path)");
        f.deleteFile();
        Master u; u.setStateInformation (mb.getData(), (int) mb.getSize());
        check (u.missingReferences().size() == 1, "a moved/deleted reference is reported missing and kept in the session: " + u.lastReferenceError());
        dir.deleteRecursively();
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    metering();
    blocks();
    masterModules();
    references();
    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
