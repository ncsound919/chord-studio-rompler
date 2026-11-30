// Headless tests for chord engine, detection, generation, remap, and band relay.
#include <JuceHeader.h>

#include "ChordProgression.h"
#include "BandCoordinator.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    int checks = 0;
    int failures = 0;

    void check (bool condition, const char* label)
    {
        ++checks;
        if (! condition)
        {
            ++failures;
            std::printf ("FAIL: %s\n", label);
        }
    }

    template <typename T>
    void checkEq (T a, T b, const char* label)
    {
        check (a == b, label);
    }

    void testChordNotesAndLabels()
    {
        romp::ChordStep s;
        s.root = 0; s.quality = 0; s.octave = 4; s.inversion = 0; s.enabled = true;
        auto notes = romp::ChordProgression::notesForStep (s);
        check (notes.size() == 3, "maj triad has 3 notes");
        checkEq (notes[0], 60, "C4 root");
        checkEq (notes[1], 64, "C4 major third");
        checkEq (notes[2], 67, "C4 fifth");
        check (romp::ChordProgression::stepLabel (s) == "CMaj", "C maj label");

        s.quality = 4; // m7
        s.inversion = 1;
        notes = romp::ChordProgression::notesForStep (s);
        check (notes.size() == 4, "m7 has 4 notes");
        check (notes[0] >= 60, "inversion moves lowest note up");
    }

    void testDetection()
    {
        auto d = romp::ChordProgression::detectChord ({ 60, 64, 67 });
        check (d.valid, "C major detected");
        check (d.symbol.contains ("C"), "C major symbol contains C");
        check (d.quality == "Maj" || d.symbol == "C", "C major quality");

        auto dm = romp::ChordProgression::detectChord ({ 57, 60, 64 }); // A C E = Am
        check (dm.valid, "Am detected");
        check (dm.symbol.contains ("A"), "Am symbol contains A");

        auto d7 = romp::ChordProgression::detectChord ({ 60, 64, 67, 70 }); // C7
        check (d7.valid, "C7 detected");
        check (d7.symbol.contains ("7"), "C7 has 7");

        auto empty = romp::ChordProgression::detectChord ({});
        check (! empty.valid, "empty detection invalid");
    }

    void testGenerationAndRandomize()
    {
        romp::ChordProgression p;
        p.generateProgression (0, 0, 0, 42, 8); // soul-ish, C major
        auto snap = p.getSnapshot();
        checkEq (snap.length, 8, "generated length 8");
        checkEq (snap.keyRoot, 0, "generated key root C");
        checkEq (snap.styleIndex, 0, "generated style index");
        check (snap.steps[0].enabled, "first step enabled");
        check (snap.steps[7].enabled, "last step enabled within length");

        auto before = snap.steps[2].root;
        p.randomizeProgression (1.0f, true, 123);
        auto after = p.getSnapshot();
        checkEq (after.length, 8, "randomize keeps length");
        checkEq (after.keyRoot, 0, "randomize keepKey");
        // at least something should be valid
        bool anyEnabled = false;
        for (int i = 0; i < after.length; ++i) anyEnabled |= after.steps[(size_t) i].enabled;
        check (anyEnabled, "randomize keeps some enabled steps");
        (void) before;
    }

    void testFollowDetectedRemap()
    {
        romp::ChordProgression p;
        p.setEnabled (true);
        p.setInputMode ((int) romp::ChordInputMode::followDetected);

        juce::MidiBuffer in, out;
        in.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        in.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
        in.addEvent (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100), 10);
        p.processInputMidi (in, out, 64);

        int noteOns = 0;
        for (const auto m : out)
            if (m.getMessage().isNoteOn()) ++noteOns;
        check (noteOns >= 3, "followDetected emits chord notes");

        auto det = p.getDetectedChord();
        check (det.valid, "followDetected updates detection");
        check (det.noteCount >= 3, "detected held notes");
    }

    void testNoteMapRemap()
    {
        romp::ChordProgression p;
        p.setEnabled (true);
        p.setInputMode ((int) romp::ChordInputMode::noteMap);
        p.setLength (4);
        juce::MidiBuffer in, out;
        in.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0); // C2 -> step 0
        p.processInputMidi (in, out, 64);
        int ons = 0;
        for (const auto m : out) if (m.getMessage().isNoteOn()) ++ons;
        check (ons >= 3, "noteMap triggers chord");
    }

    void testBandCoordinator()
    {
        auto& bc = romp::BandCoordinator::getInstance();
        const juce::String band = "TestBand-" + juce::Uuid().toString().substring (0, 8);
        const juce::String a = "inst-a-" + band;
        const juce::String b = "inst-b-" + band;

        romp::BandMemberState ma;
        ma.instanceId = a; ma.bandId = band; ma.role = "keys"; ma.instrument = "Keys"; ma.isLeader = true; ma.followBand = false;
        ma.lastSeenMs = juce::Time::getMillisecondCounterHiRes(); ma.detectedSymbol = "Cmaj7"; ma.hasChord = true;
        bc.registerOrUpdate (ma);

        romp::BandMemberState mb;
        mb.instanceId = b; mb.bandId = band; mb.role = "bass"; mb.instrument = "Bass"; mb.isLeader = false; mb.followBand = true;
        mb.lastSeenMs = juce::Time::getMillisecondCounterHiRes(); mb.hasChord = true;
        bc.registerOrUpdate (mb);

        auto snap = bc.getSnapshot (band, b);
        checkEq ((int) snap.members.size(), 2, "band has 2 members");
        check (snap.hasLeader, "band has leader");
        check (snap.leader.instanceId == a, "leader is instance a");

        auto leader = bc.getLeaderState (band);
        check (leader.instanceId == a, "getLeaderState returns leader");

        bc.setLeader (band, b);
        snap = bc.getSnapshot (band, a);
        check (snap.leader.instanceId == b, "leader switched");

        bc.unregister (a);
        bc.unregister (b);
        snap = bc.getSnapshot (band, a);
        check (snap.members.empty(), "band empty after unregister");
    }

    void testStateRoundTrip()
    {
        romp::ChordProgression p;
        p.generateProgression (2, 5, 1, 99, 6); // R&B, F minor, 6 steps
        p.setInputMode ((int) romp::ChordInputMode::followDetected);
        p.setEnabled (true);
        auto v = p.toVar();

        romp::ChordProgression p2;
        p2.fromVar (v);
        auto s1 = p.getSnapshot();
        auto s2 = p2.getSnapshot();
        checkEq (s1.length, s2.length, "roundtrip length");
        checkEq (s1.keyRoot, s2.keyRoot, "roundtrip keyRoot");
        checkEq (s1.keyScale, s2.keyScale, "roundtrip keyScale");
        checkEq (s1.inputMode, s2.inputMode, "roundtrip inputMode");
        checkEq (s1.styleIndex, s2.styleIndex, "roundtrip styleIndex");
        checkEq (s1.steps[0].root, s2.steps[0].root, "roundtrip step root");
        checkEq (s1.steps[0].quality, s2.steps[0].quality, "roundtrip step quality");
    }
}

int main()
{
    std::printf ("Chord/Band tests\n");
    testChordNotesAndLabels();
    testDetection();
    testGenerationAndRandomize();
    testFollowDetectedRemap();
    testNoteMapRemap();
    testBandCoordinator();
    testStateRoundTrip();

    std::printf ("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}