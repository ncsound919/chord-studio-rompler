#pragma once

#include <JuceHeader.h>
#include "LlamaServer.h"

namespace cs
{
    /**
        Thin client for llama.cpp's OpenAI-compatible /v1/chat/completions
        endpoint. Blocking calls; use from a background thread only.
    */
    class LlamaClient
    {
    public:
        struct Result
        {
            bool ok = false;
            juce::String error;
            juce::var patch;   // parsed JSON object from the model
            juce::String raw;  // raw assistant content, for diagnostics
        };

        explicit LlamaClient (LlamaServer& serverToUse) : server (serverToUse) {}

        Result interpret (const juce::String& systemPrompt,
                          const juce::String& userPrompt,
                          const juce::var& jsonSchema);

    private:
        static juce::String extractJsonObject (const juce::String& content);

        LlamaServer& server;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LlamaClient)
    };
}
