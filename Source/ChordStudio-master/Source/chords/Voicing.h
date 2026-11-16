#pragma once

#include "Chord.h"
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace cs
{
    enum class VoicingStyle
    {
        Close,
        Drop2,
        Drop3,
        Rootless,
        Spread
    };

    struct Voicing
    {
        std::vector<int> notes;   // MIDI, low to high
        VoicingStyle style = VoicingStyle::Close;
        int rootPc = 0;
        int bassNote = 60;
    };

    // All candidate voicings for a chord (close / drop2 / drop3 / rootless / spread).
    std::vector<Voicing> generateVoicingCandidates (const Chord& chord, int targetOctave = 4);

    // Stable ids for the blend UI / settings: "close", "drop2", "drop3",
    // "rootless", "spread".
    const char* voicingStyleId (VoicingStyle style);
    bool voicingStyleFromId (const std::string& id, VoicingStyle& out);

    // Weighted pick of a voicing style from blend weights (id -> weight). An
    // empty/zero blend returns the fallback.
    VoicingStyle pickVoicingStyle (const std::vector<std::pair<std::string, double>>& blend,
                                   VoicingStyle fallback, std::mt19937& rng);

    // Smoothness cost: total motion (nearest-unclaimed pairing) + crossing penalty
    // - common-tone bonus. Lower is smoother.
    double voiceLeadingCost (const std::vector<int>& previous, const std::vector<int>& next);

    Voicing pickBestVoicing (const std::vector<Voicing>& candidates, const Voicing* previous);

    // Same, but density in [-1,1] tilts the pick toward fewer notes (-1, sparse
    // keys persona) or more notes (+1, dense), keeping voice-leading primary.
    Voicing pickBestVoicing (const std::vector<Voicing>& candidates, const Voicing* previous,
                             double densityBias);

    // The bass for one chord. `midi` is always the chord's bass note -- its
    // root, or the slash bass -- and is what sounds on the downbeat. Motion
    // (a fifth, a chromatic approach into the next root) is a separate pickup
    // played at the end of the chord. The old model returned the motion note
    // *instead of* the root, so 79% of chords had the fifth or a non-chord
    // tone as their only bass note.
    struct BassNote
    {
        enum class Role { Root, Fifth, Passing, Approach };
        int midi = 36;
        Role role = Role::Root;
        int pickup = -1;                  // -1 = none
        Role pickupRole = Role::Approach;
    };

    enum class BassMotion { Pocket, Pedal, Walk, Counterpoint };

    // pocket|pedal|walk|counterpoint, anything else is Pocket.
    BassMotion bassMotionFromId (const std::string& id);

    // Downbeat root plus an optional pickup leading into the next chord's root.
    BassNote generateBassNote (int rootPc, int nextRootPc, bool hasNext, int octave = 2);
    BassNote generateBassNoteWithMotion (int rootPc, int nextRootPc, bool hasNext,
                                         BassMotion motion, int octave = 2);
}
