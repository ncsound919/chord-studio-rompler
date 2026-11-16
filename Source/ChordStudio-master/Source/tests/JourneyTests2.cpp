// User journeys, part 2: arrangement edits, sampling, sound design, mixer,
// persistence, hardware, recovery, live concurrency, fuzz and soak.
#include "tests/JourneyHarness.h"

#include "chords/Harmony.h"
#include "chords/SongForm.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <thread>

using namespace journey;

void journeyCheck (bool ok, const juce::String& label, const juce::String& measured);
void journeyBegin (const juce::String& name);
juce::File journeyScratch (const juce::String& name);

namespace
{
    void check (bool ok, const juce::String& label, const juce::String& measured = {}) { journeyCheck (ok, label, measured); }

    juce::String songXml (const App& app)
    {
        return cs::songToXml (app.comp->songState())->toString();
    }

    juce::String chordSymbols (const App& app)
    {
        juce::StringArray a;
        for (const auto& s : app.comp->composition().sections)
            for (const auto& c : s.chords)
                a.add (juce::String (c.chord.rootPc) + ":" + juce::String (c.chord.spec) + "/" + juce::String (c.chord.slashBassPc));
        return a.joinIntoString (" ");
    }

    juce::String voicings (const App& app)
    {
        juce::StringArray a;
        for (const auto& s : app.comp->composition().sections)
            for (const auto& c : s.chords)
            {
                juce::StringArray n;
                for (int x : c.voicing.notes) n.add (juce::String (x));
                a.add (n.joinIntoString (","));
            }
        return a.joinIntoString (" ");
    }

    // One hit of `pad` at bar 1 beat 1 of a 1-bar song, drum stem.
    juce::AudioBuffer<float> hit (App& app, int pad, float velocity = 1.0f, double tail = 1.0)
    {
        app.drums->clearPattern();
        app.drums->setStep (pad, 0, true, velocity);
        auto b = bounce (app, emptySong (120.0, 1), cs::AudioEngine::kDrumStem, tail);
        app.drums->setStep (pad, 0, false, velocity);
        return b;
    }

    double diffDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        if (a.getNumSamples() != b.getNumSamples() || a.getNumChannels() != b.getNumChannels())
            return 999.0;
        double worst = 0.0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                worst = juce::jmax (worst, (double) std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return db (worst);
    }
}

// ---------------------------------------------------------------------------
// J3. Randomize with locks, re-roll the same seed, then change genre.
static void journeyArrange()
{
    journeyBegin ("J3 randomize, seed, genre");
    App app;
    app.generate (Obj().set ("keyPc", 2).set ("scale", "dorian").set ("tempo", 94.0));

    app.comp->randomize (Obj().set ("locks", Obj().set ("key", true).set ("tempo", true)).set ("seed", 4242));
    check (app.comp->settings().keyPc == 2, "locked key survives randomize", juce::String (app.comp->settings().keyPc));
    check (std::abs (app.comp->settings().tempo - 94.0) < 1e-9, "locked tempo survives randomize",
           juce::String (app.comp->settings().tempo));
    const auto first = songXml (app);

    App other;
    other.generate (Obj().set ("keyPc", 2).set ("scale", "dorian").set ("tempo", 94.0));
    other.comp->randomize (Obj().set ("locks", Obj().set ("key", true).set ("tempo", true)).set ("seed", 4242));
    check (songXml (other) == first, "same seed from the same settings reproduces the song exactly");

    const auto chordsBefore = chordSymbols (app);
    const auto voicingBefore = voicings (app);
    const auto writers = cs::writerProfiles();
    juce::String target;
    for (const auto& w : writers)
        if (juce::String (w.id) != juce::String (app.comp->settings().writerId)) { target = w.id; break; }

    app.comp->changeGenre (Obj().set ("writerId", target));
    check (chordSymbols (app) == chordsBefore, "change genre keeps the chords", target);
    check (voicings (app) != voicingBefore || app.comp->settings().styleId != "", "change genre re-voices");

    app.comp->rebuildSequence();
    const auto b = bounce (app, app.comp->sequence(), -1, 0.5);
    check (b.getNumSamples() > 0 && allFinite (b) && db (rms (b, 0)) > -45.0, "re-voiced song renders",
           juce::String (db (rms (b, 0)), 1) + " dBFS");
}

// ---------------------------------------------------------------------------
// J4. Chop a break: threshold, regions and BPM modes, then play the slices.
static void journeyChop()
{
    journeyBegin ("J4 chop a break");
    App app;

    // 2 bars at 95 BPM: seven hits, two of them off the 16th grid, over a
    // sustained low pad (the case that defeated the old detector).
    const double bpm = 95.0;
    const int len = (int) std::round (2 * 4 * 60.0 / bpm * kRate);
    juce::AudioBuffer<float> brk (1, len);
    brk.clear();
    for (int i = 0; i < len; ++i)
        brk.setSample (0, i, 0.15f * (float) std::sin (juce::MathConstants<double>::twoPi * 55.0 * i / kRate));
    const std::vector<int> hitsAt { 0, 15158, 30316, 41000, 60632, 83500, 106106 };
    const auto kick = makeKick();
    for (size_t h = 0; h < hitsAt.size(); ++h)
    {
        const auto src = (h % 2 == 0) ? kick : makeNoiseHit (0.12, 30.0, (unsigned) h, false);
        for (int i = 0; i < src.getNumSamples() && hitsAt[h] + i < len; ++i)
            brk.addSample (0, hitsAt[h] + i, 0.8f * src.getSample (0, i));
    }
    app.drums->uploadSample (8, "Journey Break", wavBase64 (brk), 0);

    const auto slices = app.drums->chopDrumSampleWith (8, Obj().set ("mode", "threshold").set ("threshold", 0.5));
    std::vector<int> starts;
    if (auto* a = slices.getArray()) for (const auto& s : *a) starts.push_back ((int) s["start"]);
    int found = 0;
    juce::String err;
    for (int h : hitsAt)
    {
        const auto near = std::find_if (starts.begin(), starts.end(), [h] (int s) { return std::abs (s - h) <= 64; });
        if (near != starts.end()) ++found; else err << h << " ";
    }
    check (found == (int) hitsAt.size(), "threshold chop finds every hit within 64 samples",
           juce::String (found) + "/" + juce::String ((int) hitsAt.size()) + " slices=" + juce::String ((int) starts.size())
               + (err.isEmpty() ? "" : " missed " + err));

    const auto regions = app.drums->chopDrumSampleWith (8, Obj().set ("mode", "regions").set ("regions", 8));
    bool tiles = regions.getArray() != nullptr && regions.getArray()->size() == 8;
    for (int i = 0; tiles && i < 8; ++i)
        tiles = (int) regions[i]["start"] == (i == 0 ? 0 : (int) regions[i - 1]["end"]);
    check (tiles && (int) regions[7]["end"] == len, "regions chop: 8 slices that tile the sample");

    const auto beats = app.drums->chopDrumSampleWith (8, Obj().set ("mode", "bpm").set ("bpm", bpm).set ("sliceBeats", 1.0));
    const int nBeats = beats.getArray() != nullptr ? beats.getArray()->size() : 0;
    const double beatLen = 60.0 / bpm * kRate;
    bool onBeats = nBeats == 8;
    for (int i = 0; onBeats && i < nBeats; ++i)
        onBeats = std::abs ((int) beats[i]["start"] - (int) std::round (i * beatLen)) <= 1;
    check (onBeats, "BPM chop: one slice per beat, on the beat", juce::String (nBeats) + " slices");

    // Assign threshold slices to pads 17.., play each once, compare to source.
    app.drums->assignDrumSlicesWith (8, 16, Obj().set ("mode", "threshold").set ("threshold", 0.5));
    const auto st = app.drums->state();
    int assigned = 0;
    for (int p = 16; p < 16 + (int) starts.size(); ++p)
        if ((bool) st["pads"][p]["hasSample"]) ++assigned;
    check (assigned == (int) starts.size(), "every slice lands on its own pad", juce::String (assigned));

    int matched = 0;
    for (int k = 0; k < juce::jmin (4, (int) starts.size()); ++k)
    {
        const int pad = 16 + k;
        const auto layer = st["pads"][pad]["layers"][0];
        const int s0 = (int) layer["sliceStart"];
        auto b = hit (app, pad, 1.0f, 0.5);
        // Correlate the first 2000 rendered samples with the source slice.
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 2000 && s0 + i < len; ++i)
        {
            const double x = b.getSample (0, i) + b.getSample (1, i), y = brk.getSample (0, s0 + i);
            sxy += x * y; sxx += x * x; syy += y * y;
        }
        const double corr = sxy / std::sqrt (sxx * syy + 1e-20);
        if (corr > 0.99) ++matched;
        else check (false, "slice pad " + juce::String (pad + 1) + " plays its region", "corr " + juce::String (corr, 4));
    }
    check (matched == juce::jmin (4, (int) starts.size()), "slice pads play exactly their source regions");
}

// ---------------------------------------------------------------------------
// J5. Sound design on one pad: tune, pitch envelope, filter, level, pan,
//     reverse, velocity, sample edit + undo.
static void journeySoundDesign()
{
    journeyBegin ("J5 pad sound design");
    App app;
    app.drums->uploadSample (3, "Journey Sine", wavBase64 (makeSine (110.0, 1.0)), 0);
    app.drums->uploadSample (4, "Journey Noise", wavBase64 (makeNoiseHit (0.5, 8.0, 99, false)), 0);

    auto base = hit (app, 3);
    const double f0 = pitchHz (base, 0, 4800, 9600);
    check (std::abs (f0 - 110.0) < 1.0, "pad plays its sample at pitch", juce::String (f0, 2) + " Hz");

    app.drums->setPad (3, Obj().set ("pitch", 12));
    auto up = hit (app, 3);
    const double f1 = pitchHz (up, 0, 4800, 9600);
    check (std::abs (f1 - 220.0) < 2.0, "+12 st plays an octave up", juce::String (f1, 2) + " Hz");
    app.drums->setPad (3, Obj().set ("pitch", 0));

    app.drums->setPad (3, Obj().set ("pitchEnvAmount", 1.0).set ("pitchAttackMs", 0.0).set ("pitchDecayMs", 120.0)
                              .set ("pitchSustain", 0.0));
    auto drop = hit (app, 3);
    const double early = pitchHz (drop, 0, 240, 1200), late = pitchHz (drop, 0, 24000, 9600);
    check (early > 250.0 && std::abs (late - 110.0) < 2.0, "pitch envelope drops from high to the root (808 glide)",
           juce::String (early, 1) + " Hz -> " + juce::String (late, 1) + " Hz");
    app.drums->setPad (3, Obj().set ("pitchEnvAmount", 0.5));

    auto v1 = hit (app, 3, 1.0f), v05 = hit (app, 3, 0.5f);
    const double velDb = db (rms (v05, 0, 0, 24000) / rms (v1, 0, 0, 24000));
    check (velDb < -3.0, "softer hit is quieter", juce::String (velDb, 2) + " dB at half velocity");

    const double defaultVolume = (double) app.drums->state()["pads"][3]["volume"];
    app.drums->setPad (3, Obj().set ("volume", defaultVolume * 0.5));
    auto quiet = hit (app, 3);
    app.drums->setPad (3, Obj().set ("volume", defaultVolume));
    const double volDb = db (rms (quiet, 0, 0, 24000) / rms (v1, 0, 0, 24000));
    check (std::abs (volDb - (-6.02)) < 0.2, "halving pad volume is -6 dB",
           juce::String (volDb, 2) + " dB (default volume " + juce::String (defaultVolume, 2) + ")");

    app.drums->setPad (3, Obj().set ("pan", 0.0));
    auto left = hit (app, 3);
    app.drums->setPad (3, Obj().set ("pan", 0.5));
    const double sep = db (rms (left, 1, 0, 24000) / rms (left, 0, 0, 24000));
    check (sep < -60.0, "hard-left pad has nothing on the right", juce::String (sep, 1) + " dB R/L");
    const double centreVsLeft = db (rms (v1, 0, 0, 24000) * std::sqrt (2.0) / rms (left, 0, 0, 24000));
    check (std::abs (centreVsLeft) < 0.3, "constant-power pan: centre carries the same power", juce::String (centreVsLeft, 2) + " dB");

    auto open = hit (app, 4);
    app.drums->setPad (4, Obj().set ("csFilterShape", 2).set ("filterCutoff", 0.15));
    auto closed = hit (app, 4);
    const double hfOpen = hfRatioDb (open, 0, 0, 24000), hfClosed = hfRatioDb (closed, 0, 0, 24000);
    check (hfClosed < hfOpen - 15.0, "LP4 filter at 0.15 removes the highs",
           juce::String (hfOpen, 1) + " -> " + juce::String (hfClosed, 1) + " dB HF share");
    app.drums->setPad (4, Obj().set ("csFilterShape", 0).set ("filterCutoff", 1.0));

    app.drums->setPad (4, Obj().set ("reverse", true));
    auto rev = hit (app, 4, 1.0f, 0.2);
    app.drums->setPad (4, Obj().set ("reverse", false));
    const int n = 24000;   // the 0.5 s sample
    check (rms (rev, 0, n - 4800, 4800) > 4.0 * rms (rev, 0, 0, 4800), "reversed hit swells instead of decaying");

    // Sample edit: -12 dB gain, audition on the pad, then Undo. Auditioning
    // goes through the pad (triggerPad), which is not an undoable edit.
    auto audition = [&app]
    {
        app.drums->triggerPad (3, 1.0f);
        return app.playLive (60000);   // longer than the 1 s sample: no overlap
    };
    const auto before = audition();
    app.drums->editSample (3, Obj().set ("gainDb", -12.0));
    const auto edited = audition();
    const double editDb = db (rms (edited, 0) / rms (before, 0));
    check (std::abs (editDb + 12.0) < 0.2, "sample edit gain -12 dB is heard", juce::String (editDb, 2) + " dB");
    app.drums->undoEdit();
    const auto undone = audition();
    check (diffDb (undone, before) < -90.0, "undo restores the sample bit-for-bit", juce::String (diffDb (undone, before), 1) + " dB");
}

// ---------------------------------------------------------------------------
// J6. Mixer: role level/pan/enable, submix routing, drum channel strip, pad send.
static void journeyMixer()
{
    journeyBegin ("J6 mixer");
    App app;
    app.generate (Obj().set ("keyPc", 0).set ("scale", "major").set ("tempo", 100.0)
                       .set ("sections", 1).set ("barsPerSection", 4));
    app.comp->rebuildSequence();
    auto seq = app.comp->sequence();

    auto stem0 = bounce (app, seq, 0, 0.5);
    app.comp->applyRoleParam (0, "gain", app.comp->arrangement().roles[0].gain * 0.5f);
    auto stem0half = bounce (app, seq, 0, 0.5);
    const double gDb = db (rms (stem0half, 0) / rms (stem0, 0));
    check (std::abs (gDb + 6.02) < 0.1, "role level x0.5 = -6 dB on its stem", juce::String (gDb, 2) + " dB");

    app.comp->applyRoleParam (0, "pan", 0.0);
    auto panned = bounce (app, seq, 0, 0.5);
    check (db (rms (panned, 1) / rms (panned, 0)) < -60.0, "role pan hard left",
           juce::String (db (rms (panned, 1) / rms (panned, 0)), 1) + " dB R/L");
    app.comp->applyRoleParam (0, "pan", 0.5);

    app.comp->applyRoleParam (1, "enabled", false);
    int track1 = 0;
    for (const auto& e : app.comp->sequence().events) if (e.track == 1) ++track1;
    check (track1 == 0, "disabled role drops out of the song", juce::String (track1) + " notes");
    app.comp->applyRoleParam (1, "enabled", true);
    seq = app.comp->sequence();

    // Submix: route track 2 to submix 1, then pull the submix down.
    auto full = bounce (app, seq, -1, 0.5);
    auto only2 = bounce (app, seq, 2, 0.5);
    app.audio->setChannelRouting (2, -1, 0, 0);
    app.audio->submixGain[0] = 0.0f;
    auto without2 = bounce (app, seq, -1, 0.5);
    app.audio->submixGain[0] = 1.0f;
    app.audio->setChannelRouting (2, -1, 0, -1);
    juce::AudioBuffer<float> expect (full);
    for (int ch = 0; ch < 2; ++ch) expect.addFrom (ch, 0, only2, ch, 0, only2.getNumSamples(), -1.0f);
    const double subDb = db (rms (without2, 0) / juce::jmax (1e-12, rms (full, 0)));
    // diffDb is a worst-sample metric, so it is sensitive to floating-point
    // summation order: the ASan build (different codegen) lands near -54 dB
    // where the Release build lands below -60. Anything above -48 dB is a real
    // leak of the routed track, not FP noise.
    const double resid = diffDb (without2, expect);
    check (resid < -48.0, "muting submix 1 removes exactly the routed track",
           "residual " + juce::String (resid, 1) + " dB, mix " + juce::String (subDb, 2) + " dB");

    // Mixer strip mute/solo and the master fader (setTrackMix / setMasterLevel).
    {
        auto mix = bounce (app, seq, -1, 0.5);
        auto s0 = bounce (app, seq, 0, 0.5);
        app.comp->setTrackMix (0, Obj().set ("solo", true));
        auto soloed = bounce (app, seq, -1, 0.5);
        app.comp->setTrackMix (0, Obj().set ("solo", false).set ("mute", true));
        auto muted = bounce (app, seq, -1, 0.5);
        app.comp->setTrackMix (0, Obj().set ("mute", false));
        juce::AudioBuffer<float> rest (mix);
        for (int ch = 0; ch < 2; ++ch) rest.addFrom (ch, 0, s0, ch, 0, s0.getNumSamples(), -1.0f);
        check (diffDb (soloed, s0) < -90.0, "solo a track: the mix is that track's stem", juce::String (diffDb (soloed, s0), 1) + " dB");
        check (diffDb (muted, rest) < -60.0, "mute a track: the mix loses exactly that track", juce::String (diffDb (muted, rest), 1) + " dB");

        const double master = app.audio->masterGain.load();
        app.comp->setMasterLevel (master * 0.5);
        auto half = bounce (app, seq, -1, 0.5);
        app.comp->setMasterLevel (master);
        const double mDb = db (rms (half, 0) / rms (mix, 0));
        check (std::abs (mDb + 6.02) < 0.05, "master fader x0.5 = -6 dB", juce::String (mDb, 2) + " dB");
        app.comp->setTrackMix (0, Obj().set ("gain", 1.0e30).set ("pan", juce::var ("x")));
        check (app.audio->tracks[0].gain.load() <= 1.5f && std::isfinite (app.audio->tracks[0].pan.load()),
               "hostile mixer values are clamped");
        app.comp->setTrackMix (0, Obj().set ("gain", 1.0).set ("pan", 0.5));
    }

    // Drum channel strip and pad send.
    // The kick peaks at 0.8 so the master safety limiter (transparent below
    // -0.4 dBFS, i.e. 0.98) never engages. At full scale it did, and only the
    // loud hit was squashed, so the linear fader read -5.57 dB instead of
    // -6.02 dB -- the check was measuring the limiter, not the channel gain.
    app.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick (0.8f)), 0);
    auto k = hit (app, 0);
    app.drums->setChannel (0, Obj().set ("volume", 0.5));
    auto kHalf = hit (app, 0);
    app.drums->setChannel (0, Obj().set ("volume", 1.0).set ("mute", true));
    auto kMuted = hit (app, 0);
    app.drums->setChannel (0, Obj().set ("mute", false));
    // Pin the fixture's premise: if the source were hot enough to hit the
    // limiter this measurement would silently stop testing the fader.
    check (peakAbs (k) < 0.98f, "the fader fixture stays under the limiter knee", juce::String (peakAbs (k), 4));
    const double chDb = db (rms (kHalf, 0) / rms (k, 0));
    check (std::abs (chDb + 6.02) < 0.2, "drum channel volume 0.5 = -6 dB", juce::String (chDb, 2) + " dB");
    check (peakAbs (kMuted) < 1e-6f, "muted drum channel is silent");

    app.drums->setPad (0, Obj().set ("send1", 1.0));
    cs::AudioEngine::RenderOptions o;
    const auto song = emptySong (120.0, 1);
    app.drums->clearPattern();
    app.drums->setStep (0, 0, true, 1.0f);
    auto withSend = bounce (app, song, -1, 0.5);
    app.audio->submixGain[0] = 0.0f;
    auto sendMuted = bounce (app, song, -1, 0.5);
    app.audio->submixGain[0] = 1.0f;
    const double sendDb = db (rms (withSend, 0) / juce::jmax (1e-12, rms (sendMuted, 0)));
    check (sendDb > 3.0, "pad send 1 adds the pad through submix 1", "+" + juce::String (sendDb, 2) + " dB");
}

// ---------------------------------------------------------------------------
// J7. Save the session, reopen it in a fresh app, and export again.
static void journeySaveReopen()
{
    journeyBegin ("J7 save, reopen, re-export");
    const auto projectFile = journeyScratch ("J7 Session.cstudio");
    projectFile.getSiblingFile ("J7 Session_[ProjectData]").deleteRecursively();
    juce::String drumsBefore, songBefore;
    juce::AudioBuffer<float> mixBefore;
    cs::Sequence seqBefore;

    {
        App a;
        a.generate (Obj().set ("keyPc", 5).set ("scale", "minor").set ("tempo", 92.5).set ("sections", 2).set ("barsPerSection", 4));
        a.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
        a.drums->uploadSample (1, "Journey Snare", wavBase64 (makeNoiseHit (0.2, 25.0, 7, false)), 0);
        a.drums->setStep (0, 0, true, 1.0f);
        a.drums->setStep (0, 10, true, 0.8f);
        a.drums->setStep (1, 4, true, 0.9f);
        a.drums->setStepNudge (1, 4, -30);
        a.drums->setPatternGrid (4);
        a.drums->setSwing (0.2);
        a.drums->setPad (1, Obj().set ("pitchEnvAmount", 0.7).set ("send2", 0.3).set ("muteTargets", arr ({ 3, 0, 0, 0 })));
        a.drums->selectPattern (1);
        a.drums->setStep (0, 0, true, 1.0f);
        a.drums->selectPattern (0);
        a.drums->setChain (arr ({ 0, 1, 0 }));
        a.drums->setChainMode (true);
        a.comp->applyRoleParam (2, "gain", 0.6);
        a.comp->applyRoleParam (3, "enabled", false);
        a.audio->submixGain[1] = 0.7f;
        a.comp->setMasterLevel (0.6);
        a.comp->setTrackMix (4, Obj().set ("mute", true));

        juce::String error;
        check (a.projectIo->writeProjectTo (projectFile, error), "save project", error);
        drumsBefore = json (a.drums->state());
        songBefore = songXml (a);
        a.comp->rebuildSequence();
        seqBefore = a.comp->sequence();
        mixBefore = bounce (a, seqBefore, -1, 1.0);
    }

    App b;
    juce::String error;
    check (b.projectIo->readProjectFrom (projectFile, error), "open project in a fresh app", error);
    check (songXml (b) == songBefore, "song (settings, chords, arrangement) identical after reopen");
    const auto drumsAfter = json (b.drums->state());
    check (drumsAfter == drumsBefore, "drum kit, patterns, chain and pad program identical after reopen",
           drumsAfter == drumsBefore ? juce::String() : ("before " + juce::String (drumsBefore.length()) + " chars, after "
                                                          + juce::String (drumsAfter.length())));
    check (std::abs (b.audio->submixGain[1].load() - 0.7f) < 1e-6f, "submix level restored");
    check (std::abs (b.audio->masterGain.load() - 0.6f) < 1e-6f, "master level restored", juce::String (b.audio->masterGain.load(), 3));
    check (b.audio->tracks[4].mute.load(), "track mute restored");
    b.comp->rebuildSequence();
    auto mixAfter = bounce (b, b.comp->sequence(), -1, 1.0);
    const double d = diffDb (mixAfter, mixBefore);
    check (d < -90.0, "re-export after reopen is sample-identical", juce::String (d, 1) + " dB max diff");
    check (! b.projectIo->isDirty(), "freshly opened project is clean");
}

// ---------------------------------------------------------------------------
// J8. Kit interchange: .csk round trip after a full session, .xpm export/import.
static void journeyKitInterchange()
{
    journeyBegin ("J8 kit interchange");
    App a;
    a.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
    a.drums->uploadSample (1, "Journey Snare", wavBase64 (makeNoiseHit (0.2, 25.0, 7, false)), 0);
    a.drums->uploadSample (1, "Journey Snare Soft", wavBase64 (makeNoiseHit (0.2, 40.0, 8, false)), 1);
    a.drums->setPad (1, Obj().set ("layer", 1).set ("velStart", 0).set ("velEnd", 63));
    a.drums->setPad (1, Obj().set ("layer", 0).set ("velStart", 64).set ("velEnd", 127));
    a.drums->setPad (0, Obj().set ("pitchEnvAmount", 0.9).set ("lfoType", 2).set ("lfoPitch", 30).set ("glideMs", 80)
                          .set ("simultTargets", arr ({ 2, 0, 0, 0 })).set ("keyTrack", true).set ("rootNote", 48));
    for (int s = 0; s < 32; s += 3) a.drums->setStep (0, s % 16, true, 0.5f + 0.03f * (s % 16));
    a.drums->setPatternGrid (6);
    a.drums->setStepNudge (0, 3, 40);
    a.drums->setSwingDivision (8);

    const auto csk = journeyScratch ("J8 Kit.csk");
    juce::String error;
    check (a.drums->saveKitTo (csk, error), "save kit", error);

    // Autosave saves the kit every pass: unchanged samples must not be rewritten.
    {
        const auto data = csk.getParentDirectory().getChildFile ("J8 Kit_[KitData]");
        const auto kick = data.getChildFile ("01_Journey Kick.wav");
        const auto old = juce::Time (2001, 0, 1, 0, 0);
        kick.setLastModificationTime (old);
        check (a.drums->saveKitTo (csk, error), "save kit again", error);
        check (kick.getLastModificationTime() == old, "unchanged kit sample not rewritten on re-save");
        a.drums->uploadSample (0, "Journey Kick", wavBase64 (makeNoiseHit (0.1, 30.0, 3, false)), 0);
        check (a.drums->saveKitTo (csk, error), "save kit after replacing pad 1", error);
        check (kick.getLastModificationTime() != old, "a replaced sample is written again");
    }

    // A routed channel must survive the kit file, and a hostile route must
    // land on the drum bus rather than somewhere odd.
    {
        auto routed = a.audio->drums().programCopy();
        routed.channels[2].outputSubmix = 5;
        a.audio->drums().setProgram (routed);
        check (a.drums->saveKitTo (csk, error), "save kit with a routed channel", error);
    }

    App b;
    int loaded = 0;
    check (b.drums->loadKitFrom (csk, error, loaded), "load kit into a fresh app", error);
    check (b.audio->drums().programCopy().channels[2].outputSubmix == 5,
           "a drum-channel submix route survives the .csk round trip");
    check (json (b.drums->state()) == json (a.drums->state()), "kit state identical after .csk round trip",
           juce::String (loaded) + " samples loaded");

    const auto xpm = journeyScratch ("J8 Program.xpm");
    auto program = a.audio->drums().programCopy();
    check (cs::exportXpm (program, xpm, "Journey", error), "export .xpm", error);
    cs::DrumProgramSettings back;
    check (cs::importXpm (xpm, back, error), "import .xpm", error);
    const auto& p0 = back.pads[0];
    check (std::abs (p0.pitchEnvAmount - 0.9f) < 1e-3f && p0.simultTargets[0] == 2 && std::abs (p0.glideMs - 80.0) < 1e-6,
           ".xpm keeps pitch env, simult target and glide",
           juce::String (p0.pitchEnvAmount, 3) + ", " + juce::String (p0.simultTargets[0]) + ", " + juce::String (p0.glideMs, 1));
    check (back.pads[1].layer.velStart == 64 && back.pads[1].altLayers[0].velEnd == 63, ".xpm keeps velocity layer split");
}

// ---------------------------------------------------------------------------
// J14. Sampling from the audio input: arm on pad A04, play a hit into the
// input, stop; the take is written as a WAV and plays from the pad.
static void journeyInputRecord()
{
    journeyBegin ("J14 sample from input");
    App a;
    a.drums->recordingsFolder = journeyScratch ("J14 Recordings");
    a.drums->recordingsFolder.deleteRecursively();
    auto& in = a.audio->inputSampler();
    in.prepare (kRate, 2.0);   // the device is not running in tests
    in.setSource (0);
    a.drums->setInputOptions (Obj().set ("thresholdDb", -24.0));

    auto hit = makeKick();
    const int n = hit.getNumSamples();
    juce::AudioBuffer<float> mix (2, kBlock);
    std::vector<float> silence ((size_t) kBlock, 0.0f);

    a.drums->armInput (3, 0, true);
    for (int b = 0; b < 4; ++b)   // silence first: must not start the take
    {
        const float* chans[1] = { silence.data() };
        mix.clear();
        in.process (chans, 1, mix, kBlock);
    }
    check (in.state() == cs::InputSampler::State::Armed, "silence does not start the take");

    for (int pos = 0; pos < n; pos += kBlock)
    {
        const int len = juce::jmin (kBlock, n - pos);
        const float* chans[1] = { hit.getReadPointer (0, pos) };
        mix.clear();
        in.process (chans, 1, mix, len);
    }
    check (in.state() == cs::InputSampler::State::Recording, "the hit starts the take");

    a.drums->stopInput();
    { const float* chans[1] = { silence.data() }; mix.clear(); in.process (chans, 1, mix, kBlock); }
    a.drums->inputTick();

    // The WAV write + decode now runs off the message thread; drain the pool
    // and let the completion land on the message loop before asserting.
    const auto deadline = juce::Time::getMillisecondCounter() + 10000;
    while (a.notifications.empty() && juce::Time::getMillisecondCounter() < deadline)
        pump (20);

    const auto files = a.drums->recordingsFolder.findChildFiles (juce::File::findFiles, false, "*.wav");
    check (files.size() == 1 && files[0].getFileName().startsWith ("Rec A04"), "take written as a WAV",
           juce::String (files.size()) + " files");
    auto sample = a.audio->drums().sampleFor (3, 0);
    check (sample != nullptr && std::abs (sample->numSamples() - n) <= cs::InputSampler::kPrerollSamples,
           "the take plays from pad A04", sample != nullptr ? juce::String (sample->numSamples()) : juce::String ("none"));
    check (sample != nullptr && files.size() == 1 && juce::File (sample->sourcePath) == files[0], "pad points at the recorded file");
    check (! a.notifications.empty() && a.notifications.back().first, "user told where the take went",
           a.notifications.empty() ? juce::String() : a.notifications.back().second);
}

// ---------------------------------------------------------------------------
// J15. Automix stem capture: a song plus a beat, captured the way the webui's
//      automix asks for it -- one mono 24 kHz stem per audible track and per
//      drum-machine output channel, with the faders and master gain it was
//      made at. A song longer than the budget is represented by windows.
struct CaptureResult
{
    ProjectIoController::AutomixCapture summary;
    std::vector<ProjectIoController::AutomixStem> stems;
    int progressCalls = 0;
};

static CaptureResult captureNow (App& app, double budget)
{
    std::atomic<bool> finished { false };
    CaptureResult got;
    std::mutex lock;
    ProjectIoController::AutomixCaptureCallbacks cb;
    cb.progress = [&] (int, int, const juce::String&) { const std::scoped_lock l (lock); ++got.progressCalls; };
    cb.stem = [&] (ProjectIoController::AutomixStem st, int, int) { const std::scoped_lock l (lock); got.stems.push_back (std::move (st)); };
    cb.done = [&] (ProjectIoController::AutomixCapture c) { { const std::scoped_lock l (lock); got.summary = std::move (c); } finished = true; };
    app.projectIo->captureAutomixStems (budget, 24000.0, cb);

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    // Generous: a sanitizer build renders ~100x slower than a plain one.
    while (! finished && juce::Time::getMillisecondCounterHiRes() - t0 < 1200000.0)
        pump (20);
    for (int i = 0; i < 20 && app.projectIo->exportBusy(); ++i)
        pump (20);

    return got;
}

static void journeyAutomixCapture()
{
    journeyBegin ("J15 automix stem capture");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 4));
    app.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    app.drums->uploadSample (1, "Snare", wavBase64 (makeNoiseHit (0.2, 25.0, 7, false)), 0);
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);
    for (int st : { 4, 12 }) app.drums->setStep (1, st, true, 1.0f);
    app.comp->rebuildSequence();
    app.audio->tracks[0].gain = 0.6f;

    // A second request while the first renders is refused, and still answered.
    std::atomic<bool> first { false }, refusedAnswered { false };
    bool refusedOk = true;
    ProjectIoController::AutomixCaptureCallbacks one, two;
    one.done = [&] (ProjectIoController::AutomixCapture) { first = true; };
    two.done = [&] (ProjectIoController::AutomixCapture c) { refusedOk = c.ok; refusedAnswered = true; };
    app.projectIo->captureAutomixStems (60.0, 24000.0, one);
    app.projectIo->captureAutomixStems (60.0, 24000.0, two);
    check (refusedAnswered && ! refusedOk, "a capture during another export is refused, not left hanging");
    for (int i = 0; i < 9000 && (! first || app.projectIo->exportBusy()); ++i)
        pump (20);

    const auto res = captureNow (app, 60.0);
    const auto& got = res.summary;
    check (got.ok && (int) res.stems.size() == got.stemCount, "capture finishes, one stem callback per stem", got.message);
    check (res.progressCalls >= got.stemCount, "progress reported per stem", juce::String (res.progressCalls));

    int drumStems = 0, tracks = 0, badLength = 0;
    bool trackGainCarried = false, kickNamed = false, snareNamed = false;
    const int frames = res.stems.empty() ? 0 : res.stems.front().pcm.frames;
    for (const auto& st : res.stems)
    {
        juce::MemoryOutputStream decoded;
        const bool decodes = juce::Base64::convertFromBase64 (decoded, st.pcm.pcm16Base64);
        if (! decodes || (int) decoded.getDataSize() != st.pcm.frames * 2 || st.pcm.frames != frames
            || std::abs (st.pcm.sampleRate - 24000.0) > 1e-9)
            ++badLength;
        if (st.drumChannel >= 0)
        {
            ++drumStems;
            kickNamed = kickNamed || (st.name == "Kick" && st.hostTrack == cs::AudioEngine::drumChannelStem (st.drumChannel));
            snareNamed = snareNamed || st.name == "Snare";
        }
        else ++tracks;
        if (st.hostTrack == 0 && std::abs (st.gain - 0.6) < 1e-6) trackGainCarried = true;
    }

    check (drumStems == 2 && kickNamed && snareNamed, "each drum channel is its own stem, named after its pad",
           juce::String (drumStems) + " drum stems");
    check (tracks >= 2, "every audible track is captured", juce::String (tracks) + " tracks");
    check (badLength == 0, "every stem is mono 16-bit at 24 kHz, the same length, and decodes");
    check (got.windows == 1 && std::abs (got.seconds - got.songSeconds) < 0.6,
           "a song shorter than the budget is analysed whole",
           juce::String (got.seconds, 1) + " of " + juce::String (got.songSeconds, 1) + " s");
    check (trackGainCarried, "the fader each stem was made at travels with it");
    check (std::abs (got.masterGain - 1.0) < 1e-9 && std::abs (got.userMasterGain - app.audio->masterGain.load()) < 1e-6
               && std::abs (got.bpm - app.comp->sequence().tempo) < 1e-9,
           "capture reports unity baked master, the user's master fader, and the tempo");

    // A longer song than the budget: representative windows, same for every stem.
    App longer;
    longer.generate (Obj().set ("sections", 4).set ("barsPerSection", 8));
    longer.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    for (int st : { 0, 8 }) longer.drums->setStep (0, st, true, 1.0f);
    longer.comp->rebuildSequence();
    const auto lgRes = captureNow (longer, 12.0);
    const auto& lg = lgRes.summary;
    int lgFrames = lgRes.stems.empty() ? -1 : lgRes.stems.front().pcm.frames;
    bool sameLength = ! lgRes.stems.empty();
    for (const auto& st : lgRes.stems) sameLength = sameLength && st.pcm.frames == lgFrames;
    check (lg.ok && lg.songSeconds > 12.0 && lg.seconds <= 12.0 + 1e-6 && lg.windows == 2 && sameLength,
           "a long song is analysed as budget-sized windows shared by every stem",
           juce::String (lg.windows) + " windows, " + juce::String (lg.seconds, 1) + " of " + juce::String (lg.songSeconds, 1) + " s");

    // Stems skip the master: pulling the master down 20 dB changes nothing.
    const auto peakOf = [] (const ProjectIoController::AutomixStem& st)
    {
        juce::MemoryOutputStream out;
        juce::Base64::convertFromBase64 (out, st.pcm.pcm16Base64);
        const auto* p = static_cast<const juce::int16*> (out.getData());
        int peak = 0;
        for (size_t i = 0; i < out.getDataSize() / 2; ++i) peak = std::max (peak, std::abs ((int) p[i]));
        return peak;
    };
    app.audio->masterGain = 0.1f;
    const auto quiet = captureNow (app, 60.0);
    app.audio->masterGain = 0.75f;
    bool sameLevels = quiet.stems.size() == res.stems.size() && ! res.stems.empty();
    for (size_t i = 0; sameLevels && i < res.stems.size(); ++i)
        sameLevels = std::abs (peakOf (quiet.stems[i]) - peakOf (res.stems[i])) <= 2;
    check (sameLevels && std::abs (quiet.summary.masterGain - 1.0) < 1e-9 && std::abs (quiet.summary.userMasterGain - 0.1) < 1e-6,
           "stems are rendered without the master chain or master gain");

    // Cancel stops the capture, answers once, and frees the worker.
    std::atomic<bool> cancelledDone { false };
    ProjectIoController::AutomixCapture cancelled;
    ProjectIoController::AutomixCaptureCallbacks cc;
    cc.done = [&] (ProjectIoController::AutomixCapture c) { cancelled = std::move (c); cancelledDone = true; };
    cc.progress = [&] (int, int, const juce::String&) { longer.projectIo->cancelAutomixCapture(); };
    longer.projectIo->captureAutomixStems (60.0, 24000.0, cc);
    for (int i = 0; i < 60000 && (! cancelledDone || longer.projectIo->exportBusy()); ++i)
        pump (20);
    check (cancelledDone && ! cancelled.ok && cancelled.cancelled && cancelled.message.contains ("cancelled"),
           "cancel stops the capture and says so", cancelled.message);
    check (! app.projectIo->exportBusy() && ! longer.projectIo->exportBusy(), "the export worker is free again");
}

// ---------------------------------------------------------------------------
// J16. Sidechain ducking in the real graph: the bass ducks under the kick
//      (a drum-machine channel keys track 1's ducker), and nowhere else.
static void journeyDucking()
{
    journeyBegin ("J16 sidechain ducking");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));
    app.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);
    app.comp->rebuildSequence();
    const auto seq = app.comp->sequence();

    for (int t = 1; t < cs::AudioEngine::kNumTracks; ++t)
        app.audio->tracks[(size_t) t].mute = true;

    const int keyChannel = app.audio->drums().programCopy().pads[0].outputChannel;
    const double beats = 8.0;
    const auto drumsOnly = [&]
    {
        app.audio->tracks[0].mute = true;
        auto b = bounce (app, seq, -1, 0.0, beats);
        app.audio->tracks[0].mute = false;
        return b;
    }();

    cs::DuckSettings off;
    app.audio->tracks[0].setDuck (off);
    const auto mixOff = bounce (app, seq, -1, 0.0, beats);

    cs::DuckSettings on;
    on.keyChannel = keyChannel; on.depthDb = 6.0f; on.thresholdDb = -24.0f; on.attackMs = 1.0f; on.releaseMs = 60.0f;
    app.audio->tracks[0].setDuck (on);
    const auto mixOn = bounce (app, seq, -1, 0.0, beats);
    app.audio->tracks[0].setDuck (off);

    const int n = std::min ({ drumsOnly.getNumSamples(), mixOff.getNumSamples(), mixOn.getNumSamples() });
    const double spb = kRate * 60.0 / seq.tempo;             // samples per beat
    const auto bassRms = [&] (const juce::AudioBuffer<float>& mix, int from, int to)
    {
        double sum = 0.0;
        int cnt = 0;
        for (int i = std::max (0, from); i < std::min (n, to); ++i, ++cnt)
        {
            const double v = (double) mix.getSample (0, i) - drumsOnly.getSample (0, i);
            sum += v * v;
        }
        return cnt > 0 ? std::sqrt (sum / cnt) : 0.0;
    };

    // Kicks on beats 1 and 3 of each bar (steps 0 and 8 of 16). Only kicks
    // with bass under them count (the generated bass line may rest).
    double ratioAtKick = 0.0, ratioAway = 0.0;
    int kicks = 0;
    for (double beat = 0.0; beat < beats; beat += 2.0)
    {
        const int k = (int) std::lround (beat * spb);
        const int w = (int) (0.03 * kRate);
        const int at = k + (int) (0.005 * kRate);
        const int far = k + (int) std::lround (spb);           // a beat after the kick
        const double offAt = bassRms (mixOff, at, at + w), offFar = bassRms (mixOff, far, far + w);

        if (offAt < 1e-4 || offFar < 1e-4)
            continue;

        ratioAtKick += bassRms (mixOn, at, at + w) / offAt;
        ratioAway += bassRms (mixOn, far, far + w) / offFar;
        ++kicks;
    }
    check (kicks >= 1, "the bass plays under at least one kick", juce::String (kicks));
    ratioAtKick /= std::max (1, kicks);
    ratioAway /= std::max (1, kicks);

    const double wanted = std::pow (10.0, -6.0 / 20.0);
    check (std::abs (ratioAtKick - wanted) < 0.08, "the bass dips by the ducking depth right after each kick",
           juce::String (20.0 * std::log10 (ratioAtKick), 1) + " dB");
    check (ratioAway > 0.97, "between kicks the bass is untouched", juce::String (20.0 * std::log10 (ratioAway), 2) + " dB");

    // Persisted with the project, clamped on load.
    app.audio->tracks[0].setDuck (on);
    auto xml = app.audio->createProjectState();
    App again;
    again.audio->applyProjectState (*xml);
    const auto back = again.audio->tracks[0].duckSettings();
    check (back.keyChannel == keyChannel && std::abs (back.depthDb - 6.0f) < 1e-4f && std::abs (back.releaseMs - 60.0f) < 1e-3f,
           "ducking is saved and restored with the project");
}

// ---------------------------------------------------------------------------
// J17. Track-keyed ducking in the real graph: the bass ducks under the piano
//      track (not a drum channel). Same depth contract as J16, so a track key
//      is as real as a drum key.
static void journeyTrackKeyDucking()
{
    journeyBegin ("J17 track-keyed ducking");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));
    // Pinned seed: generate() rolls a random song every run, and the test
    // needs piano actually playing under the bass. Everything locked, so only
    // the seed changes -- same shape, deterministic notes.
    app.comp->randomize (Obj().set ("locks", Obj().set ("key", true).set ("scale", true).set ("style", true)
        .set ("writer", true).set ("complexity", true).set ("reharm", true).set ("tempo", true)
        .set ("form", true).set ("facets", true)).set ("seed", 4242));
    const auto seq = app.comp->sequence();

    // Bass + piano only; no drums uploaded, so the drum machine is silent.
    for (int t = 2; t < cs::AudioEngine::kNumTracks; ++t)
        app.audio->tracks[(size_t) t].mute = true;

    const double beats = 8.0;
    const auto keysOnly = [&]
    {
        app.audio->tracks[0].mute = true;
        auto b = bounce (app, seq, -1, 0.0, beats);
        app.audio->tracks[0].mute = false;
        return b;
    }();

    cs::DuckSettings off;
    app.audio->tracks[0].setDuck (off);
    const auto mixOff = bounce (app, seq, -1, 0.0, beats);

    cs::DuckSettings on;
    on.keyTrack = 1; on.depthDb = 6.0f; on.thresholdDb = -48.0f; on.attackMs = 1.0f; on.releaseMs = 60.0f;
    app.audio->tracks[0].setDuck (on);
    const auto mixOn = bounce (app, seq, -1, 0.0, beats);
    app.audio->tracks[0].setDuck (off);

    const int n = std::min ({ keysOnly.getNumSamples(), mixOff.getNumSamples(), mixOn.getNumSamples() });
    const auto bassRms = [&] (const juce::AudioBuffer<float>& mix, int from, int to)
    {
        double sum = 0.0;
        int cnt = 0;
        for (int i = std::max (0, from); i < std::min (n, to); ++i, ++cnt)
        {
            const double v = (double) mix.getSample (0, i) - keysOnly.getSample (0, i);
            sum += v * v;
        }
        return cnt > 0 ? std::sqrt (sum / cnt) : 0.0;
    };
    const auto keysRms = [&] (int from, int to)
    {
        double sum = 0.0;
        int cnt = 0;
        for (int i = std::max (0, from); i < std::min (n, to); ++i, ++cnt)
        {
            const double v = (double) keysOnly.getSample (0, i);
            sum += v * v;
        }
        return cnt > 0 ? std::sqrt (sum / cnt) : 0.0;
    };

    // Windows where the piano is loud (12+ dB above threshold + depth, so the
    // duck is fully engaged): the bass must sit exactly 6 dB down in all of
    // them, on average.
    double ratioSum = 0.0;
    int windows = 0;
    const int w = (int) (0.1 * kRate);
    for (int from = 0; from + w < n; from += w)
    {
        if (20.0 * std::log10 (keysRms (from, from + w) + 1e-9) < -30.0)
            continue;
        const double b = bassRms (mixOff, from, from + w);
        if (b < 1e-4)
            continue;
        ratioSum += bassRms (mixOn, from, from + w) / b;
        ++windows;
    }
    check (windows >= 2, "the piano is loud under at least two bass windows", juce::String (windows));
    const double ratio = windows > 0 ? ratioSum / windows : 0.0;
    const double wanted = std::pow (10.0, -6.0 / 20.0);
    check (std::abs (ratio - wanted) < 0.10, "a track key ducks by the depth, like a drum key",
           juce::String (20.0 * std::log10 (ratio + 1e-9), 1) + " dB");

    // The track key travels with the project too.
    app.audio->tracks[0].setDuck (on);
    auto xml = app.audio->createProjectState();
    App again;
    again.audio->applyProjectState (*xml);
    const auto back = again.audio->tracks[0].duckSettings();
    check (back.keyTrack == 1 && back.keyChannel == -1 && std::abs (back.depthDb - 6.0f) < 1e-4f,
           "a track-keyed duck is saved and restored with the project");
}

// ---------------------------------------------------------------------------
// J18. Drum-channel submix routing in the real graph: a channel routed to a
//      submix renders bit-identically (empty submix = the same sum), and the
//      submix stage then acts on it (gain 0 there == muting the channel).
static void journeyDrumRouting()
{
    journeyBegin ("J18 drum-channel submix routing");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));
    app.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);
    app.comp->rebuildSequence();
    const auto seq = app.comp->sequence();

    for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
        app.audio->tracks[(size_t) t].mute = true;

    const double beats = 8.0;
    const auto plain = bounce (app, seq, -1, 0.0, beats);

    const int keyChannel = app.audio->drums().programCopy().pads[0].outputChannel;
    auto routed = app.audio->drums().programCopy();
    routed.channels[keyChannel].outputSubmix = 6;
    app.audio->drums().setProgram (routed);
    const auto viaSubmix = bounce (app, seq, -1, 0.0, beats);

    // A unity submix at centre pan is -3 dB per side (constant-power law), so
    // the routed bounce must sit exactly there: same audio, scaled by 1/sqrt2.
    const int n = std::min (plain.getNumSamples(), viaSubmix.getNumSamples());
    double sumPlain = 0.0, sumRouted = 0.0;
    for (int i = 0; i < n; ++i)
    {
        sumPlain += (double) plain.getSample (0, i) * plain.getSample (0, i);
        sumRouted += (double) viaSubmix.getSample (0, i) * viaSubmix.getSample (0, i);
    }
    const double ratio = sumPlain > 0.0 ? std::sqrt (sumRouted / sumPlain) : 0.0;
    check (std::abs (ratio - 1.0 / std::sqrt (2.0)) < 1e-6, "a routed channel reaches its submix, scaled only by the submix pan law",
           juce::String (20.0 * std::log10 (ratio + 1e-9), 2) + " dB");

    // ...which is why automix parks the submix fader at sqrt(2): unity restored.
    app.audio->submixGain[6] = (float) std::sqrt (2.0);
    const auto compensated = bounce (app, seq, -1, 0.0, beats);
    app.audio->submixGain[6] = 1.0f;
    const int m0 = std::min (plain.getNumSamples(), compensated.getNumSamples());
    double peakDiff = 0.0;
    for (int i = 0; i < m0; ++i)
        peakDiff = std::max (peakDiff, std::abs ((double) compensated.getSample (0, i) - plain.getSample (0, i)));
    check (peakDiff < 1e-6, "sqrt(2) on the submix fader restores unity",
           juce::String (peakDiff, 9));

    // The submix stage owns the routed audio now: silencing the submix equals
    // muting the channel at the source.
    app.audio->submixGain[6] = 0.0f;
    const auto submixMuted = bounce (app, seq, -1, 0.0, beats);
    app.audio->submixGain[6] = 1.0f;

    auto muted = app.audio->drums().programCopy();
    muted.channels[keyChannel].mute = true;
    muted.channels[keyChannel].outputSubmix = -1;
    app.audio->drums().setProgram (muted);
    const auto channelMuted = bounce (app, seq, -1, 0.0, beats);

    const int m = std::min (submixMuted.getNumSamples(), channelMuted.getNumSamples());
    double mutedDiff = 0.0;
    for (int i = 0; i < m; ++i)
        mutedDiff = std::max (mutedDiff, std::abs ((double) submixMuted.getSample (0, i) - channelMuted.getSample (0, i)));
    check (mutedDiff == 0.0, "submix gain 0 on a routed channel equals muting the channel",
           juce::String (mutedDiff, 9));
}

// ---------------------------------------------------------------------------
// J19. A hostile/corrupt submix level must not poison the graph. jlimit passes
//      NaN through and 0 * NaN is still NaN, so before the guard an unused
//      submix with a NaN fader filled the master with NaN. NaN gain now
//      silences the bus and a NaN pan centres it.
static void journeyHostileSubmix()
{
    journeyBegin ("J19 hostile submix state");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));

    const auto seq = app.comp->sequence();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Relative residual in dB. Two separate bounces are never bit-identical
    // (a stateful synth carries phase across them), so identical behaviour
    // shows up as a large negative residual, not exact equality.
    const auto residualDb = [] (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        if (a.getNumSamples() != b.getNumSamples() || a.getNumChannels() != b.getNumChannels())
            return 1.0e9;
        double d = 0.0, r = 0.0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
            {
                const double x = (double) a.getSample (ch, i) - b.getSample (ch, i);
                d += x * x;
                r += (double) b.getSample (ch, i) * b.getSample (ch, i);
            }
        return 10.0 * std::log10 ((d + 1e-12) / (r + 1e-12));
    };

    // Reset the graph before each bounce: the stateful synth and delay lines
    // otherwise carry a tail from the previous render into the next, and these
    // checks are about the submix guard alone.
    const auto render = [&]
    {
        app.audio->prepareOffline (kRate, kBlock);
        return bounce (app, seq, -1, 0.0, 4.0);
    };

    // NaN gain behaves as an explicit silence (0), never as NaN.
    app.audio->submixPan[0] = 0.5f;
    app.audio->submixGain[0] = nan;
    const auto nanGain = render();
    app.audio->submixGain[0] = 0.0f;
    const auto silenced = render();
    check (allFinite (nanGain), "a NaN submix gain never reaches the output as NaN");
    check (residualDb (nanGain, silenced) < -60.0, "a NaN submix gain is treated as silence, not garbage",
           juce::String (residualDb (nanGain, silenced), 1) + " dB");

    // +Inf gain is rejected the same way.
    app.audio->submixGain[0] = inf;
    const auto infGain = render();
    check (allFinite (infGain), "an Inf submix gain never reaches the output");

    // A NaN pan behaves as centre (0.5), not as a NaN-poisoned mix.
    app.audio->submixGain[0] = 1.0f;
    app.audio->submixPan[0] = nan;
    const auto nanPan = render();
    app.audio->submixPan[0] = 0.5f;
    const auto centred = render();
    check (allFinite (nanPan), "a NaN submix pan never reaches the output as NaN");
    check (residualDb (nanPan, centred) < -60.0, "a NaN submix pan is treated as centre",
           juce::String (residualDb (nanPan, centred), 1) + " dB");
}

// ---------------------------------------------------------------------------
// J9. Finger drumming on the controller: pad hits from the MIDI thread.
static void journeyHardware()
{
    journeyBegin ("J9 controller pads");
    App app;
    app.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
    app.hw->setPadMode (1);   // drums
    app.hw->refreshFastPath();

    std::thread midi ([&app] { app.hw->processMidi (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 127)); });
    midi.join();
    auto hard = app.playLive (24000);
    pump (30);
    std::thread midi2 ([&app] { app.hw->processMidi (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 40)); });
    midi2.join();
    auto soft = app.playLive (24000);
    pump (30);

    check (peakAbs (hard) > 0.1f, "pad note from the MIDI thread sounds on the next block", juce::String (db (peakAbs (hard)), 1) + " dBFS");
    check (onsets (hard, 0, 0.01f, 3000).size() == 1 && onsets (hard, 0, 0.01f, 3000)[0] == 0,
           "the hit starts on the block's first sample");
    check (rms (soft, 0) < rms (hard, 0) * 0.8, "velocity reaches the pad",
           juce::String (db (rms (soft, 0) / rms (hard, 0)), 1) + " dB at vel 40");
}

// ---------------------------------------------------------------------------
// J10. A crash, then recovery on the next launch.
static void journeyRecovery()
{
    journeyBegin ("J10 crash recovery");
    ProjectIoController::sessionLockFile().deleteFile();
    ProjectIoController::autosaveFile().deleteFile();
    juce::String song;
    {
        App a;
        a.projectIo->beginSession();
        a.generate (Obj().set ("keyPc", 7).set ("tempo", 101.0));
        a.projectIo->markDirty();
        a.projectIo->autosaveIfDirty();
        song = songXml (a);
        check (ProjectIoController::autosaveFile().existsAsFile(), "autosave written while dirty");
        // No endSession(): the app "crashed".
    }
    App b;
    b.projectIo->beginSession();
    check (b.projectIo->recoveryAvailable(), "next launch offers recovery");
    b.projectIo->restoreAutosave();
    check (songXml (b) == song, "restored session is the one that crashed");
    check (b.projectIo->isDirty(), "recovered work is marked unsaved");
    b.projectIo->endSession();
    App c;
    c.projectIo->beginSession();
    check (! c.projectIo->recoveryAvailable(), "a clean exit offers no recovery");
    c.projectIo->endSession();
}

// ---------------------------------------------------------------------------
// J11. Edit everything while the transport plays (audio thread vs UI thread).
static void journeyLiveEditing()
{
    journeyBegin ("J11 edit while playing");
    App app;
    app.generate (Obj().set ("tempo", 110.0).set ("sections", 1).set ("barsPerSection", 4));
    app.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
    app.drums->play();

    std::atomic<bool> stop { false };
    std::atomic<int> blocks { 0 };
    std::atomic<bool> finite { true };
    std::thread audioThread ([&]
    {
        juce::AudioBuffer<float> block (2, kBlock);
        juce::AudioIODeviceCallbackContext ctx;
        while (! stop.load())
        {
            block.clear();
            float* outs[2] = { block.getWritePointer (0), block.getWritePointer (1) };
            app.audio->audioDeviceIOCallbackWithContext (nullptr, 0, outs, 2, kBlock, ctx);
            if (! allFinite (block)) finite = false;
            ++blocks;
        }
    });

    std::mt19937 rng (5);
    const auto hat = wavBase64 (makeNoiseHit (0.05, 90.0, 11, true));
    for (int i = 0; i < 400; ++i)
    {
        switch (rng() % 9)
        {
            case 0: app.drums->setStep ((int) (rng() % 4), (int) (rng() % 16), (rng() & 1) != 0, 0.8f); break;
            case 1: app.drums->setPad ((int) (rng() % 4), Obj().set ("pitch", (int) (rng() % 25) - 12)); break;
            case 2: app.drums->uploadSample ((int) (rng() % 4), "Hat", hat, 0); break;
            case 3: app.drums->selectPattern ((int) (rng() % 3)); break;
            case 4: app.drums->setSwing ((rng() % 50) / 100.0); break;
            case 5: app.comp->applyRoleParam ((int) (rng() % 8), "gain", (rng() % 100) / 100.0); break;
            case 6: { static constexpr int grids[] = { 2, 3, 4, 6, 8, 12 }; app.drums->setPatternGrid (grids[rng() % 6]); break; }
            case 7: app.drums->setChannel ((int) (rng() % 4), Obj().set ("volume", (rng() % 100) / 100.0)); break;
            case 8: if (i % 50 == 0) app.comp->regenerate(); break;
        }
        pump (1);
    }
    stop = true;
    audioThread.join();
    app.drums->stop();
    check (finite.load(), "output stayed finite under 400 live edits", juce::String (blocks.load()) + " blocks rendered");
    check (blocks.load() > 100, "the audio thread kept running");
}

// ---------------------------------------------------------------------------
// J12. Fuzz: random UI calls with hostile arguments; nothing crashes and the
//      state stays within its documented ranges.
static void journeyFuzz()
{
    journeyBegin ("J12 fuzz the controllers");
    App app;
    app.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
    std::mt19937 rng (77);
    auto wild = [&rng] () -> juce::var
    {
        switch (rng() % 7)
        {
            case 0: return (int) (rng() % 400) - 200;
            case 1: return 1.0e30;
            case 2: return -1.0e30;
            case 3: return (double) (rng() % 1000) / 100.0;
            case 4: return juce::var ("text");
            case 5: return juce::var();
            default: return (int) (rng() % 4);
        }
    };
    const char* padKeys[] = { "volume", "pan", "pitch", "polyphony", "muteGroup", "filterCutoff", "pitchEnvAmount",
                              "lfoRate", "lfoType", "glideMs", "send1", "velStart", "velEnd", "sliceStart", "sliceEnd",
                              "offset", "rootNote", "layer", "channel", "tuneFine", "ampAttackMs", "simultTargets" };

    int renders = 0; bool finite = true; float worstPeak = 0.0f;
    for (int i = 0; i < 3000; ++i)
    {
        switch (rng() % 10)
        {
            case 0: case 1:
                app.drums->setPad ((int) wild(), Obj().set (padKeys[rng() % (sizeof (padKeys) / sizeof (*padKeys))], wild())); break;
            case 2: app.drums->setStep ((int) wild(), (int) wild(), (bool) (rng() & 1), (float) (double) wild()); break;
            case 3: app.drums->setPatternLength ((int) wild()); break;
            case 4: app.drums->setPatternGrid ((int) wild()); break;
            case 5: app.drums->setStepNudge ((int) wild(), (int) wild(), (int) wild()); break;
            case 6: app.drums->setSwing ((double) wild()); break;
            case 7: app.drums->setChannel ((int) wild(), Obj().set ("volume", wild()).set ("pan", wild())); break;
            case 8: app.drums->chopDrumSampleWith ((int) wild(), Obj().set ("mode", "regions").set ("regions", wild())); break;
            case 9: app.drums->setPad (0, Obj().set ("volume", 0.8).set ("pitch", 0)); app.drums->setStep (0, 0, true, 1.0f); break;
        }

        if (i % 300 == 299)
        {
            auto b = bounce (app, emptySong (120.0, 1), cs::AudioEngine::kDrumStem, 0.2);
            ++renders;
            finite = finite && allFinite (b);
            worstPeak = juce::jmax (worstPeak, peakAbs (b));
        }
    }
    const auto st = app.drums->state();
    bool ranges = true;
    for (int p = 0; p < 128 && ranges; ++p)
    {
        const auto pad = st["pads"][p];
        const double v = pad["volume"], pan = pad["pan"];
        ranges = std::isfinite (v) && v >= 0.0 && v <= 2.0 && pan >= 0.0 && pan <= 1.0
                 && (int) pad["pitch"] >= -24 && (int) pad["pitch"] <= 24;
    }
    check (finite, "3000 hostile calls: every render finite", juce::String (renders) + " renders, peak "
                                                                   + juce::String (db (worstPeak), 1) + " dBFS");
    check (ranges, "pad parameters stay in range");
    check (juce::JSON::parse (json (st)).isObject(), "state still serialises");
    const int len = (int) st["patternLength"];
    check (len >= 1 && len <= 128, "pattern length in range", juce::String (len));
}

// ---------------------------------------------------------------------------
// J13. Soak: every style x 3 seeds -> generate, render 4 bars. Also measures
//      the default mix's headroom (sum of stems peak, i.e. before the WAV
//      writer clamps).
static void journeySoak()
{
    // -1 dBFS: the streaming true-peak ceiling. A default song should leave it
    // free before anyone touches a fader (it used to peak at -0.1 dBFS).
    const float kHeadroomCeiling = std::pow (10.0f, -1.0f / 20.0f);
    journeyBegin ("J13 style x seed soak (song + beat)");
    const auto& styles = cs::styleProfiles();
    int runs = 0, silent = 0, nonFinite = 0, clippedRuns = 0, nondeterministic = 0;
    float worst = 0.0f;
    juce::StringArray clippedNames;
    std::vector<double> peaks;
    const auto kick64 = wavBase64 (makeKick());
    const auto snare64 = wavBase64 (makeNoiseHit (0.2, 25.0, 7, false));
    const auto hat64 = wavBase64 (makeNoiseHit (0.05, 90.0, 11, true));

    // JOURNEY_SHARD="k/n" runs every n-th style from k (Debug builds are slow).
    int shard = 0, shards = 1;
    {
        // Default: a sixth of the styles (about a minute in Release). The
        // full soak is JOURNEY_SHARD=0/1.
        const auto spec = juce::SystemStats::getEnvironmentVariable ("JOURNEY_SHARD", "0/6");
        shard = spec.upToFirstOccurrenceOf ("/", false, false).getIntValue();
        shards = juce::jmax (1, spec.fromFirstOccurrenceOf ("/", false, false).getIntValue());
    }
    std::printf ("  (%d styles, shard %d/%d)\n", (int) styles.size(), shard, shards);

    for (size_t si = (size_t) shard; si < styles.size(); si += (size_t) shards)
        for (unsigned seed : { 11u, 222u, 3333u })
        {
            App app;
            const auto overrides = Obj().set ("styleId", juce::String (styles[si].id)).set ("tempo", 96.0);
            app.generate (Obj().set ("sections", 1).set ("barsPerSection", 4));
            app.comp->randomize (Obj().set ("overrides", overrides).set ("seed", (int) seed));
            // A beat under the song, as a producer would have it: kick,
            // snare, hats from full-scale samples at default pad settings.
            app.drums->uploadSample (0, "Kick", kick64, 0);
            app.drums->uploadSample (1, "Snare", snare64, 0);
            app.drums->uploadSample (2, "Hat", hat64, 0);
            for (int st : { 0, 8, 10 }) app.drums->setStep (0, st, true, 1.0f);
            for (int st : { 4, 12 }) app.drums->setStep (1, st, true, 1.0f);
            for (int st = 0; st < 16; st += 2) app.drums->setStep (2, st, true, 0.7f);
            app.comp->rebuildSequence();
            const auto seq = app.comp->sequence();
            // Render the first 8 bars with the master pulled down 20 dB so
            // nothing is clamped by the WAV writer, then scale back: this is
            // the true peak the default mix reaches.
            const float master = app.audio->masterGain.load();
            app.audio->masterGain = master * 0.1f;
            auto b = bounce (app, seq, -1, 0.5, 32.0);
            app.audio->masterGain = master;
            ++runs;
            if (! allFinite (b)) ++nonFinite;
            if (db (rms (b, 0) * 10.0) < -50.0) ++silent;
            const float pk = peakAbs (b) * 10.0f;
            peaks.push_back (db (pk));
            worst = juce::jmax (worst, pk);
            if (pk >= kHeadroomCeiling) { ++clippedRuns; clippedNames.add (juce::String (styles[si].id) + "#" + juce::String ((int) seed)); }

            App again;
            again.generate (Obj().set ("sections", 1).set ("barsPerSection", 4));
            again.comp->randomize (Obj().set ("overrides", overrides).set ("seed", (int) seed));
            if (songXml (again) != songXml (app)) ++nondeterministic;
        }

    check (nonFinite == 0, "every render finite", juce::String (runs) + " runs");
    check (silent == 0, "no style renders silence", juce::String (silent) + " silent");
    check (nondeterministic == 0, "every (style, seed) regenerates identically", juce::String (nondeterministic) + " differ");
    std::sort (peaks.begin(), peaks.end());
    if (! peaks.empty())
        std::printf ("  default-mix true peak: min %.1f, median %.1f, max %.1f dBFS\n",
                     peaks.front(), peaks[peaks.size() / 2], peaks.back());
    check (clippedRuns == 0, "default mix leaves 1 dB of headroom (peak below -1 dBFS)",
           juce::String (clippedRuns) + "/" + juce::String (runs) + " runs clip: " + clippedNames.joinIntoString (", "));
}

// ---------------------------------------------------------------------------
// J20. Stems keep their sidechain ducking. A per-track stem must carry the
//      same ducker as the full mix, or the stems stop summing back to it.
static void journeyStemDucking()
{
    journeyBegin ("J20 stems keep their sidechain ducking");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));
    app.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);
    app.comp->rebuildSequence();
    const auto seq = app.comp->sequence();

    for (int t = 1; t < cs::AudioEngine::kNumTracks; ++t)
        app.audio->tracks[(size_t) t].mute = true;

    const int keyChannel = app.audio->drums().programCopy().pads[0].outputChannel;
    cs::DuckSettings on;
    on.keyChannel = keyChannel; on.depthDb = 6.0f; on.thresholdDb = -24.0f; on.attackMs = 1.0f; on.releaseMs = 60.0f;
    app.audio->tracks[0].setDuck (on);

    const double beats = 8.0;
    const auto mix = bounce (app, seq, -1, 0.0, beats);
    const auto trackStem = bounce (app, seq, 0, 0.0, beats);
    const auto drumStem = bounce (app, seq, cs::AudioEngine::kDrumStem, 0.0, beats);

    // Track stem + drum stem must rebuild the ducked mix (the invariant the
    // stem README promises).
    const int n = std::min ({ mix.getNumSamples(), trackStem.getNumSamples(), drumStem.getNumSamples() });
    double res = 0.0, ref = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double s = (double) trackStem.getSample (0, i) + drumStem.getSample (0, i) - mix.getSample (0, i);
        res += s * s;
        ref += (double) mix.getSample (0, i) * mix.getSample (0, i);
    }
    const double residual = 20.0 * std::log10 (std::sqrt (res / std::max (1e-12, ref)) + 1e-12);
    check (residual < -60.0, "a ducked track stem plus the drum stem sums back to the full mix",
           juce::String (residual, 1) + " dB");

    // And the stem itself carries the dip: at a kick it is below the unducked stem.
    app.audio->tracks[0].setDuck ({});
    const auto stemNoDuck = bounce (app, seq, 0, 0.0, beats);
    app.audio->tracks[0].setDuck (on);

    const double spb = kRate * 60.0 / seq.tempo;
    double worst = 1.0; int kicks = 0;
    for (double beat = 0.0; beat < beats; beat += 2.0)
    {
        const int k = (int) std::lround (beat * spb);
        const int at = k + (int) (0.006 * kRate);
        const int w = (int) (0.03 * kRate);
        double on2 = 0.0, off2 = 0.0;
        for (int i = at; i < std::min (n, at + w); ++i)
        {
            on2 += (double) trackStem.getSample (0, i) * trackStem.getSample (0, i);
            off2 += (double) stemNoDuck.getSample (0, i) * stemNoDuck.getSample (0, i);
        }
        if (off2 < 1e-9) continue;
        worst = std::min (worst, std::sqrt (on2 / off2));
        ++kicks;
    }
    check (kicks >= 1, "a kick lands under the bass in the stem", juce::String (kicks));
    check (worst < 0.75, "the per-track stem is ducked at the kick",
           juce::String (20.0 * std::log10 (worst + 1e-9), 1) + " dB");
}

// ---------------------------------------------------------------------------
// J21. Track solo isolates the mix: it must silence the drum machine too, or
//      "solo" leaves the drums playing over the soloed channel.
static void journeySoloIsolatesDrums()
{
    journeyBegin ("J21 solo isolates the drum machine");
    App app;
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 2));
    app.drums->uploadSample (0, "Kick", wavBase64 (makeKick()), 0);
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);
    app.comp->rebuildSequence();
    const auto seq = app.comp->sequence();
    const double beats = 8.0;

    int soloTrack = 0;
    if (! seq.events.empty())
        soloTrack = juce::jlimit (0, cs::AudioEngine::kNumTracks - 1, seq.events.front().track);

    // The pattern is audible in the full mix ...
    const auto fullMix = bounce (app, seq, -1, 0.0, beats);
    app.drums->clearPattern();
    const auto noDrums = bounce (app, seq, -1, 0.0, beats);
    check (diffDb (fullMix, noDrums) > -40.0, "the drum pattern is audible in the full mix",
           juce::String (diffDb (fullMix, noDrums), 1) + " dB");
    for (int st : { 0, 8 }) app.drums->setStep (0, st, true, 1.0f);

    // ... and under solo the machine is muted, so clearing the pattern changes
    // nothing at all.
    app.comp->setTrackMix (soloTrack, Obj().set ("solo", true));
    const auto soloed = bounce (app, seq, -1, 0.0, beats);
    app.drums->clearPattern();
    const auto soloedNoPattern = bounce (app, seq, -1, 0.0, beats);
    app.comp->setTrackMix (soloTrack, Obj().set ("solo", false));

    check (diffDb (soloed, soloedNoPattern) < -90.0, "solo mutes the drum machine",
           juce::String (diffDb (soloed, soloedNoPattern), 1) + " dB");
}

static void journeyTiming()
{
    journeyBegin ("J0 timing");
    auto t = [] { return juce::Time::getMillisecondCounterHiRes(); };
    double t0 = t();
    App app;
    double t1 = t();
    app.generate (Obj().set ("sections", 1).set ("barsPerSection", 4));
    double t2 = t();
    app.comp->randomize (Obj().set ("seed", 11));
    double t3 = t();
    app.comp->rebuildSequence();
    double t4 = t();
    auto b = bounce (app, app.comp->sequence(), -1, 0.5);
    double t5 = t();
    std::printf ("  app %.0f ms, generate %.0f ms, randomize %.0f ms, sequence %.0f ms, bounce %.0f ms (%d samples)\n",
                 t1 - t0, t2 - t1, t3 - t2, t4 - t3, t5 - t4, b.getNumSamples());
}

// J22. Live song transport: set the arrangement, play, advance the playhead,
//      locate, stop. The live render is judged against the same offline bounce.
static void journeyTransport()
{
    journeyBegin ("J22 song transport");
    App app;
    app.generate (Obj().set ("keyPc", 0).set ("scale", "major").set ("tempo", 120.0)
                       .set ("sections", 1).set ("barsPerSection", 2));
    app.comp->rebuildSequence();

    const auto seq = app.comp->sequence();
    const double samplesPerBeat = kRate * 60.0 / seq.tempo;
    const int songSamples = (int) std::llround ((double) seq.totalBars * seq.beatsPerBar * samplesPerBeat);
    const double totalBeats = (double) seq.totalBars * seq.beatsPerBar;

    const auto ref = bounce (app, seq, -1, 0.0);   // offline reference

    app.audio->setLiveSequence (seq);
    check (app.audio->hasLiveSequence(), "live sequence published",
           juce::String ((int) seq.events.size()) + " events");
    app.audio->transportPlay();
    check (app.audio->transportPlaying(), "transport reports playing");

    const auto pos = app.audio->transportPosition();
    check (pos.playing && pos.timeSigNumerator == seq.beatsPerBar
               && std::abs (pos.bpm - seq.tempo) < 1.0e-6,
           "transport position mirrors the song (pitch/time-sig)",
           juce::String (pos.timeSigNumerator) + "/" + juce::String (pos.timeSigDenominator)
               + " " + juce::String (pos.bpm, 1) + " BPM");

    const auto live = app.playLive (songSamples + 2 * kBlock);

    check (allFinite (live), "live transport output finite");
    check (juce::jmax (rms (live, 0), rms (live, 1)) > 1.0e-4, "live transport produced audio",
           juce::String (db (juce::jmax (rms (live, 0), rms (live, 1))), 1) + " dB");
    check (! app.audio->transportPlaying(), "transport stopped at the song end");
    check (std::abs (app.audio->transportBeat() - totalBeats) < 0.01, "playhead reached the song end",
           juce::String (app.audio->transportBeat(), 2) + " beats");

    const int n = juce::jmin (live.getNumSamples(), ref.getNumSamples());
    const double levelDelta = n > 0 ? db (rms (live, 0, 0, n) / juce::jmax (1.0e-9, rms (ref, 0, 0, n))) : 0.0;
    check (std::abs (levelDelta) < 6.0, "live level tracks the offline bounce",
           juce::String (levelDelta, 2) + " dB");

    // Locate while stopped moves the playhead, and playback continues from there.
    app.audio->transportLocate (4.0);
    app.audio->transportPlay();
    app.playLive ((int) (2.0 * samplesPerBeat));
    check (app.audio->transportPlaying() && app.audio->transportBeat() > 4.0,
           "locate moves the playhead and playback continues",
           juce::String (app.audio->transportBeat(), 2) + " beats");

    app.audio->transportStop();
    check (! app.audio->transportPlaying(), "transport stops on request");
    // A stop kills the notes; the synth's release tail still decays, so judge
    // the settled end of a long tail, not the first block.
    const auto tail = app.playLive (kBlock * 188);   // ~2 s
    const int settled = kBlock * 8;
    const double tailRms = rms (tail, 0, tail.getNumSamples() - settled, settled);
    check (tailRms < 1.0e-3, "output falls silent after stop",
           juce::String (db (tailRms), 1) + " dB");

    // The AudioPlayHead handed to hosted plugins reports the live transport.
    app.audio->transportLocate (0.0);
    app.audio->transportPlay();
    app.playLive (kBlock);
    const auto ph = app.audio->playHead() != nullptr ? app.audio->playHead()->getPosition()
                                                     : juce::Optional<juce::AudioPlayHead::PositionInfo>();
    check (ph.hasValue() && ph->getIsPlaying() && ph->getBpm().hasValue(),
           "the plugin playhead reports the live transport",
           ph.hasValue() && ph->getPpqPosition().hasValue()
               ? juce::String (*ph->getPpqPosition(), 2) + " beats" : juce::String ("no position"));
    app.audio->transportStop();
}

// J23. Arrangement recording: live notes land on the song timeline, with their
//      held length, and fold into the arrangement.
static void journeyTransportRecord()
{
    journeyBegin ("J23 transport recording");
    App app;
    app.generate (Obj().set ("keyPc", 0).set ("scale", "major").set ("tempo", 120.0)
                       .set ("sections", 1).set ("barsPerSection", 4));
    app.comp->rebuildSequence();

    const int before = (int) app.comp->sequence().events.size();

    app.audio->setLiveSequence (app.comp->sequence());
    app.audio->setTransportRecording (true);
    app.audio->transportPlay();

    app.playLive (kBlock * 4);
    app.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOn (1, 64, 0.8f));
    app.playLive (kBlock * 8);
    app.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOff (1, 64));
    app.playLive (kBlock * 2);

    const auto notes = app.audio->takeRecordedNotes();
    app.audio->setTransportRecording (false);
    app.audio->transportStop();

    check (notes.size() == 1 && notes[0].midi == 64 && notes[0].endBeat > notes[0].startBeat,
           "a live note is recorded with its held length",
           juce::String ((int) notes.size()) + " notes");

    const int added = app.comp->addRecordedNotes (notes);
    check (added == 1 && (int) app.comp->sequence().events.size() == before + 1,
           "the take folds into the arrangement",
           juce::String (added) + " added");
}

// J23b. Recording edge cases: a note still held when recording stops is kept,
//       and a note held across a loop wrap ends at the loop end (not a sliver).
static void journeyTransportRecordEdges()
{
    journeyBegin ("J23b recording edges");
    App app;
    app.generate (Obj().set ("keyPc", 0).set ("scale", "major").set ("tempo", 120.0)
                       .set ("sections", 1).set ("barsPerSection", 4));
    app.comp->rebuildSequence();
    app.audio->setLiveSequence (app.comp->sequence());

    {
        app.audio->setTransportRecording (true);
        app.audio->transportPlay();
        app.playLive (kBlock * 4);
        app.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOn (1, 60, 0.8f));
        app.playLive (kBlock * 6);
        app.audio->setTransportRecording (false);   // key still down
        const auto notes = app.audio->takeRecordedNotes();
        app.audio->transportStop();
        app.playLive (kBlock * 2);
        check (notes.size() == 1 && notes[0].midi == 60 && notes[0].endBeat > notes[0].startBeat,
               "a note still held when recording stops is kept",
               juce::String ((int) notes.size()) + " notes");
    }

    {
        app.audio->setTransportLoop (true, 0.0, 1.0);
        app.audio->transportLocate (0.0);
        app.audio->setTransportRecording (true);
        app.audio->transportPlay();
        app.playLive (kBlock * 30);
        app.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOn (1, 62, 0.8f));
        app.playLive (kBlock * 20);   // past the loop end: the playhead wrapped
        app.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOff (1, 62));
        const auto notes = app.audio->takeRecordedNotes();
        app.audio->setTransportRecording (false);
        app.audio->transportStop();
        app.audio->setTransportLoop (false, 0.0, -1.0);
        check (notes.size() == 1 && notes[0].endBeat >= notes[0].startBeat + 0.05 && notes[0].endBeat <= 1.0 + 1.0e-6,
               "a note held across a loop wrap ends at the loop end",
               notes.size() == 1 ? juce::String (notes[0].startBeat, 3) + " -> " + juce::String (notes[0].endBeat, 3)
                                 : juce::String ((int) notes.size()) + " notes");
    }
}

// J24. Metronome (sample-counted click) + count-in (pre-roll delays recording).
static void journeyMetronome()
{
    journeyBegin ("J24 metronome + count-in");
    App app;
    app.audio->setLiveSequence (emptySong (120.0, 2));
    app.audio->setMetronomeEnabled (true);
    app.audio->setMetronomeRate (2);          // 1/8 clicks -> 8 per bar
    app.audio->setMetronomeGain (1.0f);
    app.audio->transportPlay();
    const auto live = app.playLive ((int) (kRate * (60.0 / 120.0) * 8.0));   // two bars
    app.audio->transportStop();
    const auto clicks = onsets (live, 0, 0.05f, 2000);
    check (clicks.size() >= 14, "the metronome clicks every 1/8",
           juce::String ((int) clicks.size()) + " clicks");

    // Count-in: play parks below bar 1 and a note in the pre-roll records nothing.
    App app2;
    app2.generate (Obj().set ("sections", 1).set ("barsPerSection", 2).set ("tempo", 120.0));
    app2.comp->rebuildSequence();
    app2.audio->setLiveSequence (app2.comp->sequence());
    app2.audio->setCountInBars (1);
    app2.audio->setTransportRecording (true);
    app2.audio->transportPlay();
    app2.playLive (kBlock * 2);
    const bool preRoll = app2.audio->transportBeat() < 0.0;
    app2.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOn (1, 60, 0.8f));
    app2.playLive (kBlock);
    app2.audio->handleIncomingMidiMessage (nullptr, juce::MidiMessage::noteOff (1, 60));
    app2.audio->setTransportRecording (false);
    app2.audio->transportStop();
    const auto rec = app2.audio->takeRecordedNotes();
    check (preRoll, "count-in parks the playhead below bar 1",
           juce::String (app2.audio->transportBeat(), 2) + " beats");
    check (rec.empty(), "a note during the count-in is not recorded",
           rec.empty() ? juce::String ("none") : juce::String (rec[0].startBeat, 3) + " beats");
}

void runJourneysPart2()
{
    const auto args = juce::JUCEApplicationBase::getCommandLineParameterArray();
    juce::String only;
    for (const auto& a : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("JOURNEY", {}), false))
        only = a;
    auto want = [&only] (const char* id) { return only.isEmpty() || only == id; };

    if (only == "J0") journeyTiming();
    if (want ("J3"))  journeyArrange();
    if (want ("J4"))  journeyChop();
    if (want ("J5"))  journeySoundDesign();
    if (want ("J6"))  journeyMixer();
    if (want ("J7"))  journeySaveReopen();
    if (want ("J8"))  journeyKitInterchange();
    if (want ("J9"))  journeyHardware();
    if (want ("J10")) journeyRecovery();
    if (want ("J11")) journeyLiveEditing();
    if (want ("J12")) journeyFuzz();
    if (want ("J13")) journeySoak();
    if (want ("J14")) journeyInputRecord();
    if (want ("J15")) journeyAutomixCapture();
    if (want ("J16")) journeyDucking();
    if (want ("J17")) journeyTrackKeyDucking();
    if (want ("J18")) journeyDrumRouting();
    if (want ("J19")) journeyHostileSubmix();
    if (want ("J20")) journeyStemDucking();
    if (want ("J21")) journeySoloIsolatesDrums();
    if (want ("J22")) journeyTransport();
    if (want ("J23")) journeyTransportRecord();
    if (want ("J23") || only == "J23b") journeyTransportRecordEdges();
    if (want ("J24")) journeyMetronome();
}
