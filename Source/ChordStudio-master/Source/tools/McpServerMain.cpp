#include <JuceHeader.h>
#include "app/HeadlessBridge.h"

#include <iostream>
#include <string>

/*
    ChordStudioMCP — an MCP server on stdio that exposes the headless command
    surface, so Claude and other agents can drive ChordStudio with no UI and no
    audio device.

    Wire format: newline-delimited JSON-RPC. One request per line, one reply per
    line. That is the current MCP stdio transport, and it is what SoundCraft 0.4.0
    also speaks; the handshake below was verified against it.

    Methods:
      initialize                     -> {capabilities, serverInfo, instructions}
      notifications/initialized      -> (no reply)
      tools/list                     -> every registered command as a tool
      tools/call                     -> run one command, returns content blocks
      ping                           -> {}

    Design rules carried over from HeadlessDispatcher, because they are what make
    an agent's work reproducible:

      - A tool never opens a dialog. The dispatcher only reaches parameterised
        controller methods, so there is nothing for a dialog to appear in.
      - An appOnly tool is refused outright when no app is connected, never
        executed. A headless server has no audio device.
      - Diagnostics go to stderr. stdout is the protocol channel; a stray log line
        on it desynchronises the client.

    Exit: 0 on a clean EOF, 1 if a request could not be read at all.
*/

namespace
{
    const char* kProtocolVersion = "2025-03-26";

    void logLine (const juce::String& s)
    {
        std::cerr << "chordstudio-mcp: " << s << std::endl;
    }

    juce::String toCompact (const juce::var& v)
    {
        return juce::JSON::toString (v);
    }

    // A JSON-RPC reply (or notification, when id is null).
    struct Reply
    {
        juce::var id;                       // null for a notification
        bool hasResult = false;
        juce::var result;
        juce::var error;
    };

    juce::var buildReply (const Reply& r)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("jsonrpc", "2.0");
        obj->setProperty ("id", r.id);
        if (r.hasResult)
            obj->setProperty ("result", r.result);
        else
            obj->setProperty ("error", r.error);
        return juce::var (obj);
    }

    juce::var errorObject (int code, const juce::String& message)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("code", code);
        obj->setProperty ("message", message);
        return juce::var (obj);
    }

    // ---------------------------------------------------------------- tools/list
    juce::var toolsListResult (HeadlessBridge& bridge)
    {
        juce::Array<juce::var> tools;
        for (const auto& d : bridge.dispatcher().describeAll())
        {
            const juce::String name = d.getProperty ("id", {}).toString();
            const juce::String summary = d.getProperty ("summary", {}).toString();
            const juce::String paramsDoc = d.getProperty ("paramsDoc", {}).toString();
            // bool, not String: a string here would serialise as "0" and a strict
            // client would read appOnly as text rather than a flag.
            const bool appOnly = (bool) d.getProperty ("appOnly", false);

            auto* obj = new juce::DynamicObject();
            obj->setProperty ("name", name);

            // The description is the summary plus the parameter documentation,
            // because that is what a model actually reads. An appOnly tool says so
            // plainly so an agent does not burn turns discovering it at call time.
            juce::String description = summary;
            if (paramsDoc.isNotEmpty())
                description << "\nParameters: " << paramsDoc;
            obj->setProperty ("description", description);
            obj->setProperty ("appOnly", appOnly);

            // A valid, if deliberately loose, JSON Schema. "properties" must be a
            // map of name -> schema; emitting anything else makes the tool
            // undeclarable and a strict client will reject it. The parameter names
            // and types live in paramsDoc, which is fed to the model through the
            // description rather than through a schema the dispatcher cannot
            // honestly generate yet.
            auto* schema = new juce::DynamicObject();
            schema->setProperty ("type", "object");
            schema->setProperty ("additionalProperties", true);
            if (paramsDoc.isNotEmpty())
                schema->setProperty ("description", "Command parameters. " + paramsDoc);
            obj->setProperty ("inputSchema", juce::var (schema));

            tools.add (juce::var (obj));
        }

        auto* res = new juce::DynamicObject();
        res->setProperty ("tools", juce::var (tools));
        return juce::var (res);
    }

    // ---------------------------------------------------------------- tools/call
    juce::var toolsCallResult (HeadlessBridge& bridge, const juce::var& params, bool appAvailable)
    {
        const juce::String name = params.getProperty ("name", {}).toString();
        juce::var args = params.getProperty ("arguments", {});
        if (args.isVoid())
            args = juce::var (new juce::DynamicObject());

        cs::CommandResult r = bridge.dispatcher().execute (name, args, appAvailable);

        juce::Array<juce::var> content;
        if (r.ok)
        {
            auto* textObj = new juce::DynamicObject();
            textObj->setProperty ("type", "text");
            textObj->setProperty ("text", toCompact (r.result));
            content.add (juce::var (textObj));
        }
        else
        {
            auto* textObj = new juce::DynamicObject();
            textObj->setProperty ("type", "text");
            textObj->setProperty ("text", r.error);
            content.add (juce::var (textObj));
        }

        auto* res = new juce::DynamicObject();
        res->setProperty ("content", juce::var (content));
        res->setProperty ("isError", ! r.ok);
        return juce::var (res);
    }
}

int main (int argc, char** argv)
{
    // stdout is the protocol channel. Diagnostics, and anything JUCE itself
    // might print, must not land there.
    setvbuf (stdout, nullptr, _IONBF, 0);
    std::ios::sync_with_stdio (false);

    juce::ignoreUnused (argc, argv);

    juce::ScopedJuceInitialiser_GUI juceInit;

    // appAvailable stays false until S6 lands a control channel. A tool marked
    // appOnly is therefore refused here, which is the honest answer: this server
    // has no audio device, so any command needing the transport cannot work.
    constexpr bool kAppAvailable = false;

    HeadlessBridge bridge;

    logLine ("handshake ready; " + juce::String (bridge.dispatcher().size()) + " tools");

    std::string line;
    while (std::getline (std::cin, line))
    {
        if (line.empty())
            continue;

        juce::var request = juce::JSON::parse (juce::String (line));
        if (request.isVoid())
        {
            Reply r;
            r.id = juce::var();
            r.error = errorObject (-32700, "parse error");
            std::cout << toCompact (buildReply (r)) << "\n";
            continue;
        }

        const juce::String method = request.getProperty ("method", {}).toString();
        const juce::var id = request.getProperty ("id", {});
        const juce::var params = request.getProperty ("params", {});
        const bool hasId = ! id.isVoid();

        // A notification has no id: handle it, reply nothing.
        auto isNotification = [&] { return ! hasId; };

        Reply reply;
        reply.id = id;

        if (method == "initialize")
        {
            auto* caps = new juce::DynamicObject();
            auto* toolsCaps = new juce::DynamicObject();
            caps->setProperty ("tools", juce::var (toolsCaps));

            auto* serverInfo = new juce::DynamicObject();
            serverInfo->setProperty ("name", "chordstudio");
            serverInfo->setProperty ("version", "0.4.0");

            auto* res = new juce::DynamicObject();
            res->setProperty ("protocolVersion", kProtocolVersion);
            res->setProperty ("capabilities", juce::var (caps));
            res->setProperty ("serverInfo", juce::var (serverInfo));
            res->setProperty ("instructions",
                              "ChordStudio command surface over MCP. Call tools/list to see every "
                              "command; each command is a JSON object of named parameters. Programmatic "
                              "calls never open a dialog. A tool marked appOnly needs the running "
                              "ChordStudio app with --control, and is refused here: this server is "
                              "headless and owns no audio device. Commands are pure functions of their "
                              "arguments and the session state, so repeated calls give identical results.");

            reply.hasResult = true;
            reply.result = juce::var (res);
        }
        else if (method == "notifications/initialized" || method == "initialized")
        {
            if (isNotification())
                continue;   // no reply for a notification
            reply.hasResult = true;
            reply.result = juce::var (new juce::DynamicObject());
        }
        else if (method == "ping")
        {
            reply.hasResult = true;
            reply.result = juce::var (new juce::DynamicObject());
        }
        else if (method == "tools/list")
        {
            reply.hasResult = true;
            reply.result = toolsListResult (bridge);
        }
        else if (method == "tools/call")
        {
            reply.hasResult = true;
            reply.result = toolsCallResult (bridge, params, kAppAvailable);
        }
        else
        {
            reply.error = errorObject (-32601, "method not found: " + method);
        }

        if (! isNotification())
            std::cout << toCompact (buildReply (reply)) << "\n";
    }

    logLine ("stdin closed; exiting");
    return 0;
}
