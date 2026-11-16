// Contract tests (Phase 4): things the UI and the host rely on that no DSP test
// covers.
//   - Every factory preset names only real parameters, and loading it gives
//     exactly the listed values (unlisted ones back at their defaults).
//   - Saving and restoring the plugin state reproduces every parameter.
//   - fx::Curve and the panel's TypeScript curve model (console-ui/src/curve.ts)
//     agree: curve-vectors.json holds C++ values that both suites check.
//     Regenerate after changing Curve.cpp: CURVE_VECTORS_WRITE=1 OverlayFxContractTests
//   - The Master panel's EQ curve maths (console-ui/src/eqMath.ts) and the
//     native EQ band agree: eq-vectors.json, same regenerate switch.
// Reverb is not included (no factory presets; covered by reverb_ir_tests).
#include <juce_audio_processors/juce_audio_processors.h>

#include "../../plugins/overlay_delay/Source/PluginProcessor.h"
#include "../../plugins/overlay_lo-fi/Source/PluginProcessor.h"
#include "../../plugins/overlay_lo-fi/Source/Presets.h"
#include "../../plugins/overlay_channel_strip/Source/PluginProcessor.h"
#include "../../plugins/overlay_channel_strip/Source/Presets.h"
#include "../../plugins/overlay_master/Source/PluginProcessor.h"
#include "../../plugins/overlay_master/Source/Presets.h"
#include "../../plugins/overlay_modulator/Source/PluginProcessor.h"
#include "../../plugins/overlay_modulator/Source/Presets.h"
#include "../../plugins/overlay_modulator/Source/ShaperEngine.h"
#include "fx/Curve.h"
#include "fx/DynamicEq.h"
#include "../../plugins/overlay_master/Source/MasterDsp.h"

#include <cstdio>
#include <functional>

juce::AudioProcessorEditor* overlay::delay::DelayProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::retrocolor::RetroColorProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::channelstrip::ChannelStripProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::master::MasterProcessor::createEditor() { return nullptr; }
juce::AudioProcessorEditor* overlay::modulator::ModulatorProcessor::createEditor() { return nullptr; }

namespace
{
    int checks = 0, failures = 0;

    void check (bool ok, const juce::String& what)
    {
        ++checks;
        if (! ok) ++failures;
        std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    }

    // Pushes every parameter away from its default so "reset to default" and
    // "restored from state" are actually exercised.
    void scramble (juce::AudioProcessor& p, uint32_t seed)
    {
        for (auto* prm : p.getParameters())
        {
            seed = seed * 1664525u + 1013904223u;
            const float r = (float) (seed >> 8) / 16777216.0f;
            prm->setValueNotifyingHost (std::fmod (prm->getDefaultValue() + 0.25f + 0.5f * r, 1.0f));
        }
    }

    juce::String paramId (juce::AudioProcessorParameter* p)
    {
        if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*> (p)) return w->paramID;
        return {};
    }

    template <class Proc, class PresetT>
    void presetContract (const char* name, const PresetT* presets, int numPresets, bool expectUnlistedDefaults)
    {
        std::printf ("%s: %d factory presets\n", name, numPresets);
        for (int i = 0; i < numPresets; ++i)
        {
            Proc p;
            scramble (p, 7u + (uint32_t) i);
            p.setCurrentProgram (i);

            int unknown = 0, wrong = 0, notDefault = 0;
            juce::StringArray listed, wrongIds;
            for (int v = 0; v < presets[i].numValues; ++v)
            {
                const auto& pv = presets[i].values[v];
                listed.add (pv.id);
                auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (pv.id));
                if (prm == nullptr) { ++unknown; wrongIds.add (juce::String ("unknown:") + pv.id); continue; }
                const float want = prm->convertTo0to1 (juce::jlimit (prm->getNormalisableRange().start, prm->getNormalisableRange().end, pv.value));
                if (std::abs (prm->getValue() - want) > 1.0e-5f) { ++wrong; wrongIds.add (pv.id); }
                if (pv.value < prm->getNormalisableRange().start - 1.0e-6f || pv.value > prm->getNormalisableRange().end + 1.0e-6f)
                    wrongIds.add (juce::String ("out-of-range:") + pv.id);
            }
            for (auto* prm : p.getParameters())
                // refIndex (Master) is session state: presets deliberately leave it alone.
                if (! listed.contains (paramId (prm)) && paramId (prm) != "refIndex" && std::abs (prm->getValue() - prm->getDefaultValue()) > 1.0e-5f)
                    ++notDefault;

            const bool ok = unknown == 0 && wrong == 0 && ! wrongIds.joinIntoString ("").contains ("out-of-range");
            check (ok, juce::String (name) + " preset '" + presets[i].name + "': " + juce::String (presets[i].numValues) + " values applied"
                           + (wrongIds.isEmpty() ? "" : " (" + wrongIds.joinIntoString (", ") + ")"));
            if (expectUnlistedDefaults)
                check (notDefault == 0, juce::String (name) + " preset '" + presets[i].name + "': unlisted params back at default ("
                                             + juce::String (notDefault) + " left over)");
            else
                std::printf ("    (info) %d unlisted params keep session values by design\n", notDefault);
        }
    }

    // Duplicate ids are a silent disaster: the second parameter can never be
    // reached by id (this caught the shaper "panOn" colliding with Auto-Pan).
    template <class Proc>
    void uniqueIds (const char* name)
    {
        Proc p;
        juce::StringArray seen, dup;
        for (auto* prm : p.getParameters())
        {
            const auto id = paramId (prm);
            if (seen.contains (id)) dup.add (id);
            seen.add (id);
        }
        check (dup.isEmpty(), juce::String (name) + ": " + juce::String (seen.size()) + " parameter ids, all unique" + (dup.isEmpty() ? "" : " (dup: " + dup.joinIntoString (", ") + ")"));
    }

    template <class Proc>
    void stateRoundTrip (const char* name)
    {
        Proc a;
        scramble (a, 12345u);
        juce::MemoryBlock mb;
        a.getStateInformation (mb);
        Proc b;
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        int diff = 0; juce::StringArray bad;
        auto pa = a.getParameters(), pb = b.getParameters();
        // Compare what the parameter MEANS: a bool's on/off, a choice's index, a float's value.
        auto meaning = [] (juce::AudioProcessorParameter* prm) -> double
        {
            if (auto* bp = dynamic_cast<juce::AudioParameterBool*> (prm)) return bp->get() ? 1.0 : 0.0;
            if (auto* cp = dynamic_cast<juce::AudioParameterChoice*> (prm)) return cp->getIndex();
            return prm->getValue();
        };
        for (int i = 0; i < pa.size(); ++i)
            if (std::abs (meaning (pa[i]) - meaning (pb[i])) > 1.0e-6) { ++diff; bad.add (paramId (pa[i])); }
        check (diff == 0 && pa.size() == pb.size(), juce::String (name) + ": save/restore reproduces all " + juce::String (pa.size()) + " params"
                                                      + (bad.isEmpty() ? "" : " (differs: " + bad.joinIntoString (", ") + ")"));
    }

    // The host writes state properties as root attributes on a PARAMETERS tree,
    // not as the plugin's full serialized state. Channel Strip must preserve and
    // decode chainOrder from that shape.
    void hostStateProperties()
    {
        const auto wanted = juce::String ("Dynamics,EQ,Saturation");
        overlay::channelstrip::ChannelStripProcessor p;

        juce::XmlElement root ("PARAMETERS");
        root.setAttribute ("chainOrder", wanted);

        juce::MemoryBlock in;
        juce::AudioProcessor::copyXmlToBinary (root, in);
        p.setStateInformation (in.getData(), (int) in.getSize());

        juce::MemoryBlock out;
        p.getStateInformation (out);
        const auto xml = juce::AudioProcessor::getXmlFromBinary (out.getData(), (int) out.getSize());

        check (xml != nullptr && xml->getStringAttribute ("chainOrder") == wanted,
               "Channel Strip: host chainOrder survives state apply (got \""
                   + (xml != nullptr ? xml->getStringAttribute ("chainOrder") : juce::String ("no state"))
                   + "\")");
        check (p.getChainOrder().joinIntoString (",") == wanted,
               "Channel Strip: host chainOrder decodes to " + p.getChainOrder().joinIntoString (","));
    }

    // Curves that exercise every evaluation path: defaults, presets, all weights,
    // no point at 0, duplicate x, wrap segment, malformed text.
    juce::StringArray vectorCurves()
    {
        juce::StringArray out;
        for (int k = 0; k < 6; ++k)
            out.add (overlay::modulator::shaper::defaultCurveText (k));
        out.add ("CV1|3|0,0,2|0.8,1,2|0.95,1,1");
        out.add ("CV1|4|0,1,0|0.45,1,0|0.5,0,0|0.95,0,0");
        out.add ("CV1|3|0.3,0.2,1|0.7,0.9,2|0.85,0.1,0");
        out.add ("CV1|4|0.25,0,0|0.25,1,1|0.6,0.4,2|0.6,0.8,0");
        out.add ("CV1|2|0.5,1,1|0.5,0,2");
        out.add ("CV1|3|0.1,0.9,2|0.2,0.1,1|0.9,0.6,1");
        out.add ("not a curve");
        return out;
    }

    void curveVectors()
    {
        const juce::File file (CURVE_VECTORS_JSON);
        const float phases[] = { 0.0f, 0.01f, 0.1f, 0.2f, 0.25f, 0.3f, 0.3333f, 0.45f, 0.4999f, 0.5f, 0.55f, 0.6f,
                                 0.65f, 0.7f, 0.75f, 0.8f, 0.85f, 0.9f, 0.95f, 0.97f, 0.99f, 0.9999f, -0.25f, 1.3f };

        if (juce::SystemStats::getEnvironmentVariable ("CURVE_VECTORS_WRITE", {}).isNotEmpty())
        {
            juce::Array<juce::var> list;
            for (const auto& text : vectorCurves())
            {
                const auto c = fx::Curve::deserialize (text);
                juce::Array<juce::var> vals;
                for (float ph : phases)
                    vals.add (juce::Array<juce::var> { (double) ph, (double) c.evaluate (ph) });
                auto* o = new juce::DynamicObject();
                o->setProperty ("text", text);
                o->setProperty ("canonical", c.serialize());
                o->setProperty ("values", vals);
                list.add (juce::var (o));
            }
            auto* root = new juce::DynamicObject();
            root->setProperty ("generatedBy", "plugins/overlay-fx/tests/dsp/ContractTests.cpp (CURVE_VECTORS_WRITE=1)");
            root->setProperty ("curves", list);
            check (file.replaceWithText (juce::JSON::toString (juce::var (root), true) + "\n"), "wrote " + file.getFullPathName());
            return;
        }

        const auto json = juce::JSON::parse (file);
        const auto* list = json["curves"].getArray();
        if (list == nullptr) { check (false, "curve vectors readable at " + file.getFullPathName()); return; }

        int compared = 0; float worst = 0.0f; juce::StringArray bad;
        for (const auto& e : *list)
        {
            const auto c = fx::Curve::deserialize (e["text"].toString());
            if (c.serialize() != e["canonical"].toString()) bad.add ("canonical:" + e["text"].toString());
            if (auto* vals = e["values"].getArray())
                for (const auto& v : *vals)
                {
                    const float d = std::abs (c.evaluate ((float) (double) v[0]) - (float) (double) v[1]);
                    worst = juce::jmax (worst, d); ++compared;
                }
        }
        check (bad.isEmpty() && compared > 200 && worst < 1.0e-6f, "fx::Curve reproduces curve-vectors.json: " + juce::String (compared)
                                                                     + " values, worst diff " + juce::String (worst, 8) + (bad.isEmpty() ? "" : " (" + bad.joinIntoString (", ") + ")"));
    }

    // Master EQ bands: C++ response vs the panel's TypeScript maths.
    void eqVectors()
    {
        const juce::File file (EQ_VECTORS_JSON);
        struct B { int type; float freq, gain, q; int slope; };
        const B bands[] = { { 0, 1000, 6, 1 }, { 0, 120, -9, 4 }, { 0, 8000, 3, 0.3f }, { 1, 90, 4, 0.7f, 0 }, { 1, 200, -6, 0.7f, 2 },
                            { 2, 10000, 3, 0.7f, 0 }, { 2, 4000, -8, 0.7f, 3 }, { 3, 30, 0, 0.7f, 0 }, { 3, 100, 0, 0.7f, 1 }, { 3, 60, 0, 0.7f, 3 },
                            { 4, 18000, 0, 0.7f, 0 }, { 4, 6000, 0, 0.7f, 2 }, { 5, 2500, 0, 4, 0 }, { 5, 50, 0, 10, 0 } };
        const double freqs[] = { 20, 31.5, 50, 80, 100, 160, 250, 400, 630, 1000, 1600, 2500, 4000, 6300, 10000, 16000, 20000 };
        const bool write = juce::SystemStats::getEnvironmentVariable ("CURVE_VECTORS_WRITE", {}).isNotEmpty();
        juce::var json = write ? juce::var() : juce::JSON::parse (file);
        juce::Array<juce::var> list; float worst = 0.0f; int compared = 0;
        for (size_t i = 0; i < std::size (bands); ++i)
        {
            const auto& b = bands[i];
            overlay::master::dsp::EqModule m; m.prepare (48000.0);
            std::array<overlay::master::dsp::EqBand, 8> all {};
            all[0] = { true, b.type, b.freq, b.gain, b.q, b.slope, 0 };
            m.setBands (all);
            juce::Array<juce::var> vals;
            for (double f : freqs)
            {
                const double db = m.responseDb (f, 0);
                vals.add (juce::Array<juce::var> { f, db });
                if (! write)
                    if (auto* stored = json["bands"][(int) i]["values"].getArray())
                        for (const auto& v : *stored)
                            if ((double) v[0] == f) { worst = std::max (worst, (float) std::abs ((double) v[1] - db)); ++compared; }
            }
            auto* o = new juce::DynamicObject();
            o->setProperty ("type", b.type); o->setProperty ("freq", b.freq); o->setProperty ("gain", b.gain); o->setProperty ("q", b.q); o->setProperty ("slope", b.slope);
            o->setProperty ("values", vals);
            list.add (juce::var (o));
        }
        if (write)
        {
            auto* root = new juce::DynamicObject();
            root->setProperty ("generatedBy", "plugins/overlay-fx/tests/dsp/ContractTests.cpp (CURVE_VECTORS_WRITE=1)");
            root->setProperty ("sampleRate", 48000);
            root->setProperty ("bands", list);
            check (file.replaceWithText (juce::JSON::toString (juce::var (root), true) + "\n"), "wrote " + file.getFullPathName());
            return;
        }
        check (compared == (int) (std::size (bands) * std::size (freqs)) && worst < 1.0e-9f,
               "Master EQ bands reproduce eq-vectors.json: " + juce::String (compared) + " values, worst diff " + juce::String (worst, 9) + " dB");
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::printf ("\n== Factory presets ==\n");
    presetContract<overlay::retrocolor::RetroColorProcessor> ("Lo-Fi", overlay::retrocolor::getPresets(), overlay::retrocolor::getNumPresets(), true);
    presetContract<overlay::channelstrip::ChannelStripProcessor> ("Channel Strip", overlay::channelstrip::getPresets(), overlay::channelstrip::getNumPresets(), true);
    presetContract<overlay::master::MasterProcessor> ("Master", overlay::master::getPresets(), overlay::master::getNumPresets(), true);
    presetContract<overlay::modulator::ModulatorProcessor> ("Modulator", overlay::modulator::getPresets(), overlay::modulator::getNumPresets(), true);

    std::printf ("\n== Parameter ids ==\n");
    uniqueIds<overlay::delay::DelayProcessor> ("Delay");
    uniqueIds<overlay::retrocolor::RetroColorProcessor> ("Lo-Fi");
    uniqueIds<overlay::channelstrip::ChannelStripProcessor> ("Channel Strip");
    uniqueIds<overlay::master::MasterProcessor> ("Master");
    uniqueIds<overlay::modulator::ModulatorProcessor> ("Modulator");

    std::printf ("\n== Save / restore ==\n");
    stateRoundTrip<overlay::delay::DelayProcessor> ("Delay");
    stateRoundTrip<overlay::retrocolor::RetroColorProcessor> ("Lo-Fi");
    stateRoundTrip<overlay::channelstrip::ChannelStripProcessor> ("Channel Strip");
    stateRoundTrip<overlay::master::MasterProcessor> ("Master");
    stateRoundTrip<overlay::modulator::ModulatorProcessor> ("Modulator");

    std::printf ("\n== Host state properties ==\n");
    hostStateProperties();

    std::printf ("\n== Curve model (C++ <-> TypeScript) ==\n");
    curveVectors();
    eqVectors();

    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
