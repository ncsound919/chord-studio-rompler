#include "SynthBridge.h"
#include "audio/fm/AlgorithmInfo.h"
#include "audio/fm/FMPatch.h"

#include <array>
#include <string>

namespace cs::synthbridge
{
    juce::var patchToVar (const fm::FMPatch& patch)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("name", juce::String (patch.getName()));

        auto* lfo = new juce::DynamicObject();
        root->setProperty ("lfo", juce::var (lfo));

        auto* pe = new juce::DynamicObject();
        root->setProperty ("pitchEnv", juce::var (pe));

        auto* analog = new juce::DynamicObject();
        root->setProperty ("analog", juce::var (analog));

        juce::Array<juce::var> operators;
        const auto graph = fm::algorithmGraph (patch.algorithm());
        std::array<juce::DynamicObject*, fm::kNumOperators> opObjects {};

        for (int op = 0; op < fm::kNumOperators; ++op)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("index", op);
            o->setProperty ("carrier", graph.ops[(size_t) op].carrier);
            o->setProperty ("inputFrom", graph.ops[(size_t) op].inputFrom);
            o->setProperty ("feedback", graph.ops[(size_t) op].feedback);
            opObjects[(size_t) op] = o;
            operators.add (juce::var (o));
        }

        root->setProperty ("operators", juce::var (operators));

        // Fill every numeric parameter straight from the engine's own field
        // table, so this bridge can never drift from the patch layout.
        for (const auto& f : fm::FMPatch::fieldInfos())
        {
            const int* value = patch.intField (f.path);

            if (value == nullptr)
                continue;

            const juce::String path (f.path);

            if (path.startsWith ("op") && path.length() >= 5 && path[3] == '.')
            {
                const int op = path[2] - '0';

                if (op >= 0 && op < fm::kNumOperators)
                    opObjects[(size_t) op]->setProperty (path.substring (4), *value);
            }
            else if (path.startsWith ("lfo."))
                lfo->setProperty (path.substring (4), *value);
            else if (path.startsWith ("pitchEnv."))
                pe->setProperty (path.substring (9), *value);
            else if (path.startsWith ("analog."))
                analog->setProperty (path.substring (7), *value);
            else
                root->setProperty (path, *value);
        }

        return juce::var (root);
    }

    juce::var buildState (const AudioEngine& audio, int trackIndex)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            trackIndex = 0;

        auto state = patchToVar (audio.tracks[(size_t) trackIndex].synthPatch());

        if (auto* root = state.getDynamicObject())
        {
            root->setProperty ("trackIndex", trackIndex);
            root->setProperty ("hasInstrument", audio.tracks[(size_t) trackIndex].hasInstrument());
            root->setProperty ("modConfig",
                               modConfigToVar (audio.tracks[(size_t) trackIndex].synthModConfig()));
            root->setProperty ("canUndo", audio.tracks[(size_t) trackIndex].canUndoSynth());
            root->setProperty ("canRedo", audio.tracks[(size_t) trackIndex].canRedoSynth());
        }

        return state;
    }

    bool applyParam (AudioEngine& audio, int trackIndex,
                     const juce::String& path, const juce::var& value)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            return false;

        auto& track = audio.tracks[(size_t) trackIndex];
        auto patch = track.synthPatch();

        if (path == "name")
        {
            track.pushSynthUndo (patch, track.synthModConfig(), "name");
            patch.setName (value.toString().toStdString());
            track.setSynthPatch (patch);
            return true;
        }

        const auto key = path.toStdString();
        int* field = patch.intField (key);

        if (field == nullptr)
            return false;

        int lo = 0, hi = 0;

        if (! fm::FMPatch::fieldRange (key, lo, hi))
            return false;

        track.pushSynthUndo (patch, track.synthModConfig(), key);
        *field = juce::jlimit (lo, hi, static_cast<int> (value));
        track.setSynthPatch (patch);
        return true;
    }

    juce::var loadPatchFromFile (AudioEngine& audio, int trackIndex, const juce::File& file)
    {
        auto error = [file] (const juce::String& message)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("error", message + ": " + file.getFileName());
            return juce::var (o);
        };

        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            return error ("Bad track");

        const auto text = file.loadFileAsString();

        if (text.isEmpty())
            return error ("Could not read");

        fm::FMPatch patch;

        if (! fm::FMPatch::deserialize (text.toStdString(), patch))
            return error ("No CS-6 patch found in");

        auto& track = audio.tracks[(size_t) trackIndex];
        track.pushSynthUndo (track.synthPatch(), track.synthModConfig(), "load");
        track.setSynthPatch (patch);
        return buildState (audio, trackIndex);
    }

    juce::var libraryToVar (const fm::PatchLibrary& library)
    {
        auto* root = new juce::DynamicObject();

        juce::Array<juce::var> categories;

        for (const auto& c : library.categories())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", juce::String (c.name));
            o->setProperty ("count", c.count);
            categories.add (juce::var (o));
        }

        root->setProperty ("categories", juce::var (categories));

        juce::Array<juce::var> patches;
        int index = 0;

        for (const auto& p : library.patches())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("index", index++);
            o->setProperty ("name", juce::String (p.patch.getName()));
            o->setProperty ("category", juce::String (p.category));
            o->setProperty ("source", juce::String (p.source));
            o->setProperty ("engine", p.patch.engine);
            patches.add (juce::var (o));
        }

        root->setProperty ("patches", juce::var (patches));
        return juce::var (root);
    }

    juce::var loadLibraryPatch (AudioEngine& audio, const fm::PatchLibrary& library,
                                int trackIndex, int index)
    {
        auto* error = new juce::DynamicObject();

        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
        {
            error->setProperty ("error", "Bad track");
            return juce::var (error);
        }

        const auto* patch = library.at (index);

        if (patch == nullptr)
        {
            error->setProperty ("error", "Patch not found");
            return juce::var (error);
        }

        auto& track = audio.tracks[(size_t) trackIndex];
        track.pushSynthUndo (track.synthPatch(), track.synthModConfig(), "load");
        track.setSynthPatch (patch->patch);
        return buildState (audio, trackIndex);
    }

    juce::var modConfigToVar (const fm::ModConfig& c)
    {
        auto* o = new juce::DynamicObject();

        juce::Array<juce::var> macros;
        for (float m : c.macros) macros.add (m);
        o->setProperty ("macros", juce::var (macros));

        juce::Array<juce::var> lfos;
        for (const auto& l : c.lfos)
        {
            auto* x = new juce::DynamicObject();
            x->setProperty ("wave", l.wave);
            x->setProperty ("rateHz", (double) l.rateHz);
            x->setProperty ("depth", (double) l.depth);
            x->setProperty ("delay", (double) l.delay);
            x->setProperty ("fade", (double) l.fade);
            x->setProperty ("sync", l.sync);
            lfos.add (juce::var (x));
        }
        o->setProperty ("lfos", juce::var (lfos));

        juce::Array<juce::var> envs;
        for (const auto& e : c.envs)
        {
            auto* x = new juce::DynamicObject();
            x->setProperty ("attack", (double) e.attack);
            x->setProperty ("decay", (double) e.decay);
            x->setProperty ("sustain", (double) e.sustain);
            x->setProperty ("release", (double) e.release);
            envs.add (juce::var (x));
        }
        o->setProperty ("envs", juce::var (envs));

        juce::Array<juce::var> slots;
        for (int i = 0; i < c.numSlots; ++i)
        {
            const auto& s = c.slots[(size_t) i];
            auto* x = new juce::DynamicObject();
            x->setProperty ("source", s.source);
            x->setProperty ("dest", s.dest);
            x->setProperty ("amount", (double) s.amount);
            slots.add (juce::var (x));
        }
        o->setProperty ("slots", juce::var (slots));

        return juce::var (o);
    }

    bool applyModConfigVar (AudioEngine& audio, int trackIndex, const juce::var& value)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            return false;

        auto* o = value.getDynamicObject();

        if (o == nullptr)
            return false;

        fm::ModConfig c;
        c.reset();

        if (auto* arr = o->getProperty ("macros").getArray())
        {
            int i = 0;
            for (const auto& m : *arr)
                if (i < fm::kNumMacros)
                    c.macros[(size_t) i++] = (float) (double) m;
        }

        auto readPositive = [] (const juce::DynamicObject& d, const char* key, double fallback)
        {
            const auto v = d.getProperty (key);
            return v.isVoid() ? fallback : juce::jmax (0.0, (double) v);
        };

        if (auto* arr = o->getProperty ("lfos").getArray())
        {
            int i = 0;
            for (const auto& lv : *arr)
            {
                if (i >= fm::kNumModLfos) break;
                if (auto* lo = lv.getDynamicObject())
                {
                    auto& l = c.lfos[(size_t) i];
                    l.wave = (int) lo->getProperty ("wave");
                    l.rateHz = (float) readPositive (*lo, "rateHz", l.rateHz);
                    l.depth = (float) readPositive (*lo, "depth", l.depth);
                    l.delay = (float) readPositive (*lo, "delay", 0.0);
                    l.fade = (float) readPositive (*lo, "fade", 0.0);
                    l.sync = (bool) lo->getProperty ("sync");
                }
                ++i;
            }
        }

        if (auto* arr = o->getProperty ("envs").getArray())
        {
            int i = 0;
            for (const auto& ev : *arr)
            {
                if (i >= fm::kNumModEnvs) break;
                if (auto* eo = ev.getDynamicObject())
                {
                    auto& e = c.envs[(size_t) i];
                    e.attack = (float) readPositive (*eo, "attack", e.attack);
                    e.decay = (float) readPositive (*eo, "decay", e.decay);
                    e.sustain = (float) juce::jlimit (0.0, 1.0, (double) eo->getProperty ("sustain"));
                    e.release = (float) readPositive (*eo, "release", e.release);
                }
                ++i;
            }
        }

        if (auto* arr = o->getProperty ("slots").getArray())
        {
            int n = 0;
            for (const auto& sv : *arr)
            {
                if (n >= fm::kMaxModSlots) break;
                if (auto* so = sv.getDynamicObject())
                {
                    auto& s = c.slots[(size_t) n];
                    s.source = (int) so->getProperty ("source");
                    s.dest = (int) so->getProperty ("dest");
                    s.amount = (float) juce::jlimit (-1.0, 1.0, (double) so->getProperty ("amount"));
                    ++n;
                }
            }
            c.numSlots = n;
        }

        audio.tracks[(size_t) trackIndex].pushSynthUndo (
            audio.tracks[(size_t) trackIndex].synthPatch(),
            audio.tracks[(size_t) trackIndex].synthModConfig(), "mod");
        audio.tracks[(size_t) trackIndex].setSynthModConfig (c);
        return true;
    }

    bool applyModConfig (AudioEngine& audio, int trackIndex, const juce::String& serialized)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            return false;

        fm::ModConfig config;

        if (! config.deserialize (serialized.toStdString()))
            return false;

        audio.tracks[(size_t) trackIndex].pushSynthUndo (
            audio.tracks[(size_t) trackIndex].synthPatch(),
            audio.tracks[(size_t) trackIndex].synthModConfig(), "mod");
        audio.tracks[(size_t) trackIndex].setSynthModConfig (config);
        return true;
    }

    bool savePatchToFile (const AudioEngine& audio, int trackIndex, const juce::File& file)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
            return false;

        const auto text = audio.tracks[(size_t) trackIndex].synthPatch().serialize();
        return file.replaceWithText (juce::String (text));
    }

    juce::var initPatch (AudioEngine& audio, int trackIndex, int engine)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("error", "Bad track");
            return juce::var (o);
        }

        fm::FMPatch patch;

        if (engine == fm::FMPatch::kEngineAnalog)
        {
            patch.engine = fm::FMPatch::kEngineAnalog;
            patch.setName ("INIT ANALOG");
        }

        auto& track = audio.tracks[(size_t) trackIndex];
        track.pushSynthUndo (track.synthPatch(), track.synthModConfig(), "init");
        track.setSynthPatch (patch);
        return buildState (audio, trackIndex);
    }

    juce::var undoSynth (AudioEngine& audio, int trackIndex)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("error", "Bad track");
            return juce::var (o);
        }

        audio.tracks[(size_t) trackIndex].undoSynth();
        return buildState (audio, trackIndex);
    }

    juce::var redoSynth (AudioEngine& audio, int trackIndex)
    {
        if (! juce::isPositiveAndBelow (trackIndex, AudioEngine::kNumTracks))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("error", "Bad track");
            return juce::var (o);
        }

        audio.tracks[(size_t) trackIndex].redoSynth();
        return buildState (audio, trackIndex);
    }
}
