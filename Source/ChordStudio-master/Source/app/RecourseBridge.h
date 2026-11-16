#pragma once

#include <JuceHeader.h>

// Recourse rating bridge: perform the HTTP call in C++ so the embedded
// WebView's origin/CORS/mixed-content rules never apply. Base URL + secret
// come from CHORDSTUDIO_RECOURSE_URL / CHORDSTUDIO_RECOURSE_SECRET.
//
// First controller extracted out of MainComponent (ROADMAP Phase 1a, step 1):
// the request touches no MainComponent state, so this class owns its worker
// pool and the whole operation. MainComponent keeps one instance and forwards
// the "recourseRequest" native function to it.
class RecourseBridge
{
public:
    using Completion = juce::WebBrowserComponent::NativeFunctionCompletion;

    explicit RecourseBridge (juce::Component* ownerComponent = nullptr)
        : owner (ownerComponent) {}

    void request (const juce::String& method,
                  const juce::String& path,
                  const juce::String& body,
                  Completion done);

    // Drains the pool. Called from the owner's destructor body so an in-flight
    // request can never fire its completion into torn-down WebView machinery.
    void shutdown();

    // Request validation (public for tests): the page controls both values.
    static bool isAllowedMethod (const juce::String& upperMethod);
    static bool isSafeRelativeUrlPath (const juce::String& path);

private:
    // Guards the message-thread hop: completions are skipped once the owner
    // is gone.
    juce::Component::SafePointer<juce::Component> owner;
    // Four, not two. juce::URL offers a connect timeout but no read timeout, so
    // a Recourse server that accepts and then never finishes its response can
    // hold a thread indefinitely. With two threads, two such stalls wedged
    // every later request for the life of the session (the UI then showed the
    // LED stuck on "checking"). Four leaves headroom for that without making a
    // local rating service an unreasonable number of threads.
    juce::ThreadPool pool { 4 };
};
