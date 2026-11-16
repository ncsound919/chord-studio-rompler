#include "LlamaClient.h"
#include "util/SafeParse.h"

namespace cs
{
LlamaClient::Result LlamaClient::interpret (const juce::String& systemPrompt,
                                            const juce::String& userPrompt,
                                            const juce::var& jsonSchema)
{
    Result result;

    juce::String readyError;

    if (! server.ensureReady (60000, readyError))
    {
        result.error = readyError;
        return result;
    }

    int maxTokens = 400;
    const auto envTokens = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_LLM_MAXTOKENS", {});
    if (envTokens.containsOnly ("0123456789") && envTokens.isNotEmpty())
        maxTokens = juce::jlimit (64, 4096, envTokens.getIntValue());

    auto buildBody = [this, &systemPrompt, &userPrompt, maxTokens] (const juce::var& responseFormat)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("model", server.modelName());
        root->setProperty ("temperature", 0.2);
        root->setProperty ("max_tokens", maxTokens);
        root->setProperty ("stream", false);

        juce::Array<juce::var> messages;

        {
            auto* system = new juce::DynamicObject();
            system->setProperty ("role", "system");
            system->setProperty ("content", systemPrompt);
            messages.add (juce::var (system));

            auto* user = new juce::DynamicObject();
            user->setProperty ("role", "user");
            user->setProperty ("content", userPrompt);
            messages.add (juce::var (user));
        }

        root->setProperty ("messages", messages);

        // MiniCPM5 is a reasoning model. Left on, its chain of thought eats the
        // whole token budget before any JSON is emitted, so the reply comes back
        // empty (observed: 900 tokens / 282s / empty content). For a short
        // constrained mapping task we want the direct answer.
        {
            auto* kwargs = new juce::DynamicObject();
            kwargs->setProperty ("enable_thinking", false);
            root->setProperty ("chat_template_kwargs", juce::var (kwargs));
        }

        root->setProperty ("response_format", responseFormat);
        return juce::JSON::toString (juce::var (root), true);
    };

    auto post = [this, &buildBody] (const juce::var& responseFormat,
                                    juce::String& responseOut,
                                    int& statusOut)
    {
        const auto body = buildBody (responseFormat);

        statusOut = 0;
        juce::StringPairArray responseHeaders;

        auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                           .withHttpRequestCmd ("POST")
                           .withExtraHeaders ("Content-Type: application/json")
                           .withConnectionTimeoutMs (30000)
                           .withResponseHeaders (&responseHeaders)
                           .withStatusCode (&statusOut)
                           .withNumRedirectsToFollow (0);

        juce::URL url (server.baseUrl() + "/v1/chat/completions");
        auto stream = url.withPOSTData (body).createInputStream (options);

        if (stream == nullptr)
            return false;

        responseOut = stream->readEntireStreamAsString();
        return true;
    };

    // Prefer a hard JSON schema: llama.cpp turns it into a GBNF grammar, so a
    // 2B model can only emit structurally valid, enum-constrained settings.
    auto* schemaFormat = new juce::DynamicObject();
    schemaFormat->setProperty ("type", "json_schema");

    {
        auto* js = new juce::DynamicObject();
        js->setProperty ("name", "chordstudio_settings");
        js->setProperty ("schema", jsonSchema);
        schemaFormat->setProperty ("json_schema", juce::var (js));
    }

    auto* objectFormat = new juce::DynamicObject();
    objectFormat->setProperty ("type", "json_object");

    juce::String response;
    int status = 0;

    if (! post (juce::var (schemaFormat), response, status))
    {
        result.error = "no response from llama-server at " + server.baseUrl();
        return result;
    }

    // Older servers/models reject json_schema; fall back to plain JSON mode.
    if (status < 200 || status >= 300)
        post (juce::var (objectFormat), response, status);

    if (status < 200 || status >= 300)
    {
        result.error = "server returned HTTP " + juce::String (status) + ": "
                           + response.substring (0, 300);
        return result;
    }

    juce::var parsed;

    // The response is a remote string: reject pathological nesting before the
    // recursive parser can overflow the stack.
    if (cs::safe::jsonDepthExceeds (response, cs::safe::kMaxJsonDepth))
    {
        result.error = "server response nesting is too deep";
        result.raw = response.substring (0, 300);
        return result;
    }

    try
    {
        parsed = juce::JSON::parse (response);
    }
    catch (const std::exception& e)
    {
        result.error = "unparseable server response: " + juce::String (e.what());
        result.raw = response.substring (0, 300);
        return result;
    }
    catch (...)
    {
        result.error = "unparseable server response";
        result.raw = response.substring (0, 300);
        return result;
    }

    auto* rootObj = parsed.getDynamicObject();

    if (rootObj == nullptr)
    {
        result.error = "unparseable server response";
        result.raw = response.substring (0, 300);
        return result;
    }

    const auto* choices = rootObj->getProperty ("choices").getArray();

    if (choices == nullptr || choices->isEmpty())
    {
        result.error = "model returned no choices";
        result.raw = response.substring (0, 300);
        return result;
    }

    auto* first = (*choices)[0].getDynamicObject();
    auto* message = first != nullptr ? first->getProperty ("message").getDynamicObject() : nullptr;
    const auto content = message != nullptr ? message->getProperty ("content").toString()
                                            : juce::String();

    result.raw = content;

    if (content.trim().isEmpty())
    {
        const auto reason = first != nullptr ? first->getProperty ("finish_reason").toString()
                                             : juce::String();
        const auto reasoning = message != nullptr
                                   ? message->getProperty ("reasoning_content").toString()
                                   : juce::String();

        if (reason == "length" || reasoning.isNotEmpty())
            result.error = "model spent its " + juce::String (maxTokens)
                               + "-token budget on reasoning and returned no JSON - raise CHORDSTUDIO_LLM_MAXTOKENS or use a non-reasoning model";
        else
            result.error = "model returned an empty reply";

        return result;
    }

    const auto jsonText = extractJsonObject (content);

    if (jsonText.isEmpty())
    {
        result.error = "model did not return a JSON object";
        return result;
    }

    juce::var patch;

    if (cs::safe::jsonDepthExceeds (jsonText, cs::safe::kMaxJsonDepth))
    {
        result.error = "model returned over-nested JSON";
        return result;
    }

    try
    {
        patch = juce::JSON::parse (jsonText);
    }
    catch (const std::exception& e)
    {
        result.error = "model returned malformed JSON: " + juce::String (e.what());
        return result;
    }
    catch (...)
    {
        result.error = "model returned malformed JSON";
        return result;
    }

    if (! patch.isObject())
    {
        result.error = "model returned non-object JSON";
        return result;
    }

    result.patch = patch;
    result.ok = true;
    return result;
}

juce::String LlamaClient::extractJsonObject (const juce::String& content)
{
    const int start = content.indexOfChar ('{');
    const int end = content.lastIndexOfChar ('}');

    if (start < 0 || end <= start)
        return {};

    return content.substring (start, end + 1);
}
}
