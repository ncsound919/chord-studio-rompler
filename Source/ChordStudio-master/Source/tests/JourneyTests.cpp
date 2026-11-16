// User-journey tests: a producer's session end to end through the real
// controllers, judged on the audio and files that come out.
#include "tests/JourneyHarness.h"
#include "tests/AssertionCounter.h"

#include "chords/Harmony.h"
#include "chords/SongForm.h"
#include "drums/DrumKitFile.h"

#include <algorithm>
#include <map>
#include <thread>

using namespace journey;

namespace
{
    int checks = 0, failures = 0;
    juce::String currentJourney;

    void check (bool ok, const juce::String& label, const juce::String& measured = {})
    {
        ++checks;
        if (! ok) ++failures;
        std::printf ("%s [%s] %s%s\n", ok ? "  ok  " : "  FAIL", currentJourney.toRawUTF8(), label.toRawUTF8(),
                     measured.isEmpty() ? "" : ("  (" + measured + ")").toRawUTF8());
        std::fflush (stdout);
    }

    void begin (const juce::String& name)
    {
        currentJourney = name;
        std::printf ("\n== %s\n", name.toRawUTF8());
    }

    juce::File scratch (const juce::String& name)
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("chordstudio_journeys");
        dir.createDirectory();
        return dir.getChildFile (name);
    }

    juce::String ints (const std::vector<int>& v, size_t max = 12)
    {
        juce::StringArray a;
        for (size_t i = 0; i < v.size() && i < max; ++i) a.add (juce::String (v[i]));
        if (v.size() > max) a.add ("...");
        return a.joinIntoString (",");
    }

    // Kick, snare, hat on pads 0..2 through the drag-and-drop upload route.
    void loadBasicKit (App& app)
    {
        app.drums->uploadSample (0, "Journey Kick", wavBase64 (makeKick()), 0);
        app.drums->uploadSample (1, "Journey Snare", wavBase64 (makeNoiseHit (0.2, 25.0, 7, false)), 0);
        app.drums->uploadSample (2, "Journey Hat", wavBase64 (makeNoiseHit (0.05, 90.0, 11, true)), 0);
    }

    int padSolo (App& app, int pad, bool on)
    {
        app.drums->setPad (pad, Obj().set ("solo", on));
        return pad;
    }
}

// ---------------------------------------------------------------------------
// J1. Build a boom-bap beat from scratch: drop three samples on pads, program
//     a swung 16th pattern at 90 BPM, play it live and bounce it.
static void journeyBeat()
{
    begin ("J1 beat from scratch");
    App app;
    app.generate (Obj().set ("tempo", 90.0));
    loadBasicKit (app);

    const auto st = app.drums->state();
    check ((bool) st["pads"][0]["hasSample"] && (bool) st["pads"][1]["hasSample"] && (bool) st["pads"][2]["hasSample"],
           "three dropped samples land on pads 1-3");
    check (st["pads"][0]["sample"].toString() == "Journey Kick", "pad keeps the dropped file's name");
    check (! app.anyFailureNotified(), "no failure toast while loading", app.lastNotification());

    app.drums->setPatternLength (16);
    for (int s : { 0, 7, 10 })     app.drums->setStep (0, s, true, 1.0f);
    for (int s : { 4, 12 })        app.drums->setStep (1, s, true, 1.0f);
    for (int s = 0; s < 16; ++s)   app.drums->setStep (2, s, true, 0.7f);
    app.drums->setSwingDivision (16);
    app.drums->setSwing ((58.0 - 50.0) / 50.0);

    const auto st2 = app.drums->state();
    check (std::abs ((double) st2["patternSwing"] - 0.16) < 1e-9, "swing reads back as 58%",
           juce::String (50.0 + 50.0 * (double) st2["patternSwing"], 2) + "%");
    check ((double) st2["pattern"][0][7] > 0.0 && (double) st2["pattern"][1][4] > 0.0, "steps read back in the grid");

    // Expected sample positions at 90 BPM, 48 kHz: a 16th is 8000 samples; a
    // swung (odd) 16th lands at 58% of its 16th pair.
    auto expected = [] (int step, int bar)
    {
        const int pairStart = (step / 2) * 16000;
        return bar * 128000 + ((step % 2) == 0 ? pairStart : pairStart + 9280);
    };

    // Per-pad bounces with solo, so each pad's onsets are unambiguous.
    const auto song = emptySong (90.0, 2);
    std::map<int, std::vector<int>> want { { 0, {} }, { 1, {} }, { 2, {} } };
    for (int bar = 0; bar < 2; ++bar)
    {
        for (int s : { 0, 7, 10 }) want[0].push_back (expected (s, bar));
        for (int s : { 4, 12 })    want[1].push_back (expected (s, bar));
        for (int s = 0; s < 16; ++s) want[2].push_back (expected (s, bar));
    }

    for (int pad = 0; pad < 3; ++pad)
    {
        padSolo (app, pad, true);
        const auto b = bounce (app, song, cs::AudioEngine::kDrumStem, 1.0);
        padSolo (app, pad, false);
        const auto got = onsets (b, 0, 0.02f, 3000);
        check (got == want[pad], "pad " + juce::String (pad + 1) + " bounce onsets on the swung grid, sample-exact",
               "got " + ints (got) + " want " + ints (want[pad]));
        check (b.getNumSamples() == 256000 + 48000, "bounce length = 2 bars + 1 s tail",
               juce::String (b.getNumSamples()));
    }

    // Live: the Play button, then the device callback.
    padSolo (app, 0, true);
    app.drums->play();
    const auto live = app.playLive (256000);
    app.drums->stop();
    padSolo (app, 0, false);
    const auto liveOn = onsets (live, 0, 0.02f, 3000);
    check (liveOn == want[0], "live playback onsets match the bounce", "got " + ints (liveOn));
    check (allFinite (live), "live output finite");

    // Full mix: all three pads, nothing clips on a default kit.
    const auto mix = bounce (app, song, cs::AudioEngine::kDrumStem, 1.0);
    check (allFinite (mix) && peakAbs (mix) <= 1.0f, "drum mix finite and <= 0 dBFS",
           "peak " + juce::String (db (peakAbs (mix)), 1) + " dBFS");
}

// ---------------------------------------------------------------------------
// J2. Write a progression in A minor at 87.35 BPM, then export MIDI, WAV,
//     stems, MP3 and AAC, and check each file against the song.
static void journeyChords()
{
    begin ("J2 progression to exports");
    App app;
    app.generate (Obj().set ("keyPc", 9).set ("scale", "minor").set ("tempo", 87.35)
                       .set ("sections", 3).set ("barsPerSection", 4));

    const auto& composition = app.comp->composition();
    int chords = 0, badNotes = 0;
    for (const auto& section : composition.sections)
        for (const auto& c : section.chords)
        {
            ++chords;
            for (int n : c.voicing.notes) if (n < 0 || n > 127) ++badNotes;
        }

    check (composition.sections.size() == 3, "three sections generated", juce::String ((int) composition.sections.size()));
    check (chords >= 12 && badNotes == 0, "chords generated with valid voicings",
           juce::String (chords) + " chords, " + juce::String (badNotes) + " bad notes");

    app.comp->rebuildSequence();
    const auto seq = app.comp->sequence();
    check (std::abs (seq.tempo - 87.35) < 1e-9, "fractional tempo reaches the sequence", juce::String (seq.tempo, 4));
    check (seq.totalBars == 12, "sequence is 12 bars", juce::String (seq.totalBars));

    std::map<int, int> perTrack;
    for (const auto& e : seq.events) ++perTrack[e.track];
    check (perTrack.size() >= 2, "at least two roles play notes", juce::String ((int) perTrack.size()) + " tracks");

    // MIDI.
    const auto mid = scratch ("j2.mid");
    mid.deleteFile();
    check (app.projectIo->exportMidiTo (mid) && mid.existsAsFile(), "MIDI export writes a file");
    {
        juce::MidiFile mf;
        juce::FileInputStream in (mid);
        const bool parsed = in.openedOk() && mf.readFrom (in);
        check (parsed, "exported MIDI parses");
        int noteOns = 0; double tempoUs = 0.0;
        for (int t = 0; t < mf.getNumTracks(); ++t)
            for (auto* ev : *mf.getTrack (t))
            {
                if (ev->message.isNoteOn()) ++noteOns;
                if (ev->message.isTempoMetaEvent() && tempoUs == 0.0) tempoUs = ev->message.getTempoSecondsPerQuarterNote() * 1.0e6;
            }
        check (std::abs (tempoUs - 60.0e6 / 87.35) <= 1.0, "MIDI tempo is 87.35 BPM", juce::String (60.0e6 / tempoUs, 3));
        check (noteOns == (int) seq.events.size(), "every sequence note is in the MIDI file",
               juce::String (noteOns) + " vs " + juce::String ((int) seq.events.size()));
    }

    // WAV.
    const auto wav = scratch ("j2.wav");
    const auto result = app.projectIo->renderWavTo (wav, seq);
    check (result.ok, "WAV render reports success", result.message);
    const auto b = readWav (wav);
    const int songSamples = (int) std::ceil (12 * 4 * 60.0 / 87.35 * kRate);
    check (b.getNumSamples() == songSamples + (int) kRate, "WAV length = song + 1 s tail",
           juce::String (b.getNumSamples()) + " vs " + juce::String (songSamples + (int) kRate));
    check (allFinite (b), "WAV finite");
    check (db (rms (b, 0)) > -40.0, "WAV is not silent", juce::String (db (rms (b, 0)), 1) + " dBFS rms");
    auto clipped = [] (const juce::AudioBuffer<float>& x)
    {
        int n = 0;
        for (int ch = 0; ch < x.getNumChannels(); ++ch)
            for (int i = 0; i < x.getNumSamples(); ++i)
                if (std::abs (x.getSample (ch, i)) >= 0.9999f) ++n;
        return n;
    };
    const int mixClips = clipped (b);
    check (mixClips == 0, "WAV does not clip", juce::String (mixClips) + " samples at full scale, peak "
                                                 + juce::String (db (peakAbs (b)), 2) + " dBFS");

    // Stems: every playing role gets one, and the stems sum to the mix (the
    // README in the stem folder promises exactly that).
    auto folder = scratch ("j2_stems");
    folder.deleteRecursively();
    folder.createDirectory();
    ProjectIoController::StemJob job;
    juce::String error;
    check (app.projectIo->planStems (folder, job, error), "stem plan", error);
    const auto stems = app.projectIo->renderStems (job);
    check (stems.ok, "stems render", stems.message);
    check ((int) job.plan.size() == (int) perTrack.size(), "one stem per playing role",
           juce::String ((int) job.plan.size()));
    check (folder.getChildFile ("README.txt").existsAsFile() && folder.getChildFile ("Chord Studio Stems.mid").existsAsFile(),
           "stem folder has README and MIDI");

    juce::AudioBuffer<float> sum (2, b.getNumSamples());
    sum.clear();
    bool lengthsOk = true;
    for (const auto& entry : job.plan)
    {
        const auto s = readWav (folder.getChildFile (entry.second + ".wav"));
        std::printf ("  info: stem %s peak %.2f dBFS rms %.1f dBFS clips %d\n", entry.second.toRawUTF8(), db (peakAbs (s)), db (rms (s, 0)), clipped (s));
        lengthsOk = lengthsOk && s.getNumSamples() == b.getNumSamples();
        for (int ch = 0; ch < 2; ++ch)
            sum.addFrom (ch, 0, s, ch, 0, juce::jmin (s.getNumSamples(), sum.getNumSamples()));
    }
    check (lengthsOk, "every stem has the mix's length");
    juce::AudioBuffer<float> diff (sum);
    for (int ch = 0; ch < 2; ++ch) diff.addFrom (ch, 0, b, ch, 0, b.getNumSamples(), -1.0f);
    const double residual = db (rms (diff, 0) / juce::jmax (1e-12, rms (b, 0)));
    check (residual < -60.0, "stems sum back to the full mix", juce::String (residual, 1) + " dB residual");

    // MP3 / AAC through ffmpeg.
    const auto mp3 = scratch ("j2.mp3");
    const auto m4a = scratch ("j2.m4a");
    mp3.deleteFile(); m4a.deleteFile();
    // MP3/AAC need ffmpeg on PATH (the app says so); skip, loudly, without it.
    // Probe with the same drain discipline as runFfmpeg: ChildProcess only
    // advances its redirected-output buffer when it is read, so a child that
    // out-fills the 8 KiB buffer blocks on write forever. `ffmpeg -version`
    // fits today, but this is the same latent deadlock the AAC path had.
    const auto probeDeadline = juce::Time::getMillisecondCounter() + 30000;
    juce::ChildProcess probe;
    bool haveFfmpeg = false;

    if (probe.start ("ffmpeg -version"))
    {
        juce::String probeOut;
        char buffer[4096];

        for (;;)
        {
            bool readAnything = false;

            for (;;)
            {
                const auto read = probe.readProcessOutput (buffer, sizeof (buffer));

                if (read <= 0)
                    break;

                // Byte-safe: ffmpeg's -version banner can contain non-ASCII
                // bytes, and String::append(const char*, int) jasserts on them.
                probeOut += juce::String::fromUTF8 (buffer, (size_t) read);
                readAnything = true;
            }

            if (! probe.isRunning() || juce::Time::getMillisecondCounter() > probeDeadline)
            {
                probe.kill();
                break;
            }

            if (! readAnything)
                juce::Thread::sleep (2);
        }

        haveFfmpeg = probeOut.contains ("ffmpeg");
    }

    if (haveFfmpeg)
    {
        juce::String mp3Log, aacLog;
        const bool mp3Ok = app.audio->convertWavToMp3 (wav, mp3, &mp3Log);
        // ffmpeg is an external process: on a failure its own log is the
        // diagnosis, so keep it in the measured text rather than just a size.
        check (mp3Ok && mp3.getSize() > 10000, "MP3 export",
               juce::String (mp3.getSize()) + " bytes" + (mp3Ok ? "" : " | " + mp3Log));
        const bool aacOk = app.audio->convertWavToAac (wav, m4a, &aacLog);
        check (aacOk && m4a.getSize() > 10000, "AAC export",
               juce::String (m4a.getSize()) + " bytes" + (aacOk ? "" : " | " + aacLog));
    }
    else
    {
        std::printf ("  SKIP [J2] MP3/AAC export: ffmpeg is not on PATH\n");
        check (! app.audio->convertWavToMp3 (wav, mp3), "MP3 export fails cleanly without ffmpeg");
    }
}

void runJourneysPart2();   // JourneyTests2.cpp

int main (int argc, char** argv)
{
    cs::test::AssertionCounter assertions;
    juce::ScopedJuceInitialiser_GUI juceInit;
    csapp::loadExternalData();
    // Never touch the real autosave / session lock (J10 deletes them).
    ProjectIoController::setSessionDataDirectoryForTesting (scratch ("session"));

    juce::ignoreUnused (argc, argv);
    const juce::String only = juce::SystemStats::getEnvironmentVariable ("JOURNEY", {});
    auto want = [&only] (const char* id) { return only.isEmpty() || only == id; };

    if (want ("J1")) journeyBeat();
    if (want ("J2")) journeyChords();
    runJourneysPart2();

    currentJourney = "all";
    check (assertions.count() == 0, "no JUCE assertion fired", juce::String (assertions.count()));
    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

// Shared with part 2.
void journeyCheck (bool ok, const juce::String& label, const juce::String& measured) { check (ok, label, measured); }
void journeyBegin (const juce::String& name) { begin (name); }
juce::File journeyScratch (const juce::String& name) { return scratch (name); }
