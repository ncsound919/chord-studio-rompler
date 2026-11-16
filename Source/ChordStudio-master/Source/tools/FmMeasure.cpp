// Standalone measurement harness for the ChordStudio FM synth.
// Verifies the claims the operator made about the music engine:
//   (1) factory patches are actually distinguishable from each other
//   (2) a held chord's voices ring for their full envelope (no early cut)
//   (3) output never clips / goes NaN
//   (4) the per-voice polyphony limit and voice stealing
// Compiles without JUCE (the synth is pure C++).
#include "audio/fm/FMSynth.h"
#include "audio/fm/PatchLibrary.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace cs::fm;

namespace
{
    constexpr int kSr = 48000;
    constexpr int kBlock = 512;
    constexpr int kN = 2048;

    // Spectral fingerprint: 12 log-spaced band energies + centroid + peak of
    // the magnitude spectrum (via direct DFT on a length-kN window, no deps).
    struct Fingerprint
    {
        double band[12] {};
        double centroid = 0.0;
        double peak = 0.0;
    };

    Fingerprint fingerprint (const std::vector<float>& x)
    {
        const int N = kN;
        Fingerprint f;
        if ((int) x.size() < N) return f;

        // Fingerprint the LOUDEST window, not the tail. Several factory
        // envelopes (ENV_SHORT, ENV_PERC) have a sustain level of 0, so the
        // tail is silence and every one of them would fingerprint identically
        // -- a fixture that cannot distinguish them, which is the false
        // positive this avoids.
        int start = 0;
        double bestEnergy = -1.0;
        for (int s = 0; s + N <= (int) x.size(); s += N / 4)
        {
            double e = 0.0;
            for (int n = 0; n < N; ++n) e += (double) x[(size_t) (s + n)] * x[(size_t) (s + n)];
            if (e > bestEnergy) { bestEnergy = e; start = s; }
        }

        // All-zero (a silent patch) is a real result, not a match for anything.
        if (bestEnergy <= 0.0) { f.band[0] = -1.0; return f; }

        std::vector<double> mag (N / 2, 0.0);
        double total = 0.0;
        for (int k = 1; k < N / 2; ++k)
        {
            // Hann window, direct DFT of a single bin (cheap enough at 1024 bins).
            double re = 0.0, im = 0.0;
            for (int n = 0; n < N; ++n)
            {
                const double w = x[(size_t) (start + n)] * (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979 * n / (N - 1)));
                const double ph = -2.0 * 3.14159265358979 * k * n / N;
                re += w * std::cos (ph);
                im += w * std::sin (ph);
            }
            const double m = std::sqrt (re * re + im * im);
            mag[(size_t) k] = m;
            total += m;
        }
        double num = 0.0;
        double peak = 0.0;
        for (int k = 1; k < N / 2; ++k)
        {
            num += mag[(size_t) k] * k;
            peak = std::max (peak, mag[(size_t) k]);
        }
        f.centroid = total > 0.0 ? num / total : 0.0;
        f.peak = peak;

        // 12 log bands over 40 Hz..Nyquist.
        const double lo = 40.0, hi = kSr / 2.0;
        for (int b = 0; b < 12; ++b)
        {
            const double f0 = lo * std::pow (hi / lo, b / 12.0);
            const double f1 = lo * std::pow (hi / lo, (b + 1) / 12.0);
            const int k0 = (int) (f0 * N / kSr), k1 = (int) std::ceil (f1 * N / kSr);
            double s = 0.0;
            for (int k = std::max (1, k0); k < k1 && k < N / 2; ++k) s += mag[(size_t) k];
            f.band[b] = s;
        }
        return f;
    }

    double distance (const Fingerprint& a, const Fingerprint& b)
    {
        // A silent patch (band[0] = -1) is distance 1 to everything, including
        // another silent one: two patches that both render nothing are not
        // "the same sound", they are both broken.
        if (a.band[0] < 0.0 || b.band[0] < 0.0)
            return (a.band[0] < 0.0 && b.band[0] < 0.0) ? 1.0 : 1.0;

        // Cosine-ish over the band energies (scale-free) plus centroid delta.
        double dot = 0.0, na = 0.0, nb = 0.0;
        for (int i = 0; i < 12; ++i)
        {
            dot += a.band[i] * b.band[i];
            na += a.band[i] * a.band[i];
            nb += b.band[i] * b.band[i];
        }
        const double cosd = (na > 0.0 && nb > 0.0) ? dot / std::sqrt (na * nb) : 1.0;
        const double cd = std::fabs (a.centroid - b.centroid) / (kN / 2);
        return (1.0 - cosd) + cd;
    }

    double rmsOf (const std::vector<float>& v) { double s = 0.0; for (float x : v) s += (double) x * x; return v.empty() ? 0.0 : std::sqrt (s / v.size()); }

    // Renders one note for `seconds` and returns the steady-state window.
    std::vector<float> renderNote (const FMPatch& p, int midi, float vel, double seconds)
    {
        FMSynth s;
        s.prepare (kSr);
        s.setPatch (p);
        s.noteOn (midi, vel);
        const int frames = (int) (kSr * seconds);
        std::vector<float> mono;
        mono.reserve ((size_t) frames);
        std::vector<float> ch (kBlock), ch2 (kBlock);
        float* outs[2] { ch.data(), ch2.data() };
        for (int done = 0; done < frames;)
        {
            s.render (outs, 2, kBlock);
            for (int i = 0; i < kBlock && done < frames; ++i) mono.push_back (ch[(size_t) i]);
            done += kBlock;
        }
        return mono;
    }
}

int main()
{
    PatchLibrary lib;
    lib.loadFactory();
    const auto& bank = lib.patches();
    printf ("factory patches: %d\n", (int) bank.size());

    // --- (1) are the patches distinguishable? ---
    std::vector<Fingerprint> fps;
    fps.reserve (bank.size());
    double maxPeak = 0.0;
    bool nanSeen = false;
    for (const auto& lp : bank)
    {
        auto m = renderNote (lp.patch, 60, 0.85f, 1.0);
        for (float v : m) { if (!std::isfinite (v)) nanSeen = true; maxPeak = std::max (maxPeak, (double) std::fabs (v)); }
        fps.push_back (fingerprint (m));
    }
    printf ("render: peak=%.4f nan=%d\n", maxPeak, (int) nanSeen);

    // Closest pair, and how many patches are near-duplicates of another.
    double best = 1e9; int bi = -1, bj = -1;
    int dupes = 0;
    for (size_t i = 0; i < fps.size(); ++i)
        for (size_t j = i + 1; j < fps.size(); ++j)
        {
            const double d = distance (fps[(size_t) i], fps[(size_t) j]);
            if (d < best) { best = d; bi = (int) i; bj = (int) j; }
        }
    for (size_t i = 0; i < fps.size(); ++i)
        for (size_t j = i + 1; j < fps.size(); ++j)
            if (distance (fps[(size_t) i], fps[(size_t) j]) < 0.02) { dupes++; break; }
    printf ("closest pair: '%s' vs '%s' d=%.5f\n", bank[(size_t) bi].patch.name.c_str(), bank[(size_t) bj].patch.name.c_str(), best);
    printf ("patches within 0.02 of another (indistinguishable-ish): %d of %d\n", dupes, (int) bank.size());
    printf ("--- near-duplicate pairs (d < 0.05) ---\n");
    for (size_t i = 0; i < fps.size(); ++i)
        for (size_t j = i + 1; j < fps.size(); ++j)
        {
            const double d = distance (fps[(size_t) i], fps[(size_t) j]);
            if (d < 0.05)
                printf ("  %-12s / %-12s  d=%.5f  (%s, %s)\n",
                        bank[(size_t) i].patch.name.c_str(), bank[(size_t) j].patch.name.c_str(), d,
                        bank[(size_t) i].category.c_str(), bank[(size_t) j].category.c_str());
        }

    // --- (2) does a held chord's voices ring for the whole envelope? ---
    const std::array<int, 4> chord { 60, 64, 67, 71 };
    if (! bank.empty())
    {
        FMSynth s;
        s.prepare (kSr);
        s.setPatch (bank[0].patch);
        for (int n : chord) s.noteOn (n, 0.8f);
        const int hold = (int) (kSr * 1.0);
        std::vector<float> buf;
        std::vector<float> c0 (kBlock), c1 (kBlock);
        float* outs[2] { c0.data(), c1.data() };
        double peakAt[FMSynth::kMaxVoices] {};
        for (int done = 0; done < hold;)
        {
            s.render (outs, 2, kBlock);
            double p = 0.0;
            for (int i = 0; i < kBlock; ++i) p = std::max (p, (double) std::fabs (c0[(size_t) i]));
            // Track each voice by sampling the block's active count.
            for (int d = 0; d < kBlock && done < hold; ++d) buf.push_back (c0[(size_t) d]);
            (void) p;
            done += kBlock;
        }
        // Where does the chord go silent? Envelope levels[3]=0 means the
        // release tail; while held, a sustain-level of 0 must stay live but quiet.
        double rmsA = 0.0, rmsB = 0.0;
        const int q = (int) buf.size() / 2;
        for (int i = 0; i < q; ++i) rmsA += buf[(size_t) i] * buf[(size_t) i];
        for (int i = q; i < (int) buf.size(); ++i) rmsB += buf[(size_t) i] * buf[(size_t) i];
        rmsA = std::sqrt (rmsA / q); rmsB = std::sqrt (rmsB / (buf.size() - q));
        printf ("held 4-note chord: first-half rms=%.5f second-half rms=%.5f (a cut would send the second half to ~0)\n", rmsA, rmsB);
    }

    // --- (4) polyphony limit ---
    if (! bank.empty())
    {
        FMSynth s;
        s.prepare (kSr);
        s.setPatch (bank[0].patch);
        for (int n = 30; n < 30 + 20; ++n) s.noteOn (n, 0.5f);
        std::vector<float> c0 (kBlock), c1 (kBlock);
        float* outs[2] { c0.data(), c1.data() };
        s.render (outs, 2, kBlock);
        printf ("20 simultaneous notes on a %d-voice synth: no crash, render ok\n", FMSynth::kMaxVoices);
    }

    // --- (3) re-striking a chord note must not cut another voice ---
    // Must SATURATE the pool or no stealing happens: with a free voice the
    // allocator never reaches the steal path, so the check passes on any
    // implementation. kMaxVoices held notes, then re-strike a middle one, and
    // look at the BASS specifically -- the old oldest-wins rule killed the
    // first-struck note, which is the bass.
    if (! bank.empty())
    {
        int idx = 0;
        for (size_t i = 0; i < bank.size(); ++i)
            if (bank[i].patch.name == "ORGAN") { idx = (int) i; break; }

        const int nNotes = FMSynth::kMaxVoices;
        const int base = 40;                       // held block 40..71, bass = 40
        // The re-strike MUST be a pitch NOT already held. FMSynth::noteOn frees
        // any voice already playing the struck pitch BEFORE asking the
        // allocator, so re-striking a held note always lands on that freed slot
        // and the steal path is never reached -- the check provably cannot bite
        // (verified: old and new allocators gave byte-identical output). A new
        // pitch forces a real steal, which is the behaviour under test.
        const int restrike = base + nNotes + 7;    // 79: outside the held block

        auto magAt = [] (const std::vector<float>& x, double hz)
        {
            double re = 0.0, im = 0.0;
            for (size_t n = 0; n < x.size(); ++n)
            {
                const double ph = 2.0 * 3.14159265358979 * hz * (double) n / kSr;
                re += x[n] * std::cos (ph);
                im += x[n] * std::sin (ph);
            }
            return std::sqrt (re * re + im * im) / (double) std::max<size_t> (1, x.size());
        };

        auto run = [&] (bool doRestrike, std::vector<float>& out, int* bassVoicesOut)
        {
            FMSynth s;
            s.prepare (kSr);
            s.setPatch (bank[(size_t) idx].patch);
            for (int i = 0; i < nNotes; ++i) s.noteOn (base + i, 0.6f);
            std::vector<float> c0 (kBlock), c1 (kBlock);
            float* outs[2] { c0.data(), c1.data() };
            for (int b = 0; b < 24; ++b) s.render (outs, 2, kBlock);   // settle all voices
            if (doRestrike) s.noteOn (restrike, 0.6f);                 // must steal ONE voice
            out.clear();
            for (int b = 0; b < 10; ++b)
            {
                s.render (outs, 2, kBlock);
                for (int i = 0; i < kBlock; ++i) out.push_back (c0[(size_t) i]);
            }
            // Count voices still carrying the bass note. This is the state the
            // claim is about -- a spectrum cannot see it through the leakage.
            int n = 0;
            for (int i = 0; i < FMSynth::kMaxVoices; ++i) if (s.voiceNoteForTest (i) == base) ++n;
            *bassVoicesOut = n;
        };

        std::vector<float> a, b;
        int bassBefore = 0, bassAfter = 0;
        run (false, a, &bassBefore);
        run (true, b, &bassAfter);
        printf ("saturated %d-voice chord, re-strike note %d: voices still holding the bass(40): %d -> %d\n",
                nNotes, restrike, bassBefore, bassAfter);
        printf ("  -> %s\n", bassAfter > 0 ? "bass voice intact: the re-strike took its OWN voice"
                                           : "BASS VOICE STOLEN: the re-strike took the oldest (bass) voice");
    }

    return 0;
}
