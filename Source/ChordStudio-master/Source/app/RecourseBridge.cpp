// RecourseBridge: the rating-service proxy, extracted from MainComponent.
// See RecourseBridge.h for why this lives in C++ instead of the WebView.
#include "app/RecourseBridge.h"

bool RecourseBridge::isAllowedMethod (const juce::String& upperMethod)
{
    return upperMethod == "GET" || upperMethod == "POST" || upperMethod == "PUT"
           || upperMethod == "PATCH" || upperMethod == "DELETE";
}

bool RecourseBridge::isSafeRelativeUrlPath (const juce::String& path)
{
    // An absolute path on the configured host: starts with a single '/', no
    // authority tricks ('@', '//', '\\'), no scheme, no control characters.
    if (! path.startsWithChar ('/') || path.startsWith ("//") || path.length() > 2048)
        return false;

    for (auto c : path)
        if (c < 0x21 || c == 0x7f || c == '@' || c == '\\')
            return false;

    return ! path.containsIgnoreCase ("://");
}

void RecourseBridge::shutdown()
{
    pool.removeAllJobs (true, 10000);
}

void RecourseBridge::request (const juce::String& method,
                              const juce::String& path,
                              const juce::String& body,
                              Completion done)
{
    const auto base = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_RECOURSE_URL",
                                                                 "http://127.0.0.1:3050");
    const auto secret = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_RECOURSE_SECRET",
                                                                   {});
    // The page supplies `path` and `method`. Constrain both: a path such as
    // "@attacker.example/x" turned "http://127.0.0.1:3050" + path into a URL
    // whose host is attacker.example, and the X-Api-Secret header went with it.
    const auto cmd = method.toUpperCase();

    if (! isAllowedMethod (cmd) || ! isSafeRelativeUrlPath (path))
    {
        auto ownerCopy = owner;
        juce::MessageManager::callAsync ([ownerCopy, done]() mutable
        {
            if (ownerCopy.getComponent() == nullptr)
                return;

            auto* obj = new juce::DynamicObject();
            obj->setProperty ("ok", false);
            obj->setProperty ("status", 0);
            obj->setProperty ("error", "rejected request");
            done (juce::var (obj));
        });
        return;
    }

    const auto url = base.trimCharactersAtEnd ("/") + path;

    pool.addJob ([url, cmd, body, secret, done, ownerCopy = owner]() mutable
    {
        auto report = [ownerCopy, done] (bool ok, int status, const juce::String& payload,
                                         const juce::String& error) mutable
        {
            // NativeFunctionCompletion feeds the WebView bridge: hop to the
            // message thread like every other completion path, and skip when
            // the owner is gone.
            juce::MessageManager::callAsync ([ownerCopy, done = std::move (done),
                                              ok, status, payload, error]() mutable
            {
                if (ownerCopy.getComponent() == nullptr)
                    return;

                auto* obj = new juce::DynamicObject();
                obj->setProperty ("ok", ok);
                obj->setProperty ("status", status);
                obj->setProperty ("body", payload);
                if (error.isNotEmpty())
                    obj->setProperty ("error", error);
                done (juce::var (obj));
            });
        };

        try
        {
            auto endpoint = juce::URL (url);
            if (cmd == "POST" || cmd == "PUT" || cmd == "PATCH")
                endpoint = endpoint.withPOSTData (body);

            juce::String headers = "Content-Type: application/json\r\nAccept: application/json";
            if (secret.isNotEmpty())
                headers << "\r\nX-Api-Secret: " << secret.trim();

            int status = 0;
            auto stream = endpoint.createInputStream (
                juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                    .withHttpRequestCmd (cmd)
                    .withExtraHeaders (headers)
                    .withConnectionTimeoutMs (6000)
                    .withNumRedirectsToFollow (0)
                    .withStatusCode (&status));

            if (stream == nullptr)
            {
                report (false, status, {}, "recourse unreachable");
                return;
            }

            // Known limitation, deliberately not papered over: the 6 s deadline
            // above bounds only the connect. juce::URL::InputStreamOptions has
            // no read timeout, so a server that accepts and then stalls parks
            // this call for as long as it likes, and it cannot be interrupted
            // here. What IS bounded is the damage: the pool is sized so a couple
            // of stalled requests cannot deadlock the feature (see RecourseBridge.h),
            // and recourse.ts applies its own deadline on the browser path.
            // Read in one call on purpose -- accumulating fixed-size slices would
            // split multi-byte UTF-8 sequences and corrupt non-ASCII payloads.
            const auto payload = stream->readEntireStreamAsString();
            const bool ok = status >= 200 && status < 300;
            report (ok, status, payload, ok ? juce::String() : ("HTTP " + juce::String (status)));
        }
        catch (const std::exception& e)
        {
            report (false, 0, {}, "recourse failed: " + juce::String (e.what()));
        }
        catch (...)
        {
            report (false, 0, {}, "recourse failed");
        }
    });
}
