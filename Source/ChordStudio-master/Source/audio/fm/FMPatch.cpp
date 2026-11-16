#include "FMPatch.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <initializer_list>
#include <sstream>
#include <vector>

namespace cs::fm
{
    namespace
    {
        struct OpFieldDef { const char* name; int OperatorPatch::* member; int lo; int hi; };

        const OpFieldDef kOpFields[] = {
            { "rate1",       &OperatorPatch::rate1,       0, 99 },
            { "rate2",       &OperatorPatch::rate2,       0, 99 },
            { "rate3",       &OperatorPatch::rate3,       0, 99 },
            { "rate4",       &OperatorPatch::rate4,       0, 99 },
            { "level1",      &OperatorPatch::level1,      0, 99 },
            { "level2",      &OperatorPatch::level2,      0, 99 },
            { "level3",      &OperatorPatch::level3,      0, 99 },
            { "level4",      &OperatorPatch::level4,      0, 99 },
            { "breakPoint",  &OperatorPatch::breakPoint,  0, 99 },
            { "leftDepth",   &OperatorPatch::leftDepth,   0, 99 },
            { "rightDepth",  &OperatorPatch::rightDepth,  0, 99 },
            { "leftCurve",   &OperatorPatch::leftCurve,   0, 3  },
            { "rightCurve",  &OperatorPatch::rightCurve,  0, 3  },
            { "rateScale",   &OperatorPatch::rateScale,   0, 7  },
            { "ampModSens",  &OperatorPatch::ampModSens,  0, 3  },
            { "keyVelSens",  &OperatorPatch::keyVelSens,  0, 7  },
            { "outputLevel", &OperatorPatch::outputLevel, 0, 99 },
            { "oscMode",     &OperatorPatch::oscMode,     0, 1  },
            { "coarse",      &OperatorPatch::coarse,      0, 31 },
            { "fine",        &OperatorPatch::fine,        0, 99 },
            { "detune",      &OperatorPatch::detune,      0, 14 },
            { "wave",        &OperatorPatch::wave,        0, 3  },
        };

        struct GlobalFieldDef { const char* name; int FMPatch::* member; int lo; int hi; };

        const GlobalFieldDef kGlobalFields[] = {
            { "algorithm",     &FMPatch::algorithmIndex, 0, kNumAlgorithms - 1 },
            { "feedback",      &FMPatch::feedback,       0, 7  },
            { "oscKeySync",    &FMPatch::oscKeySync,     0, 1  },
            { "transpose",     &FMPatch::transpose,      0, 48 },
            { "pitchModSens",  &FMPatch::pitchModSens,   0, 7  },
            { "lfo.speed",     &FMPatch::lfoSpeed,       0, 99 },
            { "lfo.delay",     &FMPatch::lfoDelay,       0, 99 },
            { "lfo.pitchDepth", &FMPatch::lfoPitchDepth, 0, 99 },
            { "lfo.ampDepth",  &FMPatch::lfoAmpDepth,    0, 99 },
            { "lfo.sync",      &FMPatch::lfoSync,        0, 1  },
            { "lfo.wave",      &FMPatch::lfoWave,        0, 5  },
            { "volume",        &FMPatch::volume,         0, 99 },
            { "unison",        &FMPatch::unison,         1, 4  },
            { "unisonDetune",  &FMPatch::unisonDetune,   0, 99 },
            { "spread",        &FMPatch::spread,         0, 99 },
            { "glide",         &FMPatch::glide,          0, 99 },
        };

        struct AnalogFieldDef { const char* name; int AnalogPatch::* member; int lo; int hi; };

        const AnalogFieldDef kAnalogFields[] = {
            { "model",           &AnalogPatch::model,           0, 1   },
            { "osc1Wave",        &AnalogPatch::osc1Wave,        0, 4   },
            { "osc2Wave",        &AnalogPatch::osc2Wave,        0, 4   },
            { "osc3Wave",        &AnalogPatch::osc3Wave,        0, 4   },
            { "osc1Level",       &AnalogPatch::osc1Level,       0, 99  },
            { "osc2Level",       &AnalogPatch::osc2Level,       0, 99  },
            { "osc3Level",       &AnalogPatch::osc3Level,       0, 99  },
            { "osc2Detune",      &AnalogPatch::osc2Detune,      0, 100 },
            { "osc3Detune",      &AnalogPatch::osc3Detune,      0, 100 },
            { "pulseWidth",      &AnalogPatch::pulseWidth,      0, 99  },
            { "pwmDepth",        &AnalogPatch::pwmDepth,        0, 99  },
            { "subLevel",        &AnalogPatch::subLevel,        0, 99  },
            { "noiseLevel",      &AnalogPatch::noiseLevel,      0, 99  },
            { "cutoff",          &AnalogPatch::cutoff,          0, 127 },
            { "resonance",       &AnalogPatch::resonance,       0, 127 },
            { "filterEnvAmount", &AnalogPatch::filterEnvAmount, 0, 199 },
            { "filterKeyTrack",  &AnalogPatch::filterKeyTrack,  0, 99  },
            { "fAttack",         &AnalogPatch::fAttack,         0, 99  },
            { "fDecay",          &AnalogPatch::fDecay,          0, 99  },
            { "fSustain",        &AnalogPatch::fSustain,        0, 99  },
            { "fRelease",        &AnalogPatch::fRelease,        0, 99  },
            { "aAttack",         &AnalogPatch::aAttack,         0, 99  },
            { "aDecay",          &AnalogPatch::aDecay,          0, 99  },
            { "aSustain",        &AnalogPatch::aSustain,        0, 99  },
            { "aRelease",        &AnalogPatch::aRelease,        0, 99  },
            { "lfoRate",         &AnalogPatch::lfoRate,         0, 99  },
            { "lfoWave",         &AnalogPatch::lfoWave,         0, 3   },
            { "lfoPitch",        &AnalogPatch::lfoPitch,        0, 99  },
            { "lfoFilter",       &AnalogPatch::lfoFilter,       0, 99  },
            { "lfoAmp",          &AnalogPatch::lfoAmp,          0, 99  },
            { "drive",           &AnalogPatch::drive,           0, 99  },
            { "chorus",          &AnalogPatch::chorus,          0, 99  },
            { "glide",           &AnalogPatch::glide,           0, 99  },
            { "volume",          &AnalogPatch::volume,          0, 99  },
        };

        // Parses "opN.<field>" / "pitchEnv.<field>" and returns the member.
        int* resolveOpField (FMPatch& patch, const std::string& path, bool& known, int& lo, int& hi)
        {
            if (path.rfind ("op", 0) == 0 && path.size() >= 5 && path[3] == '.')
            {
                const int op = path[2] - '0';

                if (op < 0 || op >= kNumOperators)
                    return nullptr;

                const std::string key = path.substr (4);

                for (const auto& f : kOpFields)
                    if (key == f.name)
                    {
                        known = true; lo = f.lo; hi = f.hi;
                        return &(patch.op[(size_t) op].*(f.member));
                    }

                return nullptr;
            }

            if (path.rfind ("pitchEnv.", 0) == 0)
            {
                const std::string key = path.substr (9);

                for (int i = 0; i < 4; ++i)
                {
                    if (key == "rate" + std::to_string (i + 1))
                    {
                        known = true; lo = 0; hi = 99;
                        return &patch.pitchRate[(size_t) i];
                    }

                    if (key == "level" + std::to_string (i + 1))
                    {
                        known = true; lo = 0; hi = 99;
                        return &patch.pitchLevel[(size_t) i];
                    }
                }

                return nullptr;
            }

            return nullptr;
        }

        std::string sanitizeName (const std::string& raw)
        {
            std::string out;

            for (char c : raw)
            {
                const unsigned char u = static_cast<unsigned char> (c);

                // Drop control chars and characters that are unsafe in a
                // filename (the patch name also seeds the saved file name).
                if (u < 32 || c == '|' || c == '\\' || c == '/' || c == ':'
                    || c == '*' || c == '?' || c == '"' || c == '<' || c == '>')
                    continue;

                out.push_back (c);

                if (out.size() >= 10)
                    break;
            }

            while (! out.empty() && out.back() == ' ')
                out.pop_back();

            return out.empty() ? std::string ("UNTITLED") : out;
        }
    }

    FMPatch::FMPatch()
    {
        // Single sine carrier; every other operator silent.
        op[0].outputLevel = 99;

        for (int i = 1; i < kNumOperators; ++i)
            op[(size_t) i].outputLevel = 0;

        algorithmIndex = kNumAlgorithms - 1; // six parallel carriers
        name = "INIT VOICE";
    }

    FMPatch FMPatch::initPatch()
    {
        return FMPatch();
    }

    void FMPatch::setName (const std::string& newName)
    {
        name = sanitizeName (newName);
    }

    int* FMPatch::intField (const std::string& path)
    {
        bool known = false;
        int lo = 0, hi = 0;

        if (int* p = resolveOpField (*this, path, known, lo, hi))
            return p;

        if (path == "engine")
            return &engine;

        if (path.rfind ("analog.", 0) == 0)
        {
            const std::string key = path.substr (7);

            for (const auto& f : kAnalogFields)
                if (key == f.name)
                    return &(analog.*(f.member));

            return nullptr;
        }

        for (const auto& f : kGlobalFields)
            if (path == f.name)
                return &(this->*(f.member));

        return nullptr;
    }

    const int* FMPatch::intField (const std::string& path) const
    {
        return const_cast<FMPatch*> (this)->intField (path);
    }

    bool FMPatch::fieldRange (const std::string& path, int& lo, int& hi)
    {
        if (path.rfind ("op", 0) == 0 && path.size() >= 5 && path[3] == '.')
        {
            const int op = path[2] - '0';

            if (op < 0 || op >= kNumOperators)
                return false;

            const std::string key = path.substr (4);

            for (const auto& f : kOpFields)
                if (key == f.name)
                {
                    lo = f.lo; hi = f.hi;
                    return true;
                }

            return false;
        }

        if (path.rfind ("pitchEnv.", 0) == 0)
        {
            const std::string key = path.substr (9);

            for (int i = 0; i < 4; ++i)
                if (key == "rate" + std::to_string (i + 1) || key == "level" + std::to_string (i + 1))
                {
                    lo = 0; hi = 99;
                    return true;
                }

            return false;
        }

        for (const auto& f : kGlobalFields)
            if (path == f.name)
            {
                lo = f.lo; hi = f.hi;
                return true;
            }

        if (path == "engine")
        {
            lo = FMPatch::kEngineCS6; hi = FMPatch::kEngineAnalog;
            return true;
        }

        if (path.rfind ("analog.", 0) == 0)
        {
            const std::string key = path.substr (7);

            for (const auto& f : kAnalogFields)
                if (key == f.name)
                {
                    lo = f.lo; hi = f.hi;
                    return true;
                }

            return false;
        }

        return false;
    }

    const std::vector<FMPatch::FieldInfo>& FMPatch::fieldInfos()
    {
        static const std::vector<FieldInfo> infos = []
        {
            std::vector<FieldInfo> out;

            for (int op = 0; op < kNumOperators; ++op)
                for (const auto& f : kOpFields)
                    out.push_back ({ "op" + std::to_string (op) + "." + f.name, f.lo, f.hi });

            for (int i = 0; i < 4; ++i)
            {
                out.push_back ({ "pitchEnv.rate" + std::to_string (i + 1), 0, 99 });
                out.push_back ({ "pitchEnv.level" + std::to_string (i + 1), 0, 99 });
            }

            for (const auto& f : kGlobalFields)
                out.push_back ({ f.name, f.lo, f.hi });

            out.push_back ({ "engine", kEngineCS6, kEngineAnalog });

            for (const auto& f : kAnalogFields)
                out.push_back ({ std::string ("analog.") + f.name, f.lo, f.hi });

            return out;
        }();

        return infos;
    }

    std::string FMPatch::serialize() const
    {
        std::ostringstream o;
        o << "v2";

        for (int i = 0; i < kNumOperators; ++i)
        {
            const auto& t = op[(size_t) i];
            o << ' ' << t.rate1 << ' ' << t.rate2 << ' ' << t.rate3 << ' ' << t.rate4
              << ' ' << t.level1 << ' ' << t.level2 << ' ' << t.level3 << ' ' << t.level4
              << ' ' << t.breakPoint << ' ' << t.leftDepth << ' ' << t.rightDepth
              << ' ' << t.leftCurve << ' ' << t.rightCurve
              << ' ' << t.rateScale << ' ' << t.ampModSens << ' ' << t.keyVelSens
              << ' ' << t.outputLevel << ' ' << t.oscMode
              << ' ' << t.coarse << ' ' << t.fine << ' ' << t.detune << ' ' << t.wave;
        }

        o << ' ' << algorithmIndex << ' ' << feedback << ' ' << oscKeySync << ' ' << transpose
          << ' ' << pitchModSens << ' ' << lfoSpeed << ' ' << lfoDelay << ' ' << lfoPitchDepth
          << ' ' << lfoAmpDepth << ' ' << lfoSync << ' ' << lfoWave;

        for (int i = 0; i < 4; ++i) o << ' ' << pitchRate[(size_t) i];
        for (int i = 0; i < 4; ++i) o << ' ' << pitchLevel[(size_t) i];

        o << ' ' << engine;

        for (const auto& f : kAnalogFields)
            o << ' ' << analog.*(f.member);

        // Voice block, appended after the analog fields. Older readers stop
        // before it; older files simply lack it and keep the defaults.
        o << ' ' << volume << ' ' << unison << ' ' << unisonDetune << ' ' << spread << ' ' << glide;

        o << " |" << name;
        return o.str();
    }

    bool FMPatch::deserialize (const std::string& text, FMPatch& out)
    {
        const auto bar = text.find (" |");

        if (bar == std::string::npos)
            return false;

        std::istringstream in (text.substr (0, bar));
        std::string tag;

        if (! (in >> tag) || tag != "v2")
            return false;

        FMPatch parsed;

        auto readInt = [&in] (int& v) { return static_cast<bool> (in >> v); };

        for (int i = 0; i < kNumOperators; ++i)
        {
            auto& t = parsed.op[(size_t) i];
            if (! (readInt (t.rate1) && readInt (t.rate2) && readInt (t.rate3) && readInt (t.rate4)
                   && readInt (t.level1) && readInt (t.level2) && readInt (t.level3) && readInt (t.level4)
                   && readInt (t.breakPoint) && readInt (t.leftDepth) && readInt (t.rightDepth)
                   && readInt (t.leftCurve) && readInt (t.rightCurve)
                   && readInt (t.rateScale) && readInt (t.ampModSens) && readInt (t.keyVelSens)
                   && readInt (t.outputLevel) && readInt (t.oscMode)
                   && readInt (t.coarse) && readInt (t.fine) && readInt (t.detune) && readInt (t.wave)))
                return false;
        }

        if (! (readInt (parsed.algorithmIndex) && readInt (parsed.feedback) && readInt (parsed.oscKeySync)
               && readInt (parsed.transpose) && readInt (parsed.pitchModSens) && readInt (parsed.lfoSpeed)
               && readInt (parsed.lfoDelay) && readInt (parsed.lfoPitchDepth) && readInt (parsed.lfoAmpDepth)
               && readInt (parsed.lfoSync) && readInt (parsed.lfoWave)))
            return false;

        for (int i = 0; i < 4; ++i) if (! readInt (parsed.pitchRate[(size_t) i])) return false;
        for (int i = 0; i < 4; ++i) if (! readInt (parsed.pitchLevel[(size_t) i])) return false;

        if (! readInt (parsed.engine))
            return false;

        for (const auto& f : kAnalogFields)
            if (! readInt (parsed.analog.*(f.member)))
                return false;

        // Optional voice block (absent in patches saved before it existed).
        // A failed extraction writes 0, so read into a temporary.
        for (int* field : { &parsed.volume, &parsed.unison, &parsed.unisonDetune, &parsed.spread, &parsed.glide })
        {
            int v = 0;

            if (! (in >> v))
                break;

            *field = v;
        }

        parsed.algorithmIndex = std::clamp (parsed.algorithmIndex, 0, kNumAlgorithms - 1);

        std::string parsedName = text.substr (bar + 2);

        while (! parsedName.empty()
               && (parsedName.back() == '\n' || parsedName.back() == '\r' || parsedName.back() == ' '))
            parsedName.pop_back();

        parsed.name = parsedName;
        parsed.sanitize();

        out = parsed;
        return true;
    }

    void FMPatch::sanitize()
    {
        for (int opIndex = 0; opIndex < kNumOperators; ++opIndex)
            for (const auto& f : kOpFields)
                op[(size_t) opIndex].*(f.member) = std::clamp (op[(size_t) opIndex].*(f.member), f.lo, f.hi);

        for (const auto& f : kGlobalFields)
            this->*(f.member) = std::clamp (this->*(f.member), f.lo, f.hi);

        for (auto& v : pitchRate) v = std::clamp (v, 0, 99);
        for (auto& v : pitchLevel) v = std::clamp (v, 0, 99);

        engine = std::clamp (engine, kEngineCS6, kEngineAnalog);

        for (const auto& f : kAnalogFields)
            analog.*(f.member) = std::clamp (analog.*(f.member), f.lo, f.hi);
    }

    bool operatorIsCarrier (const FMPatch& patch, int op)
    {
        return algorithmOpIsCarrier (patch.algorithm(), op);
    }
}
