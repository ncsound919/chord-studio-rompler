#pragma once

#include <JuceHeader.h>
#include "llm/LlamaServer.h"
#include "llm/LlamaClient.h"

#include <functional>
#include <atomic>
#include <memory>

// Local-LLM controller: natural language -> generator settings (llama.cpp +
// MiniCPM). Second controller extracted out of MainComponent (ROADMAP Phase
// 1a, step 2). It owns the whole LLM member cluster -- server, client, lock,
// error, busy flag, worker pool -- plus the prompt/schema/sanitise helpers,
// which are pure functions of the theory libraries. Everything outside that
// cluster (toasts, state snapshots, status pushes, applying the result back
// to the composition) comes back through Callbacks, so this class never
// touches MainComponent state directly.
class LlmController
{
public:
    using Completion = juce::WebBrowserComponent::NativeFunctionCompletion;

    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<juce::var()> buildState;
        std::function<void()> pushStatus;
        std::function<void (const juce::var&)> applySettings;
        std::function<void()> regenerate;
    };

    LlmController (juce::Component* owner, Callbacks callbacks);

    // Stops the server and drains the pool. Called from the owner's
    // destructor body so shutdown ordering matches the old inline version
    // (server first, LLM pool before the export pool).
    void shutdown();

    void warmUp();
    void interpret (const juce::String& prompt, Completion done);
    juce::var buildStatus() const;

private:
    // Shared mutable state, kept alive by every in-flight job. Async
    // completions only ever touch this (plus their own callback copies), never
    // `this`, so a completion that lands after destruction is safe: the owner
    // check gates the callbacks, and the state outlives us all.
    struct Shared
    {
        juce::CriticalSection lock;
        juce::String error;
        std::atomic<bool> busy { false };
    };

    static void finish (const std::shared_ptr<Shared>& state, Callbacks cbs,
                        const cs::LlamaClient::Result& result, Completion done);
    static void setError (const std::shared_ptr<Shared>& state, const juce::String& message);
    static juce::String buildSystemPrompt();
    static juce::var buildSchema();
    static juce::var sanitizeSettings (const juce::var& patch);
    static juce::String describePatch (const juce::var& patch);

    // Guards the message-thread hop: async completions are skipped once the
    // owner is gone, exactly like the old SafePointer<MainComponent> did.
    juce::Component::SafePointer<juce::Component> owner;
    Callbacks callbacks;

    // Shared ownership so worker jobs keep the server/client alive even if the
    // controller is destroyed while a request is in flight.
    std::shared_ptr<cs::LlamaServer> server;
    std::shared_ptr<cs::LlamaClient> client;
    std::shared_ptr<Shared> state = std::make_shared<Shared>();
    juce::ThreadPool pool { 1 };
};
