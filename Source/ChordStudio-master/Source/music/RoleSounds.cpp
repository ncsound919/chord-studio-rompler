#include "music/RoleSounds.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    using fm::AnalogPatch;
    using fm::FMPatch;
    using fm::OperatorPatch;

    namespace
    {
        // ---- CS-6 algorithm indices (see AlgorithmInfo.cpp) ------------------
        constexpr int ALG_PAIRS = 5;   // three 2-operator stacks (op1>op0, 3>2, 5>4)
        constexpr int ALG_ADD   = 15;  // six parallel carriers

        struct Env { int r1, r2, r3, r4, l1, l2, l3, l4; };

        // Envelope archetypes, shared so the roles read as one instrument set.
        constexpr Env ENV_PLUCK   { 95, 72, 55, 72, 99, 72, 45, 0 };  // percussive, decays
        constexpr Env ENV_SUSTAIN { 95, 60, 50, 72, 99, 95, 90, 0 };  // holds
        constexpr Env ENV_SLOW    { 45, 55, 45, 55, 99, 90, 90, 0 };  // pad swell
        constexpr Env ENV_PERC    { 96, 82, 62, 76, 99, 52, 22, 0 };  // bell/EP tine
        constexpr Env ENV_BELL    { 96, 58, 46, 62, 99, 72, 52, 0 };
        constexpr Env ENV_SHORT   { 98, 92, 84, 88, 99, 40,  0, 0 };  // clicky, near-zero sustain

        int clamp (int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
        float clampf (float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

        struct OpSpec
        {
            double ratio = 1.0;
            int out = 0;
            Env env = ENV_SUSTAIN;
            int detune = 7;
            int kvs = 0;   // key-velocity sensitivity 0..7 (velocity -> output)
            int rs = 0;    // envelope rate key-scaling 0..7
            int amp = 0;   // LFO amplitude sensitivity 0..3
            int wave = 0;  // 0 sine, 1 saw, 2 square, 3 resonant
        };

        void setOp (FMPatch& patch, int op, const OpSpec& s)
        {
            auto& o = patch.op[(size_t) op];
            o.rate1 = clamp (s.env.r1, 0, 99);
            o.rate2 = clamp (s.env.r2, 0, 99);
            o.rate3 = clamp (s.env.r3, 0, 99);
            o.rate4 = clamp (s.env.r4, 0, 99);
            o.level1 = clamp (s.env.l1, 0, 99);
            o.level2 = clamp (s.env.l2, 0, 99);
            o.level3 = clamp (s.env.l3, 0, 99);
            o.level4 = clamp (s.env.l4, 0, 99);
            o.outputLevel = clamp (s.out, 0, 99);
            o.detune = clamp (s.detune, 0, 14);
            o.keyVelSens = clamp (s.kvs, 0, 7);
            o.rateScale = clamp (s.rs, 0, 7);
            o.ampModSens = clamp (s.amp, 0, 3);
            o.wave = clamp (s.wave, 0, 3);
            o.oscMode = 0;

            const double ratio = s.ratio < 0.0 ? 0.0 : s.ratio;
            o.coarse = ratio < 1.0 ? 0 : clamp ((int) ratio, 0, 31);
            o.fine = clamp ((int) std::lround ((ratio - std::floor (ratio)) * 100.0), 0, 99);
        }

        FMPatch cs6 (const char* name, int algorithm, int feedback,
                     const std::array<OpSpec, 6>& ops,
                     int unison = 1, int detune = 12, int spread = 0,
                     int lfoSpeed = 0, int lfoDelay = 0, int lfoPitch = 0, int lfoAmp = 0,
                     int lfoWave = 0, int volume = 80)
        {
            FMPatch p;

            for (int op = 0; op < 6; ++op)
                setOp (p, op, ops[(size_t) op]);

            p.engine = FMPatch::kEngineCS6;
            p.algorithmIndex = clamp (algorithm, 0, fm::kNumAlgorithms - 1);
            p.feedback = clamp (feedback, 0, 7);
            p.lfoSpeed = clamp (lfoSpeed, 0, 99);
            p.lfoDelay = clamp (lfoDelay, 0, 99);
            p.lfoPitchDepth = clamp (lfoPitch, 0, 99);
            p.lfoAmpDepth = clamp (lfoAmp, 0, 99);
            p.lfoWave = clamp (lfoWave, 0, 5);
            p.unison = clamp (unison, 1, 4);
            p.unisonDetune = clamp (detune, 0, 99);
            p.spread = clamp (spread, 0, 99);
            p.volume = clamp (volume, 0, 99);
            p.setName (name);
            return p;
        }

        FMPatch analog (const char* name, AnalogPatch a, int unison = 1, int detune = 12,
                        int spread = 0, int glide = 0, int volume = 80)
        {
            FMPatch p;
            p.engine = FMPatch::kEngineAnalog;
            p.analog = a;
            p.unison = clamp (unison, 1, 4);
            p.unisonDetune = clamp (detune, 0, 99);
            p.spread = clamp (spread, 0, 99);
            p.glide = clamp (glide, 0, 99);
            p.volume = clamp (volume, 0, 99);
            p.setName (name);
            return p;
        }

        // A small, delimited family transform: enough to give a genre its own
        // colour without erasing the role's identity (so distinctness holds for
        // every family, not just the default).
        void applyFamily (FMPatch& p, const char* family)
        {
            const bool vintage = std::string (family) == "vintage";
            const bool pop = std::string (family) == "pop";

            if (p.engine == FMPatch::kEngineAnalog)
            {
                auto& a = p.analog;

                if (vintage)   // warm, darker, more movement
                {
                    a.cutoff = clamp (a.cutoff - 8, 0, 127);
                    a.chorus = clamp (a.chorus + 10, 0, 99);
                    a.lfoFilter = clamp (a.lfoFilter + 6, 0, 99);
                    a.fAttack = clamp (a.fAttack + 6, 0, 99);
                    a.aRelease = clamp (a.aRelease + 6, 0, 99);
                }
                else if (pop)  // bright, tight, forward
                {
                    a.cutoff = clamp (a.cutoff + 12, 0, 127);
                    a.resonance = clamp (a.resonance + 4, 0, 127);
                    a.drive = clamp (a.drive + 8, 0, 99);
                    a.aRelease = clamp (a.aRelease - 10, 0, 99);
                    p.spread = clamp (p.spread + 10, 0, 99);
                }
                else           // modern: airy and wide
                {
                    p.spread = clamp (p.spread + 8, 0, 99);
                    a.chorus = clamp (a.chorus + 6, 0, 99);
                    a.aRelease = clamp (a.aRelease + 8, 0, 99);
                }
            }
            else // CS-6 FM
            {
                if (vintage)
                {
                    // Soften the modulators a touch and add a slow tremolo.
                    p.op[1].outputLevel = clamp (p.op[1].outputLevel - 8, 0, 99);
                    p.op[3].outputLevel = clamp (p.op[3].outputLevel - 8, 0, 99);
                    p.lfoAmpDepth = clamp (p.lfoAmpDepth + 8, 0, 99);
                    p.lfoSpeed = clamp (p.lfoSpeed + 10, 0, 99);
                }
                else if (pop)
                {
                    p.op[1].outputLevel = clamp (p.op[1].outputLevel + 6, 0, 99);
                    p.op[3].outputLevel = clamp (p.op[3].outputLevel + 6, 0, 99);
                    p.spread = clamp (p.spread + 10, 0, 99);
                }
                else
                {
                    p.spread = clamp (p.spread + 8, 0, 99);
                }
            }
        }

        // ---- the eight role sounds ------------------------------------------
        // Each is authored against the engine it picks: analog for the warm,
        // filter-driven parts (bass, pluck, stab, pad, lead), CS-6 FM for the
        // bell/percussive bodies (EP, ensemble, clav). Distinctness is checked by
        // the M14 test (Source/tests/MusicalAcceptanceTests.cpp).

        FMPatch bassPatch()
        {
            AnalogPatch a;                       // Moog: saw + saw + sine sub
            a.model = 1;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 72; a.osc2Detune = 46;
            a.osc3Wave = 0; a.osc3Level = 62; a.osc3Detune = 50;   // pure sub
            a.cutoff = 50; a.resonance = 30; a.filterEnvAmount = 150; a.filterKeyTrack = 28;
            a.fAttack = 0; a.fDecay = 62; a.fSustain = 12; a.fRelease = 52;
            a.aAttack = 0; a.aDecay = 66; a.aSustain = 78; a.aRelease = 52;
            a.drive = 28; a.chorus = 0; a.volume = 82;
            return analog ("Bass - Mono Ladder", a, 1, 0, 0, 8, 82);
        }

        FMPatch pianoPatch()
        {
            // Electric piano: fundamental pair + a tine partial pair (ALG_PAIRS).
            std::array<OpSpec, 6> ops {};
            ops[0] = OpSpec { 1.0, 76, ENV_PERC, 7, 3 };
            ops[1] = OpSpec { 1.0, 97, ENV_PERC, 7, 2, 1 };
            ops[2] = OpSpec { 7.0, 44, ENV_PERC, 9, 5 };           // tine
            ops[3] = OpSpec { 1.0, 84, ENV_PERC, 9, 2 };
            return cs6 ("Keys - Electric Piano", ALG_PAIRS, 0, ops, 2, 10, 22, 0, 0, 0, 18, 0, 80);
        }

        FMPatch guitarPatch()
        {
            AnalogPatch a;                       // hollow pluck: pulse body, long decay to silence
            a.model = 0;
            a.osc1Wave = 2; a.osc2Wave = 1; a.osc2Level = 70; a.osc2Detune = 58; a.pulseWidth = 30;
            a.cutoff = 82; a.resonance = 34; a.filterEnvAmount = 118; a.filterKeyTrack = 60;
            a.fAttack = 0; a.fDecay = 70; a.fSustain = 12; a.fRelease = 45;
            a.aAttack = 0; a.aDecay = 86; a.aSustain = 0; a.aRelease = 45;
            a.volume = 80;
            return analog ("Guitar - Hollow Pluck", a, 1, 0, 24, 0, 80);
        }

        FMPatch synthPatch()
        {
            AnalogPatch a;                       // Juno pulse stab with PWM movement
            a.model = 0;
            a.osc1Wave = 2; a.osc2Wave = 2; a.osc2Level = 62; a.osc2Detune = 54;
            a.pulseWidth = 40; a.pwmDepth = 55;
            a.cutoff = 80; a.resonance = 34; a.filterEnvAmount = 150; a.filterKeyTrack = 50;
            a.fAttack = 0; a.fDecay = 52; a.fSustain = 12; a.fRelease = 55;
            a.aAttack = 0; a.aDecay = 65; a.aSustain = 45; a.aRelease = 60;
            a.lfoRate = 26; a.lfoFilter = 14; a.chorus = 42; a.volume = 80;
            return analog ("Synth - Pulse Stab", a, 1, 14, 40, 0, 80);
        }

        FMPatch padsPatch()
        {
            AnalogPatch a;                       // Juno pad: slow, wide, evolving
            a.model = 0;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 84; a.osc2Detune = 60;
            a.subLevel = 26; a.pwmDepth = 22;
            a.cutoff = 80; a.resonance = 16; a.filterEnvAmount = 104; a.filterKeyTrack = 42;
            a.fAttack = 50; a.fDecay = 82; a.fSustain = 55; a.fRelease = 82;
            a.aAttack = 72; a.aDecay = 85; a.aSustain = 88; a.aRelease = 85;
            a.lfoRate = 14; a.lfoFilter = 12; a.chorus = 70; a.volume = 74;
            return analog ("Pads - Juno Cloud", a, 2, 16, 82, 0, 74);
        }

        FMPatch stringsPatch()
        {
            // FM ensemble (ALG_ADD): inharmonic, bowed, clearly not the analog pad.
            std::array<OpSpec, 6> ops {};
            ops[0] = OpSpec { 1.0, 96, ENV_SLOW, 7 };
            ops[1] = OpSpec { 2.0, 78, ENV_SLOW, 5 };
            ops[2] = OpSpec { 3.0, 62, ENV_SLOW, 9 };
            ops[3] = OpSpec { 4.0, 50, ENV_SLOW, 7 };
            ops[4] = OpSpec { 1.0, 66, ENV_SLOW, 11 };
            ops[5] = OpSpec { 2.0, 46, ENV_SLOW, 13 };
            return cs6 ("Strings - FM Ensemble", ALG_ADD, 0, ops, 2, 16, 62, 10, 20, 0, 6, 0, 76);
        }

        FMPatch leadPatch()
        {
            AnalogPatch a;                       // Moog lead: bright, vibrato, glide
            a.model = 1;
            a.osc1Wave = 1; a.osc2Wave = 1; a.osc2Level = 72; a.osc2Detune = 56;
            a.osc3Wave = 1; a.osc3Level = 54; a.osc3Detune = 44;
            a.cutoff = 96; a.resonance = 34; a.filterEnvAmount = 140; a.filterKeyTrack = 46;
            a.fAttack = 0; a.fDecay = 68; a.fSustain = 46; a.fRelease = 66;
            a.aAttack = 0; a.aDecay = 70; a.aSustain = 88; a.aRelease = 66;
            a.lfoRate = 42; a.lfoPitch = 12; a.drive = 26; a.glide = 18;
            a.chorus = 18; a.volume = 80;
            return analog ("Lead - Solo Saw", a, 1, 20, 24, 18, 80);
        }

        FMPatch rhythmPatch()
        {
            // FM drawbar organ: sustained, odd-harmonic, clearly not the EP and
            // not the slow string pad -- the comping colour.
            std::array<OpSpec, 6> ops {};
            ops[0] = OpSpec { 1.0, 96, ENV_SUSTAIN, 7 };
            ops[1] = OpSpec { 2.0, 80, ENV_SUSTAIN, 7 };
            ops[2] = OpSpec { 3.0, 66, ENV_SUSTAIN, 9 };
            ops[3] = OpSpec { 4.0, 56, ENV_SUSTAIN, 11 };
            ops[4] = OpSpec { 6.0, 40, ENV_SUSTAIN, 13 };
            ops[5] = OpSpec { 8.0, 52, ENV_SUSTAIN, 13 };
            return cs6 ("Rhythm - Drawbar Organ", ALG_ADD, 0, ops, 2, 8, 50, 0, 0, 0, 6, 0, 76);
        }
    }

    const char* genreFamilyFor (const std::string& styleId)
    {
        // vintage: jazz / soul / funk / gospel and the cinematic blaxploitation
        //          palette -- Rhodes, warm analog, clean guitar.
        if (styleId == "polished-jazzpop" || styleId == "sparse-souljazz"
            || styleId == "jazz" || styleId == "soul" || styleId == "funk"
            || styleId == "gospel" || styleId == "kin-harmony-early"
            || styleId == "street-cinema")
            return "vintage";

        // pop: bright, tight, forward.
        if (styleId == "pop")
            return "pop";

        // everything else (neosoul, r&b, the ballads) is the modern default.
        return "modern";
    }

    const char* soundSetName (const std::string& styleId)
    {
        const char* family = genreFamilyFor (styleId);

        if (std::string (family) == "vintage") return "Vintage Soul (Rhodes, warm analog, clean guitar)";
        if (std::string (family) == "pop")     return "Modern Pop (bright, tight, wide)";
        return "Neo-Soul (warm keys, sub bass, airy pads)";
    }

    fm::FMPatch rolePatch (TrackRole role, const std::string& styleId)
    {
        FMPatch p;

        switch (role)
        {
            case TrackRole::Bass:    p = bassPatch();    break;
            case TrackRole::Piano:   p = pianoPatch();   break;
            case TrackRole::Guitar:  p = guitarPatch();  break;
            case TrackRole::Synth:   p = synthPatch();   break;
            case TrackRole::Pads:    p = padsPatch();    break;
            case TrackRole::Strings: p = stringsPatch(); break;
            case TrackRole::Lead:    p = leadPatch();    break;
            case TrackRole::Rhythm:  p = rhythmPatch();  break;
            default:                 p = pianoPatch();   break;
        }

        applyFamily (p, genreFamilyFor (styleId));
        return p;
    }

    void roleSoundSet (const std::string& styleId, fm::FMPatch (&out)[kRoleCount])
    {
        for (int i = 0; i < kRoleCount; ++i)
            out[(size_t) i] = rolePatch ((TrackRole) i, styleId);
    }
}
