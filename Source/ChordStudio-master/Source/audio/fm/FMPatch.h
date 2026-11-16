#pragma once

#include "AlgorithmInfo.h"

#include <array>
#include <string>
#include <vector>

namespace cs::fm
{
    // One CS-6 operator. Values are stored in the same 0..N display ranges the
    // editor UI uses; the render core normalizes them. This is the chip's own
    // parameter set, not a Yamaha voice layout.
    struct OperatorPatch
    {
        // Four-segment envelope: attack -> L1, decay -> L2, decay -> L3, and on
        // note-off release to L4. Rates are speeds (0..99), levels 0..99.
        int rate1 = 95, rate2 = 72, rate3 = 55, rate4 = 72;
        int level1 = 99, level2 = 72, level3 = 45, level4 = 0;

        // Key scaling: output level leans left/right of `breakPoint`.
        int breakPoint = 39; // 0..99 (note position)
        int leftDepth = 0;   // 0..99
        int rightDepth = 0;  // 0..99
        int leftCurve = 0;   // 0..3
        int rightCurve = 0;  // 0..3

        int rateScale = 0;   // 0..7  (envelope rate key tracking)
        int ampModSens = 0;  // 0..3  (LFO amplitude sensitivity)
        int keyVelSens = 0;  // 0..7  (velocity -> output)

        int outputLevel = 99; // 0..99
        int oscMode = 0;      // 0 ratio, 1 fixed-Hz

        int coarse = 1;  // ratio mode: 0..31 integer ratio; fixed: index
        int fine = 0;    // 0..99
        int detune = 7;  // 0..14, centred at 7

        int wave = 0;    // 0 sine, 1 saw, 2 square, 3 resonant
    };

    // Subtractive "Analog" chip parameters (Juno- and Moog-flavoured models).
    struct AnalogPatch
    {
        int model = 0; // 0 Juno, 1 Moog

        // Oscillators. Wave: 0 sine, 1 saw, 2 pulse, 3 triangle, 4 noise.
        int osc1Wave = 1;
        int osc2Wave = 1;
        int osc3Wave = 1;
        int osc1Level = 99; // 0..99
        int osc2Level = 0;  // 0..99
        int osc3Level = 0;  // 0..99
        int osc2Detune = 50; // 0..100, centred at 50
        int osc3Detune = 50; // 0..100, centred at 50
        int pulseWidth = 50; // 0..99
        int pwmDepth = 0;    // 0..99
        int subLevel = 0;    // 0..99 (Juno sub)
        int noiseLevel = 0;  // 0..99

        // Resonant low-pass filter.
        int cutoff = 90;          // 0..127
        int resonance = 20;       // 0..127
        int filterEnvAmount = 100; // 0..199, centred at 100
        int filterKeyTrack = 50;  // 0..99

        // Filter and amplitude envelopes (0..99; higher = longer, 0 = ~1 ms).
        int fAttack = 2, fDecay = 67, fSustain = 30, fRelease = 60;
        int aAttack = 2, aDecay = 70, aSustain = 75, aRelease = 60;

        // LFO.
        int lfoRate = 30; // 0..99
        int lfoWave = 0;  // 0 sine, 1 triangle, 2 saw, 3 square
        int lfoPitch = 0; // 0..99
        int lfoFilter = 0; // 0..99
        int lfoAmp = 0;   // 0..99

        // Output.
        int drive = 0;   // 0..99
        int chorus = 35; // 0..99
        int glide = 0;   // 0..99
        int volume = 80; // 0..99
    };

    // A complete patch. `engine` picks the chip: 0 = CS-6 FM, 1 = Analog.
    struct FMPatch
    {
        static constexpr int kEngineCS6 = 0;
        static constexpr int kEngineAnalog = 1;

        std::array<OperatorPatch, kNumOperators> op {};
        std::array<int, 4> pitchRate { 0, 0, 0, 0 };
        std::array<int, 4> pitchLevel { 50, 50, 50, 50 };

        int algorithmIndex = 15; // 0..kNumAlgorithms-1
        int feedback = 0;        // 0..7 global feedback amount
        int oscKeySync = 1;      // 0..1 reset phases on note-on
        int transpose = 24;      // 0..48, centred at 24
        int pitchModSens = 3;    // 0..7 pitch-bend / mod depth

        int lfoSpeed = 0;      // 0..99
        int lfoDelay = 0;      // 0..99
        int lfoPitchDepth = 0; // 0..99
        int lfoAmpDepth = 0;   // 0..99
        int lfoSync = 1;       // 0 free-run, 1 reset phase on note-on
        int lfoWave = 0;       // 0..5

        // Voice-level controls, shared by both engines unless noted.
        int volume = 80;        // 0..99 patch output trim (both engines): 80 = unity,
                                // 0.4 dB per step, 99 = +7.6 dB, 0 = silent
        int unison = 1;         // 1..4 stacked voices per key
        int unisonDetune = 20;  // 0..99 stack detune, up to +/-50 cents at the edges
        int spread = 0;         // 0..99 stereo width: spreads the stack, or pans by key when unison = 1
        int glide = 0;          // 0..99 CS-6 portamento time, 0 = off (Analog has analog.glide)

        int engine = kEngineCS6; // 0 CS-6 FM, 1 Analog
        AnalogPatch analog;

        std::string name { "INIT VOICE" };

        FMPatch();

        // A single sine carrier: audible, predictable, safe as the fallback
        // when a track has no instrument loaded.
        static FMPatch initPatch();

        int algorithm() const { return algorithmIndex; }

        void setName (const std::string& newName);
        std::string getName() const { return name; }

        // Dot-path access to any integer parameter, for the UI bridge:
        //   "algorithm", "lfo.speed", "op3.rate1", "pitchEnv.level2"
        // Returns nullptr for an unknown path.
        int* intField (const std::string& path);
        const int* intField (const std::string& path) const;

        // Range for `intField` paths: [lo, hi]. Returns false if unknown.
        static bool fieldRange (const std::string& path, int& lo, int& hi);

        // One addressable integer parameter. This is the single source of truth
        // for the UI bridge, which enumerates these instead of hard-coding a
        // second copy of the field list.
        struct FieldInfo
        {
            std::string path;
            int lo;
            int hi;
        };

        // Every `intField` path with its range.
        static const std::vector<FieldInfo>& fieldInfos();

        // Clamps every parameter into its legal range.
        void sanitize();

        // Compact, XML-attribute-safe single-line form. Round-trips exactly.
        std::string serialize() const;
        static bool deserialize (const std::string& text, FMPatch& out);
    };

    // True if `op` (0-5) reaches the output under the patch's algorithm.
    bool operatorIsCarrier (const FMPatch& patch, int op);
}
