#include "ChordProgression.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace romp
{
    namespace
    {
        constexpr int kPcCount = 12;

        int normalizePc (int pc)
        {
            return ((pc % kPcCount) + kPcCount) % kPcCount;
        }

        int clampMidi (int n)
        {
            return juce::jlimit (0, 127, n);
        }

        struct Rng
        {
            uint32_t s = 0x9e3779b9u;
            explicit Rng (uint32_t seed) : s (seed != 0 ? seed : 0x9e3779b9u) {}
            uint32_t next()
            {
                s ^= s << 13;
                s ^= s >> 17;
                s ^= s << 5;
                return s;
            }
            int range (int n) { return n <= 0 ? 0 : (int) (next() % (uint32_t) n); }
            double unit() { return double (next() & 0xffffffu) / double (0x1000000u); }
        };

        const char* kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

        struct DetectedTemplate
        {
            const char* suffix;
            const char* quality;
            std::vector<int> intervals;
            int priority;
        };

        const std::vector<DetectedTemplate>& detectionTemplates()
        {
            static const std::vector<DetectedTemplate> t = {
                { "",      "Maj",    { 0, 4, 7 },        0 },
                { "m",     "Min",    { 0, 3, 7 },        0 },
                { "maj7",  "Maj7",   { 0, 4, 7, 11 },    0 },
                { "m7",    "Min7",   { 0, 3, 7, 10 },    0 },
                { "7",     "7",      { 0, 4, 7, 10 },    0 },
                { "6",     "6",      { 0, 4, 7, 9 },     1 },
                { "m6",    "Min6",   { 0, 3, 7, 9 },     1 },
                { "dim",   "Dim",    { 0, 3, 6 },        2 },
                { "aug",   "Aug",    { 0, 4, 8 },        2 },
                { "sus2",  "Sus2",   { 0, 2, 7 },        1 },
                { "sus4",  "Sus4",   { 0, 5, 7 },        1 },
                { "m7b5",  "Min7b5", { 0, 3, 6, 10 },    1 },
                { "dim7",  "Dim7",   { 0, 3, 6, 9 },     1 },
                { "7sus4", "7Sus4",  { 0, 5, 7, 10 },    2 },
                { "9",     "9",      { 0, 2, 4, 7, 10 }, 1 },
                { "m9",    "Min9",   { 0, 2, 3, 7, 10 }, 1 },
                { "maj9",  "Maj9",   { 0, 2, 4, 7, 11 }, 1 },
                { "add9",  "Add9",   { 0, 2, 4, 7 },     2 },
            };
            return t;
        }

        bool containsPc (const std::vector<int>& pcs, int pc)
        {
            return std::find (pcs.begin(), pcs.end(), normalizePc (pc)) != pcs.end();
        }

        std::vector<int> uniquePcs (const std::vector<int>& midiNotes)
        {
            std::vector<int> pcs;
            for (int n : midiNotes)
            {
                const int pc = normalizePc (n);
                if (! containsPc (pcs, pc)) pcs.push_back (pc);
            }
            std::sort (pcs.begin(), pcs.end());
            return pcs;
        }

        int scaleDegreeRoot (int keyRoot, int keyScale, int degree)
        {
            static const int major[7] = { 0, 2, 4, 5, 7, 9, 11 };
            static const int minor[7] = { 0, 2, 3, 5, 7, 8, 10 };
            const int* s = keyScale == 1 ? minor : major;
            return normalizePc (keyRoot + s[((degree % 7) + 7) % 7]);
        }

        int defaultQualityForDegree (int keyScale, int degree, bool preferSevenths)
        {
            const int d = ((degree % 7) + 7) % 7;
            if (keyScale == 1) // natural minor
            {
                static const int base[7]  = { 1, 16, 0, 1, 1, 0, 0 }; // m, m7b5, maj, m, m, maj, maj
                static const int ext[7]   = { 4, 16, 3, 4, 4, 3, 2 };  // m7,m7b5,maj7,m7,m7,maj7,7
                return preferSevenths ? ext[d] : base[d];
            }
            static const int base[7] = { 0, 1, 1, 0, 0, 1, 16 }; // maj,m,m,maj,maj,m,dim-ish(m7b5)
            static const int ext[7]  = { 3, 4, 4, 3, 2, 4, 16 }; // maj7,m7,m7,maj7,7,m7,m7b5
            return preferSevenths ? ext[d] : base[d];
        }
    }

    static double voiceLeadingDistance (const std::vector<int>& a, const std::vector<int>& b)
    {
        if (a.empty() || b.empty()) return 0.0;
        double dist = 0.0;
        for (int x : a)
        {
            int best = 1000;
            for (int y : b) best = std::min (best, std::abs (x - y));
            dist += best;
        }
        return dist / (double) a.size();
    }

    static std::vector<int> optimizeVoicing (const std::vector<int>& prev, std::vector<int> cand)
    {
        if (prev.empty() || cand.empty()) return cand;
        auto best = cand;
        double bestD = voiceLeadingDistance (prev, cand);
        // Try octave shifts of whole chord and inversions already handled; also try shifting down/up
        for (int shift = -12; shift <= 12; shift += 12)
        {
            std::vector<int> trial;
            trial.reserve (cand.size());
            bool ok = true;
            for (int n : cand)
            {
                int v = n + shift;
                if (v < 24 || v > 96) { ok = false; break; }
                trial.push_back (v);
            }
            if (! ok) continue;
            std::sort (trial.begin(), trial.end());
            double d = voiceLeadingDistance (prev, trial);
            if (d < bestD) { bestD = d; best = trial; }
        }
        // Try dropping/moving highest note down an octave for tighter voicing
        if (best.size() >= 4)
        {
            auto trial = best;
            trial.back() -= 12;
            std::sort (trial.begin(), trial.end());
            if (trial.front() >= 24)
            {
                double d = voiceLeadingDistance (prev, trial);
                if (d + 0.5 < bestD) best = trial;
            }
        }
        return best;
    }

    const std::vector<ChordQuality>& chordQualities()
    {
        static const std::vector<ChordQuality> q = {
            { "maj",   "Maj",    { 0, 4, 7 } },
            { "min",   "Min",    { 0, 3, 7 } },
            { "7",     "7",      { 0, 4, 7, 10 } },
            { "maj7",  "Maj7",   { 0, 4, 7, 11 } },
            { "m7",    "Min7",   { 0, 3, 7, 10 } },
            { "dim",   "Dim",    { 0, 3, 6 } },
            { "aug",   "Aug",    { 0, 4, 8 } },
            { "sus4",  "Sus4",   { 0, 5, 7 } },
            { "sus2",  "Sus2",   { 0, 2, 7 } },
            { "9",     "9",      { 0, 4, 7, 10, 14 } },
            { "m9",    "Min9",   { 0, 3, 7, 10, 14 } },
            { "maj9",  "Maj9",   { 0, 4, 7, 11, 14 } },
            { "6",     "6",      { 0, 4, 7, 9 } },
            { "m6",    "Min6",   { 0, 3, 7, 9 } },
            { "add9",  "Add9",   { 0, 4, 7, 14 } },
            { "7sus4", "7Sus4",  { 0, 5, 7, 10 } },
            { "m7b5",  "Min7b5", { 0, 3, 6, 10 } },
            { "dim7",  "Dim7",   { 0, 3, 6, 9 } },
        };
        return q;
    }

    int chordQualityIndex (const juce::String& id)
    {
        const auto& qs = chordQualities();
        for (int i = 0; i < (int) qs.size(); ++i)
            if (id == qs[(size_t) i].id)
                return i;
        return 0;
    }

    juce::String chordQualityId (int index)
    {
        const auto& qs = chordQualities();
        if (index < 0 || index >= (int) qs.size()) return qs[0].id;
        return qs[(size_t) index].id;
    }

    const std::vector<ChordStyle>& chordStyles()
    {
        static const std::vector<ChordStyle> styles = {
            { "soul", "Soul", "Soul", "laid-back", "Classic soul session",
              "Warm triads, gospel-adjacent motion, and heartfelt turnarounds.",
              { 0, 3, 4, 5, 1, 2, 6 }, { 0, 4, 0, 3, 2, 4, 16 }, true, false,
              0.18f, 8.0f, 0.12f, 18, 96, "keys" },
            { "gospel", "Gospel", "Gospel", "uplifting", "Church uplift session",
              "Shout chords, passing dominants, and lifted cadences.",
              { 0, 3, 4, 5, 1, 6, 2 }, { 3, 4, 4, 3, 2, 4, 16 }, true, true,
              0.12f, 6.0f, 0.16f, 22, 102, "keys" },
            { "rnb", "R&B", "R&B", "smooth", "Modern R&B session",
              "Silky extensions, smooth voice-leading, and intimate pocket.",
              { 0, 5, 3, 4, 1, 2, 6 }, { 3, 4, 4, 3, 2, 4, 16 }, true, true,
              0.20f, 10.0f, 0.14f, 20, 92, "keys" },
            { "neo-soul", "Neo Soul", "Neo Soul", "behind-the-beat", "Neo-soul session",
              "Dense harmony, drunk feel, and lush chord color.",
              { 0, 3, 5, 1, 4, 2, 6 }, { 11, 4, 10, 3, 9, 4, 16 }, true, true,
              0.32f, 14.0f, 0.18f, 28, 88, "keys" },
            { "hip-hop", "Hip-Hop", "Hip-Hop", "head-nod", "Hip-hop sample session",
              "Simple but emotive loops, minor modes, and punchy changes.",
              { 0, 5, 3, 6, 4, 2, 1 }, { 1, 4, 0, 1, 1, 0, 16 }, true, false,
              0.10f, 12.0f, 0.20f, 10, 98, "pads" },
            { "trap", "Trap", "Trap", "dark", "Dark trap session",
              "Minor tension, sparse movement, ominous color.",
              { 0, 5, 3, 6, 4, 2, 1 }, { 4, 16, 3, 4, 4, 3, 2 }, true, true,
              0.08f, 6.0f, 0.22f, 6, 104, "keys" },
            { "trap-soul", "Trap Soul", "Trap / R&B", "moody", "Trap-soul session",
              "Moody R&B harmony with trap-space and emotional lift.",
              { 0, 5, 3, 6, 4, 2, 1 }, { 4, 16, 3, 4, 4, 3, 2 }, true, true,
              0.16f, 10.0f, 0.18f, 14, 94, "keys" },
            { "lofi", "Lo-Fi", "Lo-Fi / Hip-Hop", "relaxed", "Dusty lo-fi session",
              "Mellow chords with nostalgic color and loose timing.",
              { 0, 5, 3, 4, 1, 2, 6 }, { 3, 4, 4, 3, 2, 4, 16 }, true, true,
              0.22f, 16.0f, 0.16f, 24, 84, "keys" },
            { "house", "Deep House", "House", "four-on-floor", "Deep house piano session",
              "Stable grooves with tasteful extensions.",
              { 0, 5, 3, 4, 6, 1, 2 }, { 4, 4, 4, 3, 2, 4, 16 }, false, true,
              0.06f, 4.0f, 0.10f, 8, 100, "keys" },
            { "jazz", "Jazz Standard", "Jazz", "swung", "Classic jazz comping",
              "ii-V-I tendencies, sevenths, and smooth cadences.",
              { 1, 4, 0, 5, 2, 3, 6 }, { 3, 4, 4, 3, 2, 4, 16 }, true, true,
              0.28f, 8.0f, 0.14f, 16, 92, "keys" },
        };
        return styles;
    }

    int chordStyleIndex (const juce::String& id)
    {
        const auto& ss = chordStyles();
        for (int i = 0; i < (int) ss.size(); ++i)
            if (ss[(size_t) i].id == id) return i;
        return 0;
    }

    ChordProgression::ChordProgression()
    {
        const int defaults[kChordSteps][2] = {
            { 0, 0 }, { 9, 1 }, { 5, 0 }, { 7, 0 },
            { 0, 0 }, { 9, 1 }, { 5, 0 }, { 7, 2 },
        };
        for (int i = 0; i < kChordSteps; ++i)
        {
            state.steps[(size_t) i].root = defaults[i][0];
            state.steps[(size_t) i].quality = defaults[i][1];
            state.steps[(size_t) i].octave = 3;
            state.steps[(size_t) i].inversion = 0;
            state.steps[(size_t) i].enabled = true;
        }
        state.length = 8;
        state.enabled = false;
        state.mode = (int) ChordMode::off;
        state.inputMode = (int) ChordInputMode::off;
        state.currentStep = 0;
        state.rateIndex = 2;
        state.latch = false;
        state.keyRoot = 0;
        state.keyScale = 0;
        state.styleIndex = 0;
        state.genSeed = 1;
        state.remapVelocity = 0;
    }

    ChordSnapshot ChordProgression::getSnapshot() const
    {
        const juce::ScopedLock sl (lock);
        return state;
    }

    void ChordProgression::setSnapshot (const ChordSnapshot& s)
    {
        const juce::ScopedLock sl (lock);
        state = s;
        state.length = juce::jlimit (1, kChordSteps, state.length);
        state.currentStep = juce::jlimit (0, kChordSteps - 1, state.currentStep);
        state.mode = juce::jlimit (0, 2, state.mode);
        state.inputMode = juce::jlimit (0, 4, state.inputMode);
        state.rateIndex = juce::jlimit (0, 3, state.rateIndex);
        state.keyRoot = normalizePc (state.keyRoot);
        state.keyScale = juce::jlimit (0, 1, state.keyScale);
        state.styleIndex = juce::jlimit (0, (int) chordStyles().size() - 1, state.styleIndex);
        state.genSeed = juce::jmax (0, state.genSeed);
        state.remapVelocity = juce::jlimit (0, 127, state.remapVelocity);
        state.gate = juce::jlimit (0.1f, 1.5f, state.gate);
        state.strumMs = juce::jlimit (0, 120, state.strumMs);
        state.humanize = juce::jlimit (0.0f, 1.0f, state.humanize);
        state.playMode = juce::jlimit (0, 3, state.playMode);
        state.swing = juce::jlimit (0.0f, 0.6f, state.swing);
        state.velCurve = juce::jlimit (0, 3, state.velCurve);
        state.timingHumanizeMs = juce::jlimit (0, 30, state.timingHumanizeMs);
        for (auto& step : state.steps)
        {
            step.root = normalizePc (step.root);
            step.quality = juce::jlimit (0, (int) chordQualities().size() - 1, step.quality);
            step.octave = juce::jlimit (1, 6, step.octave);
            step.inversion = juce::jlimit (0, 3, step.inversion);
            step.velocity = juce::jlimit (1, 127, step.velocity);
            step.probability = juce::jlimit (0, 100, step.probability);
        }
    }

    void ChordProgression::setEnabled (bool v) { const juce::ScopedLock sl (lock); state.enabled = v; }
    void ChordProgression::setMode (int mode) { const juce::ScopedLock sl (lock); state.mode = juce::jlimit (0, 2, mode); }
    void ChordProgression::setInputMode (int mode) { const juce::ScopedLock sl (lock); state.inputMode = juce::jlimit (0, 4, mode); }
    void ChordProgression::setLength (int len) { const juce::ScopedLock sl (lock); state.length = juce::jlimit (1, kChordSteps, len); }
    void ChordProgression::setCurrentStep (int step) { const juce::ScopedLock sl (lock); state.currentStep = juce::jlimit (0, kChordSteps - 1, step); }
    void ChordProgression::setRateIndex (int idx) { const juce::ScopedLock sl (lock); state.rateIndex = juce::jlimit (0, 3, idx); }
    void ChordProgression::setLatch (bool v) { const juce::ScopedLock sl (lock); state.latch = v; }
    void ChordProgression::setKeyRoot (int root) { const juce::ScopedLock sl (lock); state.keyRoot = normalizePc (root); }
    void ChordProgression::setKeyScale (int scale) { const juce::ScopedLock sl (lock); state.keyScale = juce::jlimit (0, 1, scale); }
    void ChordProgression::setStyleIndex (int idx) { const juce::ScopedLock sl (lock); state.styleIndex = juce::jlimit (0, (int) chordStyles().size() - 1, idx); }
    void ChordProgression::setGenSeed (int seed) { const juce::ScopedLock sl (lock); state.genSeed = juce::jmax (0, seed); }
    void ChordProgression::setRemapVelocity (int v) { const juce::ScopedLock sl (lock); state.remapVelocity = juce::jlimit (0, 127, v); }
    void ChordProgression::setArticulation (float gate, int strumMs, float humanize, int playMode, bool bassSplit,
                                            float swing, int velCurve, int timingHumanizeMs)
    {
        const juce::ScopedLock sl (lock);
        state.gate = juce::jlimit (0.1f, 1.5f, gate);
        state.strumMs = juce::jlimit (0, 120, strumMs);
        state.humanize = juce::jlimit (0.0f, 1.0f, humanize);
        state.playMode = juce::jlimit (0, 3, playMode);
        state.bassSplit = bassSplit;
        state.swing = juce::jlimit (0.0f, 0.6f, swing);
        state.velCurve = juce::jlimit (0, 3, velCurve);
        state.timingHumanizeMs = juce::jlimit (0, 30, timingHumanizeMs);
    }

    void ChordProgression::setStep (int index, const ChordStep& step)
    {
        if (index < 0 || index >= kChordSteps) return;
        const juce::ScopedLock sl (lock);
        auto s = step;
        s.root = normalizePc (s.root);
        s.quality = juce::jlimit (0, (int) chordQualities().size() - 1, s.quality);
        s.octave = juce::jlimit (1, 6, s.octave);
        s.inversion = juce::jlimit (0, 3, s.inversion);
        state.steps[(size_t) index] = s;
    }

    void ChordProgression::pushEvent (const ChordMidiEvent& e)
    {
        const int w = queueWrite.load (std::memory_order_relaxed);
        const int next = (w + 1) % kQueueSize;
        if (next == queueRead.load (std::memory_order_acquire))
            return;
        queue[(size_t) w] = e;
        queueWrite.store (next, std::memory_order_release);
    }

    void ChordProgression::triggerNotes (const std::vector<int>& notes, float velocity, bool noteOn, int sampleOffset)
    {
        const int vel = juce::jlimit (1, 127, (int) std::round (velocity * 127.0f));
        for (int n : notes)
        {
            ChordMidiEvent e;
            e.sampleOffset = juce::jmax (0, sampleOffset);
            e.note = clampMidi (n);
            e.velocity = vel;
            e.noteOn = noteOn;
            pushEvent (e);
        }
    }

    void ChordProgression::triggerStep (int index, float velocity, bool noteOn)
    {
        ChordSnapshot snap = getSnapshot();
        if (index < 0 || index >= kChordSteps) return;
        const auto& step = snap.steps[(size_t) index];
        if (! step.enabled) return;
        auto notes = notesForStep (step);
        triggerNotes (notes, velocity, noteOn);
        if (noteOn)
        {
            const juce::ScopedLock sl (lock);
            state.currentStep = index;
        }
    }

    void ChordProgression::drainTriggerEvents (juce::MidiBuffer& out, int numSamples)
    {
        while (true)
        {
            const int r = queueRead.load (std::memory_order_relaxed);
            if (r == queueWrite.load (std::memory_order_acquire))
                break;
            const auto& e = queue[(size_t) r];
            const int pos = juce::jlimit (0, juce::jmax (0, numSamples - 1), e.sampleOffset);
            if (e.noteOn)
                out.addEvent (juce::MidiMessage::noteOn (1, e.note, (juce::uint8) juce::jlimit (1, 127, e.velocity)), pos);
            else
                out.addEvent (juce::MidiMessage::noteOff (1, e.note), pos);
            queueRead.store ((r + 1) % kQueueSize, std::memory_order_release);
        }
    }

    std::vector<int> ChordProgression::notesForStep (const ChordStep& step, int transposeSemitones)
    {
        const auto& qs = chordQualities();
        const int qi = juce::jlimit (0, (int) qs.size() - 1, step.quality);
        const auto& intervals = qs[(size_t) qi].intervals;
        std::vector<int> notes;
        notes.reserve (intervals.size());

        const int base = juce::jlimit (12, 108, (step.octave + 1) * 12 + step.root + transposeSemitones);
        for (int iv : intervals)
        {
            int n = clampMidi (base + iv);
            notes.push_back (n);
        }

        const int inv = juce::jlimit (0, (int) notes.size() - 1, step.inversion);
        for (int i = 0; i < inv && i < (int) notes.size(); ++i)
            notes[(size_t) i] = clampMidi (notes[(size_t) i] + 12);

        std::sort (notes.begin(), notes.end());
        notes.erase (std::unique (notes.begin(), notes.end()), notes.end());
        return notes;
    }

    void ChordProgression::processSequencer (juce::MidiBuffer& midi, int numSamples,
                                             double sampleRate, const juce::AudioPlayHead* playHead)
    {
        ChordSnapshot snap;
        {
            const juce::ScopedTryLock sl (lock);
            if (! sl.isLocked())
                return;
            snap = state;
        }

        if (! snap.enabled || snap.mode != (int) ChordMode::sequence)
        {
            if (! seqActiveNotes.empty())
            {
                for (int n : seqActiveNotes)
                    midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
                seqActiveNotes.clear();
            }
            seqWasPlaying = false;
            seqLastStep = -1;
            seqPhasePpq = -1.0;
            return;
        }

        double ppq = -1.0;
        bool playing = false;
        double bpm = 120.0;
        if (playHead != nullptr)
        {
            if (auto pos = playHead->getPosition())
            {
                if (auto p = pos->getPpqPosition()) ppq = *p;
                if (auto b = pos->getBpm()) bpm = *b;
                playing = pos->getIsPlaying();
            }
        }

        if (! playing || ppq < 0.0)
        {
            const double beatsPerSample = (bpm / 60.0) / juce::jmax (1.0, sampleRate);
            if (seqPhasePpq < 0.0) seqPhasePpq = 0.0;
            ppq = seqPhasePpq;
            seqPhasePpq += beatsPerSample * numSamples;
            playing = true;
        }

        const double stepBeats[4] = { 1.0, 0.5, 0.25, 0.125 };
        const double stepLen = stepBeats[juce::jlimit (0, 3, snap.rateIndex)];
        const int len = juce::jlimit (1, kChordSteps, snap.length);
        const int stepIndex = ((int) std::floor (ppq / stepLen)) % len;
        const int safeStep = (stepIndex + len) % len;

        if (! playing)
        {
            if (! seqActiveNotes.empty())
            {
                for (int n : seqActiveNotes)
                    midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
                seqActiveNotes.clear();
            }
            seqWasPlaying = false;
            seqLastStep = -1;
            return;
        }

        if (safeStep != seqLastStep || ! seqWasPlaying)
        {
            for (int n : seqActiveNotes)
                midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
            seqActiveNotes.clear();

            const auto& step = snap.steps[(size_t) safeStep];
            const int probHash = std::abs ((snap.genSeed * 131 + safeStep * 17 + (int) std::floor (ppq / juce::jmax (0.001, stepLen))) % 100);
            const bool allowStep = step.enabled && (step.probability >= 100 || probHash < step.probability);
            if (allowStep)
            {
                seqActiveNotes = notesForStep (step);
                const auto& styles = chordStyles();
                const auto& st = styles[(size_t) juce::jlimit (0, (int) styles.size() - 1, snap.styleIndex)];
                const int baseVel = juce::jlimit (1, 127, (int) ((step.velocity > 0 ? step.velocity : st.velAccent) * (step.accent ? 1.08f : 1.0f)));
                const int effectiveStrumMs = snap.strumMs > 0 ? snap.strumMs : st.strumMs;
                const int strumSamples = juce::jlimit (0, numSamples - 1, (int) (sampleRate * (effectiveStrumMs / 1000.0)));
                const double stepSamplesD = sampleRate * (60.0 / juce::jmax (1.0, bpm)) * stepLen;
                const int gateSamples = juce::jlimit (1, numSamples - 1, (int) (stepSamplesD * (double) snap.gate));
                const int swingSamples = (safeStep % 2 == 1) ? juce::jlimit (0, numSamples / 2, (int) (stepSamplesD * snap.swing * 0.33f)) : 0;
                const int humanizeSamples = juce::jlimit (0, numSamples / 4, (int) (sampleRate * (snap.timingHumanizeMs / 1000.0)));

                std::vector<size_t> order(seqActiveNotes.size());
                for (size_t i=0;i<order.size();++i) order[i]=i;
                if (snap.playMode == 3) std::reverse(order.begin(), order.end()); // arp-down
                const bool arp = (snap.playMode == 2 || snap.playMode == 3);
                const int spread = arp ? juce::jlimit(0, numSamples-1, juce::jmin(gateSamples-1, (int)(stepSamplesD*0.6))) : strumSamples;

                for (size_t oi = 0; oi < order.size(); ++oi)
                {
                    const size_t ni = order[oi];
                    int n = seqActiveNotes[ni];
                    float curve = 1.0f;
                    if (snap.velCurve == 1) curve = 1.0f - 0.12f * (float) oi / (float) juce::jmax<size_t>(1, order.size()-1); // down
                    else if (snap.velCurve == 2) curve = 0.88f + 0.12f * (float) oi / (float) juce::jmax<size_t>(1, order.size()-1); // up
                    else if (snap.velCurve == 3) curve = (oi == 0 || oi == order.size()-1) ? 1.08f : 0.94f; // accent
                    int vel = (int) std::round (baseVel * curve + (ni == 0 ? 6 : 0) - (int) ni * 1.5f);
                    const float hum = juce::jmax (snap.humanize, st.humanizeVel);
                    const int h = (int) std::round (hum * 12.0f * std::sin ((safeStep + 1) * 1.7 + (double) ni * 2.3));
                    vel = juce::jlimit (1, 127, vel + h);
                    int off = (spread > 0 && seqActiveNotes.size() > 1)
                        ? juce::jlimit (0, numSamples - 1, (int) ((oi * spread) / juce::jmax<size_t> (1, seqActiveNotes.size() - 1)))
                        : 0;
                    if (humanizeSamples > 0)
                        off += juce::jlimit (-humanizeSamples, humanizeSamples, (int) (humanizeSamples * 0.5f * std::sin ((safeStep + 3) * 2.1 + (double) oi)));
                    off = juce::jlimit (0, numSamples - 1, off + swingSamples);
                    if (snap.bassSplit && ni == 0)
                    {
                        const int bass = juce::jlimit (0, 127, n - 12);
                        midi.addEvent (juce::MidiMessage::noteOn (1, bass, (juce::uint8) juce::jlimit (1, 127, vel + 6)), 0);
                        const int bassOff = juce::jlimit (1, numSamples - 1, juce::jmin (numSamples - 1, gateSamples));
                        if (bassOff < numSamples - 1) midi.addEvent (juce::MidiMessage::noteOff (1, bass), bassOff);
                        seqActiveNotes.push_back (bass);
                        off = juce::jmax (off, juce::jmin (numSamples - 1, 12)); // slight delay for chord above bass
                    }
                    midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) vel), off);
                    const int noteOffPos = juce::jlimit (off + 1, numSamples - 1, juce::jmin (numSamples - 1, off + gateSamples));
                    if (noteOffPos < numSamples - 1)
                        midi.addEvent (juce::MidiMessage::noteOff (1, n), noteOffPos);
                }
            }

            seqLastStep = safeStep;
            seqWasPlaying = true;

            const juce::ScopedTryLock sl (lock);
            if (sl.isLocked())
                state.currentStep = safeStep;
        }
    }

    void ChordProgression::releaseRemapNotes (juce::MidiBuffer& out, int sampleOffset)
    {
        for (int n : remapActiveNotes)
            out.addEvent (juce::MidiMessage::noteOff (1, n), juce::jmax (0, sampleOffset));
        remapActiveNotes.clear();
        remapSourceNote = -1;
    }

    std::vector<int> ChordProgression::mapNoteToChord (int midiNote, int /*velocity*/, const ChordSnapshot& snap) const
    {
        const int mode = snap.inputMode;
        const int len = juce::jlimit (1, kChordSteps, snap.length);
        if (mode == (int) ChordInputMode::noteMap)
        {
            // Map C2 (36) upward to steps, wrapping by length.
            const int idx = ((midiNote - 36) % len + len) % len;
            const auto& step = snap.steps[(size_t) idx];
            if (! step.enabled) return {};
            return notesForStep (step);
        }
        if (mode == (int) ChordInputMode::rootTranspose)
        {
            // Transpose current step chord so its root matches incoming note's pitch class.
            const int cur = juce::jlimit (0, len - 1, snap.currentStep);
            const auto& step = snap.steps[(size_t) cur];
            if (! step.enabled) return {};
            const int targetRoot = normalizePc (midiNote);
            const int delta = targetRoot - step.root;
            return notesForStep (step, delta);
        }
        if (mode == (int) ChordInputMode::chordTrigger)
        {
            // White-key / diatonic-ish simple mapping: use pitch class relative to key root.
            const int rel = ((normalizePc (midiNote) - snap.keyRoot) + 12) % 12;
            static const int degreeMap[12] = { 0, 0, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6 };
            int deg = degreeMap[rel];
            int idx = deg % len;
            // Try to find enabled step with matching root degree in progression.
            for (int i = 0; i < len; ++i)
            {
                const auto& s = snap.steps[(size_t) i];
                const int sdeg = ((normalizePc (s.root) - snap.keyRoot) + 12) % 12;
                if (s.enabled && degreeMap[sdeg] == deg) { idx = i; break; }
            }
            const auto& step = snap.steps[(size_t) idx];
            if (! step.enabled) return {};
            return notesForStep (step);
        }
        return {};
    }

    void ChordProgression::processInputMidi (const juce::MidiBuffer& input, juce::MidiBuffer& output, int numSamples)
    {
        output.clear();

        ChordSnapshot snap;
        {
            const juce::ScopedTryLock sl (lock);
            if (sl.isLocked()) snap = state;
            else snap = getSnapshot(); // fallback; rare contention
        }

        const bool doRemap = snap.enabled && snap.inputMode != (int) ChordInputMode::off;
        std::vector<int> held;

        for (const auto meta : input)
        {
            const auto msg = meta.getMessage();
            const int pos = juce::jlimit (0, juce::jmax (0, numSamples - 1), meta.samplePosition);

            if (msg.isNoteOn())
            {
                const int note = msg.getNoteNumber();
                heldInputNotes[(size_t) note] = true;

                if (doRemap)
                {
                    releaseRemapNotes (output, pos);
                    std::vector<int> notes;
                    if (snap.inputMode == (int) ChordInputMode::followDetected)
                    {
                        std::vector<int> heldNow;
                        for (int i = 0; i < 128; ++i) if (heldInputNotes[(size_t) i]) heldNow.push_back (i);
                        auto det = detectChord (heldNow);
                        if (det.valid && det.noteCount >= 2)
                        {
                            // Voice detected chord with a stable octave centered around input.
                            const int baseOct = juce::jlimit (2, 5, (note / 12) - 1);
                            ChordStep tmp;
                            tmp.root = det.rootPc;
                            // map detected quality to closest known quality
                            tmp.quality = chordQualityIndex (det.quality.toLowerCase());
                            if (tmp.quality == 0 && det.quality != "Maj" && det.quality != "Note")
                            {
                                // try label match
                                const auto& qs = chordQualities();
                                for (int qi = 0; qi < (int) qs.size(); ++qi)
                                    if (det.symbol.contains (juce::String (qs[(size_t) qi].label))) { tmp.quality = qi; break; }
                            }
                            tmp.octave = baseOct;
                            tmp.inversion = 0;
                            tmp.enabled = true;
                            notes = notesForStep (tmp);
                        }
                        else
                        {
                            notes.push_back (note); // pass single note as-is
                        }
                    }
                    else
                    {
                        notes = mapNoteToChord (note, msg.getVelocity(), snap);
                    }

                    const int vel = snap.remapVelocity > 0 ? snap.remapVelocity : msg.getVelocity();
                    for (int n : notes)
                    {
                        output.addEvent (juce::MidiMessage::noteOn (msg.getChannel(), n, (juce::uint8) juce::jlimit (1, 127, vel)), pos);
                        remapActiveNotes.push_back (n);
                    }
                    remapSourceNote = note;
                    if (snap.inputMode == (int) ChordInputMode::noteMap)
                    {
                        const int len = juce::jlimit (1, kChordSteps, snap.length);
                        const int idx = ((note - 36) % len + len) % len;
                        const juce::ScopedTryLock sl (lock);
                        if (sl.isLocked()) state.currentStep = idx;
                    }
                }
                else
                {
                    output.addEvent (msg, pos);
                }
            }
            else if (msg.isNoteOff())
            {
                const int note = msg.getNoteNumber();
                heldInputNotes[(size_t) note] = false;

                if (doRemap)
                {
                    if (snap.inputMode == (int) ChordInputMode::followDetected)
                    {
                        releaseRemapNotes (output, pos);
                        // Re-voice remaining held chord if any.
                        std::vector<int> heldNow;
                        for (int i = 0; i < 128; ++i) if (heldInputNotes[(size_t) i]) heldNow.push_back (i);
                        if (! heldNow.empty())
                        {
                            auto det = detectChord (heldNow);
                            if (det.valid && det.noteCount >= 2)
                            {
                                const int baseOct = juce::jlimit (2, 5, (heldNow.back() / 12) - 1);
                                ChordStep tmp; tmp.root = det.rootPc; tmp.quality = 0; tmp.octave = baseOct; tmp.inversion = 0; tmp.enabled = true;
                                const auto& qs = chordQualities();
                                for (int qi = 0; qi < (int) qs.size(); ++qi)
                                    if (det.symbol.contains (juce::String (qs[(size_t) qi].label))) { tmp.quality = qi; break; }
                                auto notes = notesForStep (tmp);
                                const int vel = snap.remapVelocity > 0 ? snap.remapVelocity : msg.getVelocity();
                                for (int n : notes)
                                {
                                    output.addEvent (juce::MidiMessage::noteOn (msg.getChannel(), n, (juce::uint8) juce::jlimit (1, 127, vel)), pos);
                                    remapActiveNotes.push_back (n);
                                }
                                remapSourceNote = heldNow.back();
                            }
                            else
                            {
                                const int vel = snap.remapVelocity > 0 ? snap.remapVelocity : 100;
                                output.addEvent (juce::MidiMessage::noteOn (msg.getChannel(), heldNow.back(), (juce::uint8) vel), pos);
                                remapActiveNotes.push_back (heldNow.back());
                                remapSourceNote = heldNow.back();
                            }
                        }
                    }
                    else if (note == remapSourceNote)
                        releaseRemapNotes (output, pos);
                    else if (remapSourceNote < 0)
                        output.addEvent (msg, pos);
                }
                else
                {
                    output.addEvent (msg, pos);
                }
            }
            else if (msg.isAllNotesOff() || msg.isAllSoundOff())
            {
                heldInputNotes.fill (false);
                releaseRemapNotes (output, pos);
                output.addEvent (msg, pos);
            }
            else
            {
                output.addEvent (msg, pos);
            }
        }

        held.reserve (16);
        for (int i = 0; i < 128; ++i)
            if (heldInputNotes[(size_t) i]) held.push_back (i);

        auto detected = detectChord (held);
        {
            const juce::ScopedTryLock sl (lock);
            if (sl.isLocked())
                lastDetected = detected;
        }
    }

    DetectedChord ChordProgression::detectChord (const std::vector<int>& midiNotes)
    {
        DetectedChord out;
        out.noteCount = (int) midiNotes.size();
        if (midiNotes.empty()) return out;

        int lowest = midiNotes[0];
        for (int n : midiNotes) lowest = std::min (lowest, n);
        const int bassPc = normalizePc (lowest);
        const auto pcs = uniquePcs (midiNotes);
        out.pitchClasses = pcs;
        out.bass = kNoteNames[bassPc];

        if (pcs.size() == 1)
        {
            out.valid = true;
            out.rootPc = pcs[0];
            out.symbol = juce::String (kNoteNames[pcs[0]]);
            out.quality = "Note";
            return out;
        }
        if (pcs.size() == 2)
        {
            const int diff = (pcs[1] - pcs[0] + 12) % 12;
            out.valid = true;
            out.rootPc = pcs[0];
            out.quality = diff == 7 ? "5" : "Interval";
            out.symbol = juce::String (kNoteNames[pcs[0]]) + (diff == 7 ? "5" : "");
            return out;
        }

        int bestScore = -100000;
        int bestRoot = pcs[0];
        int bestT = 0;
        const auto& templates = detectionTemplates();

        for (int root = 0; root < 12; ++root)
        {
            for (int ti = 0; ti < (int) templates.size(); ++ti)
            {
                const auto& t = templates[(size_t) ti];
                int matched = 0;
                for (int iv : t.intervals)
                    if (containsPc (pcs, (root + iv) % 12)) ++matched;
                if (matched < 2) continue;
                const int missing = (int) t.intervals.size() - matched;
                const bool rootIn = containsPc (pcs, root);
                const int extra = (int) pcs.size() - matched;
                int score = matched * 10 - missing * 6 - extra * 4 - (rootIn ? 0 : 6);
                if (score > bestScore || (score == bestScore && t.priority < templates[(size_t) bestT].priority))
                {
                    bestScore = score;
                    bestRoot = root;
                    bestT = ti;
                }
            }
        }

        const auto& best = templates[(size_t) bestT];
        out.valid = true;
        out.rootPc = bestRoot;
        out.quality = best.quality;
        out.symbol = juce::String (kNoteNames[bestRoot]) + juce::String (best.suffix);
        if (bassPc != bestRoot)
        {
            bool bassIsChordTone = false;
            for (int iv : best.intervals)
                if ((bestRoot + iv) % 12 == bassPc) bassIsChordTone = true;
            if (bassIsChordTone)
                out.symbol += "/" + juce::String (kNoteNames[bassPc]);
        }
        return out;
    }

    DetectedChord ChordProgression::getDetectedChord() const
    {
        const juce::ScopedLock sl (lock);
        return lastDetected;
    }

    void ChordProgression::generateProgression (int styleIndex, int keyRoot, int keyScale, int seed, int length)
    {
        const auto& styles = chordStyles();
        const int si = juce::jlimit (0, (int) styles.size() - 1, styleIndex);
        const auto& style = styles[(size_t) si];
        const int kr = normalizePc (keyRoot);
        const int ks = juce::jlimit (0, 1, keyScale);
        const int len = juce::jlimit (1, kChordSteps, length);
        Rng rng ((uint32_t) (seed * 2654435761u ^ (uint32_t) si * 7919u ^ (uint32_t) kr * 101u));

        auto pickDegree = [&] (int pos) -> int
        {
            const auto& pool = style.degreePool;
            if (pool.empty()) return pos % 7;
            if (pos == 0) return 0;
            if (pos == len - 1) return (rng.unit() < 0.6) ? 4 : 0; // cadence tendency
            const int base = pool[(size_t) (rng.range ((int) pool.size()))];
            if (rng.unit() < 0.2 && style.allowBorrowed) return base;
            return base;
        };

        ChordSnapshot snap = getSnapshot();
        snap.styleIndex = si;
        snap.keyRoot = kr;
        snap.keyScale = ks;
        snap.genSeed = seed;
        snap.length = len;

        for (int i = 0; i < kChordSteps; ++i)
        {
            auto& step = snap.steps[(size_t) i];
            step.enabled = i < len;
            if (! step.enabled) continue;
            const int deg = pickDegree (i);
            const int root = scaleDegreeRoot (kr, ks, deg);
            int quality = defaultQualityForDegree (ks, deg, style.preferSevenths);
            if (deg < (int) style.qualityByDegree.size() && style.qualityByDegree[(size_t) deg] >= 0)
                quality = style.qualityByDegree[(size_t) deg];
            if (rng.unit() < 0.15 && style.preferSevenths)
            {
                // occasional extension
                if (quality == 3) quality = 11; // maj7 -> maj9
                else if (quality == 4) quality = 10; // m7 -> m9
                else if (quality == 2) quality = 9; // 7 -> 9
            }
            step.root = root;
            step.quality = juce::jlimit (0, (int) chordQualities().size() - 1, quality);
            step.octave = 3 + (i % 4 == 3 ? 0 : 0);
            step.inversion = (i % 4 == 2) ? 1 : 0;
        }

        // Ensure strong start/end.
        snap.steps[0].root = kr;
        snap.steps[0].quality = ks == 1 ? 4 : (style.preferSevenths ? 3 : 0);
        if (len > 1)
        {
            snap.steps[(size_t) (len - 1)].root = kr;
            snap.steps[(size_t) (len - 1)].quality = ks == 1 ? 1 : (style.preferSevenths ? 3 : 0);
        }

        // Voice-leading pass: choose inversion/octave for smoothest movement.
        std::vector<int> prev;
        for (int i = 0; i < len; ++i)
        {
            auto& s = snap.steps[(size_t) i];
            if (! s.enabled) continue;
            int bestInv = s.inversion;
            int bestOct = s.octave;
            double bestD = 1e9;
            std::vector<int> bestNotes;
            for (int oct = juce::jmax (2, s.octave - 1); oct <= juce::jmin (5, s.octave + 1); ++oct)
            {
                for (int inv = 0; inv < 4; ++inv)
                {
                    ChordStep trial = s;
                    trial.octave = oct;
                    trial.inversion = inv;
                    auto n = notesForStep (trial);
                    if (n.empty()) continue;
                    double d = prev.empty() ? 0.0 : voiceLeadingDistance (prev, n);
                    // small penalty for large jumps and extreme registers
                    double center = 0; for (int x : n) center += x; center /= n.size();
                    d += std::abs (center - 62.0) * 0.02;
                    if (d < bestD) { bestD = d; bestInv = inv; bestOct = oct; bestNotes = n; }
                }
            }
            s.inversion = bestInv;
            s.octave = bestOct;
            if (! bestNotes.empty()) prev = optimizeVoicing (prev, bestNotes);
        }

        setSnapshot (snap);
    }

    juce::var ChordProgression::suggestProgression (int styleIndex, int keyRoot, int keyScale, int seed, int length)
    {
        generateProgression (styleIndex, keyRoot, keyScale, seed, length);
        return toVar();
    }

    void ChordProgression::randomizeProgression (float amount, bool keepKey, int seed)
    {
        ChordSnapshot snap = getSnapshot();
        const float a = juce::jlimit (0.0f, 1.0f, amount);
        Rng rng ((uint32_t) (seed * 2654435761u + 17u));
        const auto& styles = chordStyles();
        const auto& style = styles[(size_t) juce::jlimit (0, (int) styles.size() - 1, snap.styleIndex)];

        for (int i = 0; i < snap.length; ++i)
        {
            auto& s = snap.steps[(size_t) i];
            if (rng.unit() > (double) a) continue;

            if (! keepKey || rng.unit() < 0.35)
            {
                const auto& pool = style.degreePool;
                const int deg = pool.empty() ? rng.range (7) : pool[(size_t) rng.range ((int) pool.size())];
                s.root = scaleDegreeRoot (snap.keyRoot, snap.keyScale, deg);
                s.quality = defaultQualityForDegree (snap.keyScale, deg, style.preferSevenths);
            }
            if (rng.unit() < 0.45 * a)
                s.quality = juce::jlimit (0, (int) chordQualities().size() - 1, s.quality + (rng.range (3) - 1));
            if (rng.unit() < 0.35 * a)
                s.inversion = rng.range (4);
            if (rng.unit() < 0.20 * a)
                s.octave = juce::jlimit (2, 5, s.octave + (rng.range (3) - 1));
            s.enabled = rng.unit() > (0.08 * a);
        }
        if (snap.length > 0)
            snap.steps[0].enabled = true;

        setSnapshot (snap);
    }

    juce::String ChordProgression::noteName (int pc)
    {
        return kNoteNames[normalizePc (pc)];
    }

    juce::String ChordProgression::stepLabel (const ChordStep& step)
    {
        const auto& qs = chordQualities();
        const int qi = juce::jlimit (0, (int) qs.size() - 1, step.quality);
        return noteName (step.root) + qs[(size_t) qi].label;
    }

    juce::var ChordProgression::toVar() const
    {
        auto snap = getSnapshot();
        auto det = getDetectedChord();
        auto* root = new juce::DynamicObject();
        root->setProperty ("enabled", snap.enabled);
        root->setProperty ("mode", snap.mode);
        root->setProperty ("inputMode", snap.inputMode);
        root->setProperty ("length", snap.length);
        root->setProperty ("currentStep", snap.currentStep);
        root->setProperty ("rateIndex", snap.rateIndex);
        root->setProperty ("latch", snap.latch);
        root->setProperty ("keyRoot", snap.keyRoot);
        root->setProperty ("keyScale", snap.keyScale);
        root->setProperty ("styleIndex", snap.styleIndex);
        root->setProperty ("genSeed", snap.genSeed);
        root->setProperty ("remapVelocity", snap.remapVelocity);
        root->setProperty ("gate", snap.gate);
        root->setProperty ("strumMs", snap.strumMs);
        root->setProperty ("humanize", snap.humanize);
        root->setProperty ("playMode", snap.playMode);
        root->setProperty ("bassSplit", snap.bassSplit);
        root->setProperty ("swing", snap.swing);
        root->setProperty ("velCurve", snap.velCurve);
        root->setProperty ("timingHumanizeMs", snap.timingHumanizeMs);

        juce::Array<juce::var> steps;
        for (int i = 0; i < kChordSteps; ++i)
        {
            const auto& s = snap.steps[(size_t) i];
            auto* o = new juce::DynamicObject();
            o->setProperty ("root", s.root);
            o->setProperty ("quality", s.quality);
            o->setProperty ("qualityId", chordQualityId (s.quality));
            o->setProperty ("octave", s.octave);
            o->setProperty ("inversion", s.inversion);
            o->setProperty ("enabled", s.enabled);
            o->setProperty ("velocity", s.velocity);
            o->setProperty ("probability", s.probability);
            o->setProperty ("accent", s.accent);
            o->setProperty ("label", stepLabel (s));
            steps.add (juce::var (o));
        }
        root->setProperty ("steps", steps);

        juce::Array<juce::var> quals;
        for (const auto& q : chordQualities())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", juce::String (q.id));
            o->setProperty ("label", juce::String (q.label));
            quals.add (juce::var (o));
        }
        root->setProperty ("qualities", quals);

        juce::Array<juce::var> stylesArr;
        for (const auto& st : chordStyles())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", st.id);
            o->setProperty ("name", st.name);
            o->setProperty ("genre", st.genre);
            o->setProperty ("feel", st.feel);
            o->setProperty ("archetype", st.archetype);
            o->setProperty ("description", st.description);
            stylesArr.add (juce::var (o));
        }
        root->setProperty ("styles", stylesArr);

        auto* detObj = new juce::DynamicObject();
        detObj->setProperty ("valid", det.valid);
        detObj->setProperty ("rootPc", det.rootPc);
        detObj->setProperty ("symbol", det.symbol);
        detObj->setProperty ("quality", det.quality);
        detObj->setProperty ("bass", det.bass);
        detObj->setProperty ("noteCount", det.noteCount);
        juce::Array<juce::var> pcs;
        for (int pc : det.pitchClasses) pcs.add (pc);
        detObj->setProperty ("pitchClasses", pcs);
        root->setProperty ("detected", juce::var (detObj));

        return juce::var (root);
    }

    void ChordProgression::fromVar (const juce::var& v)
    {
        if (! v.isObject()) return;
        auto* o = v.getDynamicObject();
        if (o == nullptr) return;

        ChordSnapshot snap = getSnapshot();
        if (o->hasProperty ("enabled")) snap.enabled = (bool) o->getProperty ("enabled");
        if (o->hasProperty ("mode")) snap.mode = juce::jlimit (0, 2, (int) o->getProperty ("mode"));
        if (o->hasProperty ("inputMode")) snap.inputMode = juce::jlimit (0, 4, (int) o->getProperty ("inputMode"));
        if (o->hasProperty ("length")) snap.length = juce::jlimit (1, kChordSteps, (int) o->getProperty ("length"));
        if (o->hasProperty ("currentStep")) snap.currentStep = juce::jlimit (0, kChordSteps - 1, (int) o->getProperty ("currentStep"));
        if (o->hasProperty ("rateIndex")) snap.rateIndex = juce::jlimit (0, 3, (int) o->getProperty ("rateIndex"));
        if (o->hasProperty ("latch")) snap.latch = (bool) o->getProperty ("latch");
        if (o->hasProperty ("keyRoot")) snap.keyRoot = normalizePc ((int) o->getProperty ("keyRoot"));
        if (o->hasProperty ("keyScale")) snap.keyScale = juce::jlimit (0, 1, (int) o->getProperty ("keyScale"));
        if (o->hasProperty ("styleIndex")) snap.styleIndex = juce::jlimit (0, (int) chordStyles().size() - 1, (int) o->getProperty ("styleIndex"));
        if (o->hasProperty ("genSeed")) snap.genSeed = juce::jmax (0, (int) o->getProperty ("genSeed"));
        if (o->hasProperty ("remapVelocity")) snap.remapVelocity = juce::jlimit (0, 127, (int) o->getProperty ("remapVelocity"));
        if (o->hasProperty ("gate")) snap.gate = juce::jlimit (0.1f, 1.5f, (float) (double) o->getProperty ("gate"));
        if (o->hasProperty ("strumMs")) snap.strumMs = juce::jlimit (0, 120, (int) o->getProperty ("strumMs"));
        if (o->hasProperty ("humanize")) snap.humanize = juce::jlimit (0.0f, 1.0f, (float) (double) o->getProperty ("humanize"));
        if (o->hasProperty ("playMode")) snap.playMode = juce::jlimit (0, 3, (int) o->getProperty ("playMode"));
        if (o->hasProperty ("bassSplit")) snap.bassSplit = (bool) o->getProperty ("bassSplit");
        if (o->hasProperty ("swing")) snap.swing = juce::jlimit (0.0f, 0.6f, (float) (double) o->getProperty ("swing"));
        if (o->hasProperty ("velCurve")) snap.velCurve = juce::jlimit (0, 3, (int) o->getProperty ("velCurve"));
        if (o->hasProperty ("timingHumanizeMs")) snap.timingHumanizeMs = juce::jlimit (0, 30, (int) o->getProperty ("timingHumanizeMs"));

        if (auto* arr = o->getProperty ("steps").getArray())
        {
            for (int i = 0; i < juce::jmin ((int) arr->size(), kChordSteps); ++i)
            {
                auto sv = (*arr)[i];
                if (! sv.isObject()) continue;
                auto* so = sv.getDynamicObject();
                if (so == nullptr) continue;
                auto& step = snap.steps[(size_t) i];
                if (so->hasProperty ("root")) step.root = normalizePc ((int) so->getProperty ("root"));
                if (so->hasProperty ("quality")) step.quality = juce::jlimit (0, (int) chordQualities().size() - 1, (int) so->getProperty ("quality"));
                if (so->hasProperty ("octave")) step.octave = juce::jlimit (1, 6, (int) so->getProperty ("octave"));
                if (so->hasProperty ("inversion")) step.inversion = juce::jlimit (0, 3, (int) so->getProperty ("inversion"));
                if (so->hasProperty ("enabled")) step.enabled = (bool) so->getProperty ("enabled");
                if (so->hasProperty ("velocity")) step.velocity = juce::jlimit (1, 127, (int) so->getProperty ("velocity"));
                if (so->hasProperty ("probability")) step.probability = juce::jlimit (0, 100, (int) so->getProperty ("probability"));
                if (so->hasProperty ("accent")) step.accent = (bool) so->getProperty ("accent");
            }
        }

        setSnapshot (snap);
    }
}