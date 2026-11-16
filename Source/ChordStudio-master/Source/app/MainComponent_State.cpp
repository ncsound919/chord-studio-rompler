// MainComponent: state serialisation for the UI. The local LLM lives in
// LlmController (app/LlmController.h); only its status snapshot is folded
// into buildState() here.
#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include "chords/Scale.h"
#include "audio/SampleEdit.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "chords/Randomizer.h"
#include "music/Melody.h"
#include "music/MidiWriter.h"
#include "ui/SynthBridge.h"

#include <ChordStudioWeb.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

using namespace csapp;

juce::var MainComponent::buildState() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("options", buildCatalog());

    auto* s = new juce::DynamicObject();
    s->setProperty ("keyPc", comp.settings().keyPc);
    s->setProperty ("scale", juce::String (comp.settings().scale));
    s->setProperty ("styleId", juce::String (comp.settings().styleId));
    s->setProperty ("writerId", juce::String (comp.settings().writerId));
    s->setProperty ("archetypeId", juce::String (comp.settings().archetypeId));
    s->setProperty ("keysPersonaId", juce::String (comp.settings().keysPersonaId));
    s->setProperty ("bassPersonaId", juce::String (comp.settings().bassPersonaId));
    s->setProperty ("guitarPersonaId", juce::String (comp.settings().guitarPersonaId));

    {
        juce::Array<juce::var> exclusions;

        for (const auto& p : comp.settings().excludePatterns)
            exclusions.add (juce::String (p));

        s->setProperty ("excludePatterns", exclusions);
    }
    s->setProperty ("complexity", comp.settings().complexity);
    s->setProperty ("reharm", comp.settings().reharmStrategy);
    s->setProperty ("sections", comp.settings().sections);
    s->setProperty ("barsPerSection", comp.settings().barsPerSection);
    s->setProperty ("tempo", comp.settings().tempo);

    auto weightsToVar = [] (const std::vector<std::pair<std::string, double>>& weights)
    {
        auto* map = new juce::DynamicObject();

        for (const auto& w : weights)
            map->setProperty (juce::Identifier (juce::String (w.first)), w.second);

        return juce::var (map);
    };

    s->setProperty ("styleWeights", weightsToVar (comp.settings().styleBlend));
    s->setProperty ("writerWeights", weightsToVar (comp.settings().writerBlend));
    s->setProperty ("voicingWeights", weightsToVar (comp.settings().voicingBlend));

    {
        auto* g = new juce::DynamicObject();
        g->setProperty ("density", (double) comp.groove().density);
        g->setProperty ("sustain", (double) comp.groove().sustain);
        g->setProperty ("strum", (double) comp.groove().strum);
        g->setProperty ("swing", (double) comp.groove().swing);
        g->setProperty ("humanize", (double) comp.groove().humanize);
        s->setProperty ("groove", juce::var (g));
    }

    o->setProperty ("settings", juce::var (s));

    o->setProperty ("composition", comp.buildComposition());
    o->setProperty ("sequence", comp.buildSequenceSummary());
    o->setProperty ("critique", comp.buildCritique());
    o->setProperty ("tracks", buildTracks());
    o->setProperty ("selectedTrack", hw.selectedTrack());
    o->setProperty ("knobBank", hw.knobBank());
    o->setProperty ("llm", llm.buildStatus());
    o->setProperty ("drums", drums.state());

    {
        auto* t = new juce::DynamicObject();
        const auto pos = audio.transportPosition();
        t->setProperty ("playing", pos.playing);
        t->setProperty ("looping", pos.looping);
        t->setProperty ("songEnded", pos.songEnded);
        t->setProperty ("recording", audio.transportRecording());
        t->setProperty ("ppq", pos.ppqPosition);
        t->setProperty ("bpm", pos.bpm);
        t->setProperty ("barCount", pos.barCount);
        t->setProperty ("timeSigNumerator", pos.timeSigNumerator);
        t->setProperty ("timeSigDenominator", pos.timeSigDenominator);
        t->setProperty ("loopStartBeats", pos.loopStartBeats);
        t->setProperty ("loopEndBeats", pos.loopEndBeats);
        t->setProperty ("metronome", audio.metronomeEnabled());
        t->setProperty ("metronomeRate", audio.metronomeRate());
        t->setProperty ("metronomeGain", (double) audio.metronomeGainValue());
        t->setProperty ("countInBars", audio.countInBarsValue());
        t->setProperty ("countInRunning", audio.countInRunning());
        t->setProperty ("punch", audio.punchEnabled());
        t->setProperty ("punchIn", audio.punchIn());
        t->setProperty ("punchOut", audio.punchOut());
        o->setProperty ("transport", juce::var (t));
    }
    o->setProperty ("padPerform", progressionLib.isPadPerformEnabled());
    o->setProperty ("padPerformMode", progressionLib.padPerformModeIndex());
    o->setProperty ("padPerformChordType", progressionLib.padPerformChordTypeIndex());
    o->setProperty ("padPerformOctave", progressionLib.padPerformOctaveShift());
    o->setProperty ("padPerformScale", juce::String (progressionLib.padPerformSettings().scaleId));
    o->setProperty ("padPerformBaseNotePc", progressionLib.padPerformSettings().baseNotePc);
    o->setProperty ("padPerformChromaticChord",
                    juce::String (cs::padChordQualityName (progressionLib.padPerformSettings().chromaticChord)));
    o->setProperty ("padPerformConstrainToScale", progressionLib.padPerformSettings().constrainToScale);
    o->setProperty ("padPerformBankBehaviour", progressionLib.padPerformSettings().bankBehaviour);
    o->setProperty ("padPerformVelocity", progressionLib.padPerformSettings().velocity);
    o->setProperty ("padPerformProgressionName",
                    juce::String (progressionLib.padPerformSettings().progressionName));
    o->setProperty ("progressionIndex", progressionLib.currentProgressionIndex());
    o->setProperty ("progressions", progressionLib.progressionsState());

    {
        juce::Array<juce::var> folderPaths;

        for (int f = 0; f < progressionLib.samples().numFolders(); ++f)
            folderPaths.add (progressionLib.samples().folderPath (f));

        o->setProperty ("sampleFolders", folderPaths);
    }
    // Part of the state payload, not only the exportBusy event: that event
    // goes out with emitEventIfBrowserIsVisible, so a bounce that starts and
    // finishes while the UI is hidden would leave it stuck showing "Exporting".
    o->setProperty ("exporting", projectIo.exportBusy());
    o->setProperty ("projectDirty", projectIo.isDirty());
    o->setProperty ("masterLevel", (double) audio.masterGain.load());
    o->setProperty ("recoveryAvailable", projectIo.recoveryAvailable());
    // Same reasoning for the plugin scan: the progress event is dropped while
    // the UI is hidden and the host-unavailable path emits nothing at all, so
    // the authoritative latch rides in every payload.
    o->setProperty ("pluginScanning",
                    audio.plugins() != nullptr && audio.plugins()->isScanning());
    // Audio device + first-run, so the UI can say "no output device" and show
    // the guided setup once. Device state is not otherwise in the payload.
    {
        if (auto* device = audio.deviceManager.getCurrentAudioDevice())
        {
            o->setProperty ("audioDevice", device->getName());
            o->setProperty ("audioSampleRate", device->getCurrentSampleRate());
            o->setProperty ("audioDeviceReady", true);
        }
        else
        {
            o->setProperty ("audioDevice", juce::String());
            o->setProperty ("audioSampleRate", 0.0);
            o->setProperty ("audioDeviceReady", false);
        }
    }
    o->setProperty ("firstRun", firstRun.load());

    o->setProperty ("padMode", hw.padMode());
    o->setProperty ("noteRepeat", hw.noteRepeat());
    o->setProperty ("fullLevel", hw.fullLevel());
    o->setProperty ("sixteenLevel", hw.sixteenLevel());
    o->setProperty ("noteRepeatDivision", hw.noteRepeatDivision());
    o->setProperty ("sixteenLevelsMode", hw.sixteenLevelsMode());
    o->setProperty ("selectedDrumPad", hw.selectedDrumPad());

    {
        auto* g = new juce::DynamicObject();
        auto gp = audio.globalPitchStack();
        g->setProperty ("transpose", gp.transpose);
        g->setProperty ("pitchCents", (double) gp.pitchCents);
        g->setProperty ("tuningHz", (double) gp.tuningHz);
        o->setProperty ("globalPitch", juce::var (g));
    }

    return juce::var (o);
}

juce::var MainComponent::buildCatalog() const
{
    auto* o = new juce::DynamicObject();

    juce::Array<juce::var> keys;

    for (int i = 0; i < 12; ++i)
        keys.add (juce::String (cs::pitchClassName (i)));

    o->setProperty ("keys", keys);

    auto toItems = [] (const auto& defs)
    {
        juce::Array<juce::var> arr;

        for (const auto& d : defs)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("id", juce::String (d.id));
            item->setProperty ("name", juce::String (d.name));
            arr.add (juce::var (item));
        }

        return arr;
    };

    o->setProperty ("scales", toItems (cs::scaleLibrary()));
    o->setProperty ("styles", toItems (cs::styleProfiles()));
    o->setProperty ("writers", toItems (cs::writerProfiles()));

    {
        juce::Array<juce::var> archItems;

        for (const auto& a : cs::archetypeLibrary())
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("id", juce::String (a.id));
            item->setProperty ("name", juce::String (a.name));

            juce::String loop;

            for (const auto& r : a.romans)
            {
                if (! loop.isEmpty())
                    loop += " \u00b7 ";
                loop += juce::String (r);
            }

            item->setProperty ("loop", loop);
            archItems.add (juce::var (item));
        }

        o->setProperty ("archetypes", archItems);
    }

    auto toPersonas = [] (const char* instrument)
    {
        juce::Array<juce::var> arr;

        for (const auto& p : cs::personaLibrary())
        {
            if (p.instrument != instrument)
                continue;

            auto* item = new juce::DynamicObject();
            item->setProperty ("id", juce::String (p.id));
            item->setProperty ("name", juce::String (p.name));

            juce::String effect = juce::String (cs::voicingStyleId (p.voicing));

            if (juce::String (instrument) == "bass")
                effect += juce::String (" \u00b7 ")
                          + juce::String (p.motion.empty() ? "pocket" : p.motion) + " bass";

            if (p.density == "sparse" || p.density == "dense")
                effect += juce::String (" \u00b7 ") + juce::String (p.density) + " voicing";

            if (p.swing > 0.0)
                effect += juce::String (" \u00b7 swing ") + juce::String::formatted ("%.2f", p.swing);

            if (! p.feel.empty())
                effect += juce::String (" \u00b7 ") + juce::String (p.feel);

            item->setProperty ("effect", effect);
            arr.add (juce::var (item));
        }

        return arr;
    };

    o->setProperty ("keysPersonas", toPersonas ("keys"));
    o->setProperty ("bassPersonas", toPersonas ("bass"));
    o->setProperty ("guitarPersonas", toPersonas ("guitar"));

    {
        // Devices a user can exclude, mirroring Suno/Udio "exclude style" tags.
        // The id is the roman substring the engine filters on.
        const std::pair<const char*, const char*> devices[] = {
            { "sub(", "Tritone subs" },
            { "V7/", "Secondary dominants" },
            { "V13/", "Extended sec. dominants" },
            { "7b9", "Altered dominants (b9)" },
            { "7#9", "Altered dominants (#9)" },
            { "bII", "Neapolitan (bII)" },
            { "bVII", "Flat-seven degree" },
            { "bVI", "Flat-six degree" },
            { "iv", "Minor subdominant" },
            { "dim", "Diminished" },
            { "maj7", "Major sevenths" },
        };

        juce::Array<juce::var> excludeOptions;

        for (const auto& d : devices)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("id", juce::String (d.first));
            item->setProperty ("name", juce::String (d.second));
            excludeOptions.add (juce::var (item));
        }

        o->setProperty ("excludeOptions", excludeOptions);
    }

    {
        juce::Array<juce::var> voicingStyles;
        const std::pair<cs::VoicingStyle, const char*> styles[] = {
            { cs::VoicingStyle::Close, "Close" },
            { cs::VoicingStyle::Drop2, "Drop 2" },
            { cs::VoicingStyle::Drop3, "Drop 3" },
            { cs::VoicingStyle::Rootless, "Rootless" },
            { cs::VoicingStyle::Spread, "Spread" },
        };

        for (const auto& entry : styles)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("id", juce::String (cs::voicingStyleId (entry.first)));
            item->setProperty ("name", juce::String (entry.second));
            voicingStyles.add (juce::var (item));
        }

        o->setProperty ("voicingStyles", voicingStyles);
    }

    juce::Array<juce::var> complexities;
    const char* labels[] = { "1 Triads", "2 Sevenths", "3 Extensions" };

    for (int i = 0; i < 3; ++i)
    {
        auto* c = new juce::DynamicObject();
        c->setProperty ("value", i + 1);
        c->setProperty ("label", labels[i]);
        complexities.add (juce::var (c));
    }

    o->setProperty ("complexities", complexities);

    juce::Array<juce::var> reharm;

    for (const auto& r : reharmOptions())
    {
        auto* c = new juce::DynamicObject();
        c->setProperty ("value", r.first);
        c->setProperty ("label", r.second);
        reharm.add (juce::var (c));
    }

    o->setProperty ("reharm", reharm);
    o->setProperty ("roles", comp.buildRoleControls());
    o->setProperty ("numTracks", cs::AudioEngine::kNumTracks);

    return juce::var (o);
}

juce::var MainComponent::buildTracks() const
{
    juce::Array<juce::var> arr;

    for (int i = 0; i < cs::AudioEngine::kNumTracks; ++i)
    {
        const auto plugin = audio.tracks[(size_t) i].pluginName();
        // Only the first kRoleCount channels map to arrangement roles; the rest
        // are extra instrument/multi-out channels with no role comp.settings().
        const bool hasRole = i < cs::kRoleCount;
        const auto role = hasRole ? (cs::TrackRole) i : cs::TrackRole::Bass;

        auto* t = new juce::DynamicObject();
        t->setProperty ("index", i);
        t->setProperty ("label", juce::String (i + 1));
        t->setProperty ("role", hasRole ? juce::String (cs::roleId (role)) : juce::String());
        t->setProperty ("roleName",
                        hasRole ? juce::String (cs::roleName (role))
                                : ("Channel " + juce::String (i + 1)));
        t->setProperty ("blurb",
                        hasRole ? juce::String (cs::roleBlurb (role))
                                : juce::String ("Multi-out / extra channel"));
        t->setProperty ("enabled", hasRole ? comp.arrangement().roles[(size_t) i].enabled : true);
        t->setProperty ("hasRole", hasRole);
        t->setProperty ("plugin", plugin);
        t->setProperty ("loaded", plugin.isNotEmpty());
        t->setProperty ("gain", (double) audio.tracks[(size_t) i].gain.load());
        t->setProperty ("pan", (double) audio.tracks[(size_t) i].pan.load());
        t->setProperty ("mute", audio.tracks[(size_t) i].mute.load());
        t->setProperty ("solo", audio.tracks[(size_t) i].solo.load());
        auto tp = audio.tracks[(size_t) i].trackPitchStack();
        t->setProperty ("transpose", tp.transpose);
        t->setProperty ("pitchCents", (double) tp.pitchCents);
        t->setProperty ("tuningHz", (double) tp.tuningHz);

        {
            const auto d = audio.tracks[(size_t) i].duckSettings();
            auto* dd = new juce::DynamicObject();
            dd->setProperty ("keyDrumChannel", d.keyChannel);
            dd->setProperty ("keyTrack", d.keyTrack);
            dd->setProperty ("depthDb", (double) d.depthDb);
            dd->setProperty ("thresholdDb", (double) d.thresholdDb);
            dd->setProperty ("attackMs", (double) d.attackMs);
            dd->setProperty ("releaseMs", (double) d.releaseMs);
            t->setProperty ("duck", juce::var (dd));
        }

        if (auto* inst = audio.tracks[(size_t) i].instrumentSlot())
        {
            auto* d = new juce::DynamicObject();
            d->setProperty ("name", inst->name());
            d->setProperty ("bypass", inst->isBypassed());
            auto ip = inst->pitchStack();
            d->setProperty ("transpose", ip.transpose);
            d->setProperty ("pitchCents", (double) ip.pitchCents);
            d->setProperty ("tuningHz", (double) ip.tuningHz);
            t->setProperty ("instrument", juce::var (d));
        }
        else
        {
            t->setProperty ("instrument", juce::var());
        }

        juce::Array<juce::var> insertsVar;

        for (int s = 0; s < audio.tracks[(size_t) i].numInserts(); ++s)
        {
            if (auto* ins = audio.tracks[(size_t) i].insertSlot (s))
            {
                auto* d = new juce::DynamicObject();
                d->setProperty ("name", ins->name());
                d->setProperty ("bypass", ins->isBypassed());
                insertsVar.add (juce::var (d));
            }
        }

        t->setProperty ("inserts", juce::var (insertsVar));
        arr.add (juce::var (t));
    }

    return juce::var (arr);
}

