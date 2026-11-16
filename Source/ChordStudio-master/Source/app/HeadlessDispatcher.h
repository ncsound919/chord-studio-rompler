#pragma once

// HeadlessDispatcher — the command surface an agent talks to.
//
// This exists because routes[] in MainComponent_Bridge.cpp cannot be reused: its
// lambdas capture MainComponent*, whose constructor builds the WebView and calls
// AudioEngine::start(). Measured on 2026-10-10: 155 of the 188 routes are a bare
// zero-arg delegation to a controller method, and those controller methods are
// overwhelmingly the *chooser* versions (importMpcProject, loadProject, saveProject,
// importProgressionFromMidi, importDrumMidi, importDrumProgram, addSampleFolder all
// take no argument and open a FileChooser). Only 5 chooser-free variants exist,
// all in ProjectIoController.
//
// So this is a deliberate, separate vocabulary over the controllers' parameterised
// methods. S2c keeps it from drifting from routes[].
//
// Rules this enforces:
//   1. A command never opens a dialog. If an operation only exists behind a
//      chooser, the parameterised variant must be added to the controller first.
//   2. A command never touches the audio device. Device-bound operations are the
//      app's, reached with --connect (S6), and are marked APP_ONLY by the caller.
//   3. Handlers return a juce::var and report failure by throwing; execute()
//      converts that into {ok, result|error} so no caller sees a cross-thread
//      exception.
//   4. Handlers are pure functions of their arguments and of the session state.
//      No wall-clock, no randomness, no thread interleaving in the result. This
//      is what makes agent-written work reproducible.

#include <JuceHeader.h>
#include <functional>
#include <map>
#include <vector>

namespace cs
{

struct CommandResult
{
    bool ok = false;
    juce::var result;
    juce::String error;

    static CommandResult success (juce::var result_ = juce::var())
    {
        CommandResult r;
        r.ok = true;
        r.result = std::move (result_);
        return r;
    }

    static CommandResult failure (juce::String error_)
    {
        CommandResult r;
        r.error = std::move (error_);
        return r;
    }

    juce::var toVar() const
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("ok", ok);
        if (ok)
            obj->setProperty ("result", result);
        else
            obj->setProperty ("error", error);
        return juce::var (obj);
    }
};

// Thrown by a handler to report a caller-visible failure.
struct CommandError
{
    juce::String message;
    explicit CommandError (juce::String m) : message (std::move (m)) {}
};

class HeadlessDispatcher
{
public:
    // A handler receives the raw params var and returns a result var. Throwing
    // CommandError reports a failure; any juce::throwUnless is left to the caller.
    using Handler = std::function<juce::var (const juce::var& params)>;

    struct Command
    {
        juce::String id;
        juce::String summary;
        // Human-readable parameter documentation, e.g.
        //   "path: destination .wav file (required)"
        // Empty means the command takes no parameters. An MCP bridge turns this
        // into the tool's parameter description, so a model knows what to pass.
        juce::String paramsDoc;
        Handler handler;
        // True when the command needs the live app (an audio device or the
        // transport). Such a command is refused by a headless server and marked
        // APP_ONLY by an MCP bridge.
        bool appOnly = false;
    };

    void add (juce::String id, juce::String summary, Handler handler, bool appOnly = false)
    {
        add (std::move (id), std::move (summary), {}, std::move (handler), appOnly);
    }

    void add (juce::String id,
              juce::String summary,
              juce::String paramsDoc,
              Handler handler,
              bool appOnly = false)
    {
        Command c;
        c.id = id;
        c.summary = std::move (summary);
        c.paramsDoc = std::move (paramsDoc);
        c.handler = std::move (handler);
        c.appOnly = appOnly;
        commands[id] = std::move (c);
    }

    bool has (const juce::String& id) const { return commands.count (id) > 0; }

    // Runs a command. appAvailable=false refuses an appOnly command, so a
    // headless server cannot silently swallow a device-dependent call.
    CommandResult execute (const juce::String& id, const juce::var& params, bool appAvailable = false) const
    {
        auto it = commands.find (id);
        if (it == commands.end())
            return CommandResult::failure ("unknown command: " + id);

        const Command& c = it->second;
        if (c.appOnly && ! appAvailable)
            return CommandResult::failure ("command '" + id + "' needs the running app "
                                          "(no audio device in a headless server)");

        try
        {
            return CommandResult::success (c.handler (params));
        }
        catch (const CommandError& e)
        {
            return CommandResult::failure (e.message);
        }
        catch (const std::exception& e)
        {
            return CommandResult::failure (juce::String ("command '") + id + "' threw: " + e.what());
        }
    }

        std::vector<juce::var> describeAll() const
    {
        std::vector<juce::var> out;
        for (const auto& [id, c] : commands)
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("id", id);
            obj->setProperty ("summary", c.summary);
            obj->setProperty ("paramsDoc", c.paramsDoc);
            obj->setProperty ("appOnly", c.appOnly);
            out.push_back (juce::var (obj));
        }
        return out;
    }

    int size() const { return (int) commands.size(); }

    // Runs `work` on the message thread and blocks until it finishes. Every
    // controller call goes through here: cs::PluginHost is guarded by a
    // CriticalSection and is not thread-safe (PluginHost.h:24-32), so no handler
    // may run on an arbitrary thread.
    //
    // A WaitableEvent rather than a spin, so a hung handler cannot burn a core,
    // and a handler that itself posts work cannot deadlock the waiter. Returns
    // false when it could not complete within the timeout.
    static bool runOnMessageThreadAndWait (std::function<void()> work, int timeoutMs = 30000)
    {
        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        {
            work();
            return true;
        }

        auto* done = new juce::WaitableEvent();
        std::exception_ptr failure;

        struct Callback : public juce::CallbackMessage
        {
            std::function<void()> fn;
            juce::WaitableEvent* done;
            std::exception_ptr* failure;
            Callback (std::function<void()> f, juce::WaitableEvent* d, std::exception_ptr* out)
                : fn (std::move (f)), done (d), failure (out) {}
            void messageCallback() override
            {
                try { fn(); }
                catch (...) { *failure = std::current_exception(); }
                done->signal();
            }
        };

        (new Callback (std::move (work), done, &failure))->post();

        if (! done->wait (timeoutMs))
            return false;   // leaked on purpose: the queued callback still owns it

        delete done;

        if (failure)
            std::rethrow_exception (failure);
        return true;
    }

private:
    std::map<juce::String, Command> commands;
};

} // namespace cs
