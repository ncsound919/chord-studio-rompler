// LlmController: the local-LLM subsystem, extracted from MainComponent.
// The prompt/schema/sanitise helpers are pure; warmUp/interpret/finish keep
// the exact threading and shutdown behaviour of the originals, with the
// MainComponent touchpoints (notify, buildState, pushLlmStatus,
// applySettingsPatch, regenerate) arriving via Callbacks.
#include "app/LlmController.h"
#include "app/MainComponentInternal.h"

#include "chords/Chord.h"
#include "chords/Harmony.h"
#include "chords/Scale.h"
#include "chords/SongForm.h"

#include <cmath>

using namespace csapp;

LlmController::LlmController (juce::Component* ownerComponent, Callbacks callbacksToUse)
    : owner (ownerComponent),
      callbacks (std::move (callbacksToUse)),
      server (std::make_shared<cs::LlamaServer> (cs::LlamaServer::discover()))
{
    client = std::make_shared<cs::LlamaClient> (*server);
}

void LlmController::shutdown()
{
    // Kill the local model first: it unblocks any in-flight HTTP request the
    // worker thread is waiting on, so removing the jobs can't hang shutdown.
    if (server != nullptr)
        server->stop();

    pool.removeAllJobs (true, 10000);
}

juce::var LlmController::buildStatus() const
{
    auto* o = new juce::DynamicObject();

    const bool configured = server != nullptr && server->isConfigured();
    o->setProperty ("configured", configured);
    o->setProperty ("busy", state->busy.load());
    o->setProperty ("running", server != nullptr && server->isHealthy());
    o->setProperty ("model", server != nullptr ? server->modelName() : juce::String());
    o->setProperty ("port", server != nullptr ? server->config().port : 0);

    juce::String lastError;

    if (! configured && server != nullptr)
        lastError = server->configError();
    else
    {
        const juce::ScopedLock sl (state->lock);
        lastError = state->error;
    }

    o->setProperty ("error", lastError);
    return juce::var (o);
}

juce::String LlmController::buildSystemPrompt()
{
    // The id lists live in the JSON schema (enforced by the server's grammar),
    // so the prompt stays tiny. On this class of hardware prompt prefill
    // dominates latency, and every extra token is time the user waits.
    juce::StringArray lines;
    lines.add ("Map a music description to Chord Studio settings. Output every field.");
    lines.add ("keyPc:0=C 1=C# 2=D 3=D# 4=E 5=F 6=F# 7=G 8=G# 9=A 10=A# 11=B. Example: F# minor -> keyPc 6.");
    lines.add ("complexity:1=triads 2=sevenths 3=extensions. tempo is BPM. sections 0=auto. barsPerSection 0=auto else a multiple of 4.");
    lines.add ("Choose styleId and writerId from the allowed values, closest to the genre. reharm 0 unless asked.");

    return lines.joinIntoString ("\n");
}

juce::var LlmController::buildSchema()
{
    auto* schema = new juce::DynamicObject();
    schema->setProperty ("type", "object");

    juce::Array<juce::var> required;
    required.add ("keyPc");
    required.add ("scale");
    required.add ("styleId");
    required.add ("writerId");
    required.add ("complexity");
    required.add ("reharm");
    required.add ("sections");
    required.add ("barsPerSection");
    required.add ("tempo");
    schema->setProperty ("required", required);

    auto* props = new juce::DynamicObject();

    auto addInt = [props] (const char* id, int mn, int mx)
    {
        auto* p = new juce::DynamicObject();
        p->setProperty ("type", "integer");
        p->setProperty ("minimum", mn);
        p->setProperty ("maximum", mx);
        props->setProperty (id, juce::var (p));
    };

    auto addEnum = [props] (const char* id, juce::Array<juce::var> values)
    {
        auto* p = new juce::DynamicObject();
        p->setProperty ("type", "string");
        p->setProperty ("enum", values);
        props->setProperty (id, juce::var (p));
    };

    auto idsOf = [] (const auto& defs, int limit)
    {
        juce::Array<juce::var> values;

        for (const auto& d : defs)
        {
            if (values.size() >= limit)
                break;

            values.add (juce::String (d.id));
        }

        return values;
    };

    addInt ("keyPc", 0, 11);
    addEnum ("scale", idsOf (cs::scaleLibrary(), 40));
    addEnum ("styleId", idsOf (cs::styleProfiles(), 40));
    addEnum ("writerId", idsOf (cs::writerProfiles(), 40));
    addEnum ("archetypeId", idsOf (cs::archetypeLibrary(), 40));
    addEnum ("keysPersonaId", idsOf (cs::personaLibrary(), 40));
    addEnum ("bassPersonaId", idsOf (cs::personaLibrary(), 40));
    addEnum ("guitarPersonaId", idsOf (cs::personaLibrary(), 40));
    addInt ("complexity", 1, 3);

    auto* reharmProp = new juce::DynamicObject();
    reharmProp->setProperty ("type", "integer");

    juce::Array<juce::var> reharmValues;

    for (const auto& r : reharmOptions())
        reharmValues.add (r.first);

    reharmProp->setProperty ("enum", reharmValues);
    props->setProperty ("reharm", juce::var (reharmProp));

    addInt ("sections", 0, 12);
    addInt ("barsPerSection", 0, 64);
    addInt ("tempo", 30, 300);

    schema->setProperty ("properties", juce::var (props));
    return juce::var (schema);
}

juce::var LlmController::sanitizeSettings (const juce::var& patch)
{
    auto* out = new juce::DynamicObject();
    auto* src = patch.getDynamicObject();

    if (src == nullptr)
        return juce::var (out);

    auto hasId = [] (const juce::String& id, const auto& defs)
    {
        for (const auto& d : defs)
            if (id == juce::String (d.id))
                return true;

        return false;
    };

    bool found = false;
    double number = 0.0;

    if (auto v = firstProperty (*src, { "keyPc", "key_pc", "key" }, found); found)
    {
        if (toNumber (v, number))
            out->setProperty ("keyPc", juce::jlimit (0, 11, (int) std::lround (number)));
        else
        {
            const int pc = keyNameToPc (v.toString());

            if (pc >= 0)
                out->setProperty ("keyPc", pc);
        }
    }

    if (auto v = firstProperty (*src, { "scale", "scaleId", "mode" }, found); found)
    {
        const auto id = v.toString().trim();

        if (hasId (id, cs::scaleLibrary()))
            out->setProperty ("scale", id);
        else
        {
            const auto lower = id.toLowerCase();

            for (const auto& s : cs::scaleLibrary())
                if (lower == juce::String (s.name).toLowerCase())
                {
                    out->setProperty ("scale", juce::String (s.id));
                    break;
                }
        }
    }

    if (auto v = firstProperty (*src, { "styleId", "style", "harmony" }, found); found)
    {
        const auto id = v.toString().trim();

        if (hasId (id, cs::styleProfiles()))
            out->setProperty ("styleId", id);
        else
        {
            const auto lower = id.toLowerCase();

            for (const auto& s : cs::styleProfiles())
                if (lower == juce::String (s.name).toLowerCase())
                {
                    out->setProperty ("styleId", juce::String (s.id));
                    break;
                }
        }
    }

    if (auto v = firstProperty (*src, { "writerId", "writer" }, found); found)
    {
        const auto id = v.toString().trim();

        if (hasId (id, cs::writerProfiles()))
            out->setProperty ("writerId", id);
    }

    auto passFacetId = [&hasId, &out, src] (const char* key,
                                            const auto& library)
    {
        bool found = false;

        if (auto v = firstProperty (*src, { key }, found); found)
        {
            const auto id = v.toString().trim();

            if (hasId (id, library))
                out->setProperty (juce::Identifier (key), id);
        }
    };

    passFacetId ("archetypeId", cs::archetypeLibrary());
    passFacetId ("keysPersonaId", cs::personaLibrary());
    passFacetId ("bassPersonaId", cs::personaLibrary());
    passFacetId ("guitarPersonaId", cs::personaLibrary());

    if (auto v = firstProperty (*src, { "complexity" }, found); found)
        if (toNumber (v, number))
            out->setProperty ("complexity", juce::jlimit (1, 3, (int) std::lround (number)));

    if (auto v = firstProperty (*src, { "reharm", "reharmStrategy", "reharm_strategy" }, found); found)
    {
        if (toNumber (v, number))
        {
            const int requested = (int) std::lround (number);

            for (const auto& r : reharmOptions())
                if (r.first == requested)
                {
                    out->setProperty ("reharm", requested);
                    break;
                }
        }
    }

    if (auto v = firstProperty (*src, { "sections", "sectionCount" }, found); found)
        if (toNumber (v, number))
            out->setProperty ("sections", juce::jlimit (0, 12, (int) std::lround (number)));

    if (auto v = firstProperty (*src, { "barsPerSection", "bars_per_section", "bars" }, found); found)
    {
        if (toNumber (v, number))
        {
            int bars = juce::jlimit (0, 64, (int) std::lround (number));

            if (bars > 0)
                bars = juce::jlimit (4, 64, (bars / 4) * 4);

            out->setProperty ("barsPerSection", bars);
        }
    }

    if (auto v = firstProperty (*src, { "tempo", "bpm" }, found); found)
        if (toNumber (v, number))
            out->setProperty ("tempo", juce::jlimit (30, 300, (int) std::lround (number)));

    return juce::var (out);
}

juce::String LlmController::describePatch (const juce::var& patch)
{
    auto* obj = patch.getDynamicObject();

    if (obj == nullptr)
        return "Local LLM: nothing applied";

    juce::StringArray parts;
    const auto& props = obj->getProperties();

    for (int i = 0; i < props.size(); ++i)
    {
        const auto name = props.getName (i).toString();
        const auto value = props.getValueAt (i);
        juce::String shown;

        if (name == "keyPc")
            shown = juce::String (cs::pitchClassName ((int) value));
        else if (name == "tempo")
            shown = value.toString() + " bpm";
        else
            shown = value.toString();

        parts.add (name + "=" + shown);
    }

    return "Local LLM applied: " + parts.joinIntoString (", ");
}

void LlmController::setError (const std::shared_ptr<Shared>& shared, const juce::String& message)
{
    const juce::ScopedLock sl (shared->lock);
    shared->error = message;
}

void LlmController::warmUp()
{
    if (server == nullptr || ! server->isConfigured())
        return;

    // No `this` capture: the job keeps the server alive via shared_ptr and
    // reports back through shared state, so destruction mid-flight is safe.
    pool.addJob ([server = server, state = state, ownerCopy = owner,
                  cbs = callbacks]() mutable
    {
        juce::String ensureError;
        const bool ok = server->ensureReady (90000, ensureError);

        juce::MessageManager::callAsync ([ownerCopy, state, cbs = std::move (cbs),
                                          ok, ensureError]() mutable
        {
            if (ownerCopy.getComponent() == nullptr)
                return;

            setError (state, ok ? juce::String() : ensureError);
            cbs.pushStatus();
        });
    });
}

void LlmController::interpret (const juce::String& prompt, Completion done)
{
    if (server == nullptr || client == nullptr || ! server->isConfigured())
    {
        callbacks.notify (false, "Local LLM unavailable: "
                                     + (server != nullptr ? server->configError()
                                                          : juce::String ("not initialised")));
        done (callbacks.buildState());
        return;
    }

    const auto trimmed = prompt.trim();

    if (trimmed.isEmpty())
    {
        done (callbacks.buildState());
        return;
    }

    if (state->busy.exchange (true))
    {
        callbacks.notify (false, "Still working on the previous description.");
        done (callbacks.buildState());
        return;
    }

    callbacks.pushStatus();

    const auto systemPrompt = buildSystemPrompt();
    const auto schema = buildSchema();

    // No `this` capture anywhere below: the worker holds the client alive and
    // the completion only touches shared state + callback copies.
    pool.addJob ([client = client, state = state, ownerCopy = owner,
                  cbs = callbacks, trimmed, systemPrompt, schema, done]() mutable
    {
        const auto result = client->interpret (systemPrompt, trimmed, schema);

        juce::MessageManager::callAsync ([ownerCopy, state, cbs = std::move (cbs),
                                          result, done]() mutable
        {
            if (ownerCopy.getComponent() == nullptr)
                return;

            finish (state, cbs, result, done);
        });
    });
}

void LlmController::finish (const std::shared_ptr<Shared>& state, Callbacks cbs,
                            const cs::LlamaClient::Result& result, Completion done)
{
    state->busy = false;
    cbs.pushStatus();

    if (! result.ok)
    {
        setError (state, result.error);
        cbs.notify (false, "Local LLM: " + result.error);
        done (cbs.buildState());
        return;
    }

    setError (state, {});

    const auto sanitized = sanitizeSettings (result.patch);
    auto* sanitizedObj = sanitized.getDynamicObject();

    if (sanitizedObj == nullptr || sanitizedObj->getProperties().isEmpty())
    {
        cbs.notify (false, "Couldn't map that description to settings - try naming a key, scale, style or tempo.");
        done (cbs.buildState());
        return;
    }

    cbs.applySettings (sanitized);
    cbs.regenerate();
    cbs.notify (true, describePatch (sanitized));
    done (cbs.buildState());
}
