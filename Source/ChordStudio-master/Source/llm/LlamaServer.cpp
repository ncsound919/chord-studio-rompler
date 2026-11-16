#include "LlamaServer.h"

#include <utility>

namespace cs
{
namespace
{
    juce::String readEnv (const char* key)
    {
        return juce::SystemStats::getEnvironmentVariable (key, {}).trim();
    }

    juce::String resolveExecutable (const juce::String& nameOrPath)
    {
        if (nameOrPath.isEmpty())
            return {};

        const juce::File asFile (nameOrPath);

        if (nameOrPath.containsAnyOf ("\\/:") && asFile.existsAsFile())
            return asFile.getFullPathName();

        const juce::String exe = nameOrPath.containsChar ('.') ? nameOrPath
                                                               : nameOrPath + ".exe";

        // Next to the running app.
        const auto beside = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                .getParentDirectory()
                                .getChildFile (exe);

        if (beside.existsAsFile())
            return beside.getFullPathName();

        // WinGet packages (llama.cpp installs to a versioned package folder).
        const auto localAppData = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
        const auto winGetPackages = localAppData.getChildFile ("Microsoft")
                                                 .getChildFile ("WinGet")
                                                 .getChildFile ("Packages");

        if (winGetPackages.isDirectory())
        {
            for (const auto& dir : winGetPackages.findChildFiles (juce::File::findDirectories,
                                                                  false,
                                                                  "ggml.llamacpp*"))
            {
                const auto candidate = dir.getChildFile (exe);

                if (candidate.existsAsFile())
                    return candidate.getFullPathName();
            }
        }

        // PATH.
        for (const auto& dir : juce::StringArray::fromTokens (readEnv ("PATH"), ";", "\""))
        {
            const auto candidate = juce::File (dir).getChildFile (exe);

            if (candidate.existsAsFile())
                return candidate.getFullPathName();
        }

        return {};
    }

    juce::String findMiniCpmModel()
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                             .getChildFile ("models");

        if (! dir.isDirectory())
            return {};

        const auto ggufs = dir.findChildFiles (juce::File::findFiles, false, "*.gguf");

        // Prefer an exact filename, then anything containing "minicpm".
        for (const auto& f : ggufs)
            if (f.getFileName().equalsIgnoreCase ("MiniCPM5-2B-Q4_K_M.gguf"))
                return f.getFullPathName();

        for (const auto& f : ggufs)
            if (f.getFileName().containsIgnoreCase ("minicpm"))
                return f.getFullPathName();

        return {};
    }

    juce::String httpGet (const juce::String& urlString, int timeoutMs, int* statusOut)
    {
        juce::URL url (urlString);
        int status = 0;

        auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                           .withHttpRequestCmd ("GET")
                           .withConnectionTimeoutMs (timeoutMs)
                           .withStatusCode (&status)
                           .withNumRedirectsToFollow (0);

        auto stream = url.createInputStream (options);

        if (stream == nullptr)
        {
            if (statusOut != nullptr)
                *statusOut = 0;

            return {};
        }

        const auto body = stream->readEntireStreamAsString();

        if (statusOut != nullptr)
            *statusOut = status;

        return body;
    }
}

LlamaServer::LlamaServer() : cfg (discover()) {}

LlamaServer::LlamaServer (Config config) : cfg (std::move (config)) {}

LlamaServer::~LlamaServer()
{
    stop();
}

LlamaServer::Config LlamaServer::discover()
{
    Config c;

    c.enabled = readEnv ("CHORDSTUDIO_LLM_ENABLED") != "0";

    const auto port = readEnv ("CHORDSTUDIO_LLM_PORT");

    if (port.containsOnly ("0123456789"))
        c.port = juce::jlimit (1, 65535, port.getIntValue());

    const auto ctx = readEnv ("CHORDSTUDIO_LLM_CTX");

    if (ctx.containsOnly ("0123456789"))
        c.contextSize = juce::jlimit (512, 32768, ctx.getIntValue());

    const auto gpu = readEnv ("CHORDSTUDIO_LLM_GPULAYERS");

    if (gpu.containsOnly ("-0123456789"))
        c.gpuLayers = gpu.getIntValue();

    c.serverExe = resolveExecutable (readEnv ("CHORDSTUDIO_LLAMA_SERVER").isNotEmpty()
                                         ? readEnv ("CHORDSTUDIO_LLAMA_SERVER")
                                         : juce::String ("llama-server"));

    c.modelPath = readEnv ("CHORDSTUDIO_LLM_MODEL");

    if (c.modelPath.isEmpty())
        c.modelPath = findMiniCpmModel();
    else if (! juce::File (c.modelPath).existsAsFile())
        c.modelPath = findMiniCpmModel();

    return c;
}

bool LlamaServer::isConfigured() const
{
    return configError().isEmpty();
}

juce::String LlamaServer::configError() const
{
    if (! cfg.enabled)
        return "disabled (CHORDSTUDIO_LLM_ENABLED=0)";

    if (cfg.serverExe.isEmpty())
        return "llama-server not found - set CHORDSTUDIO_LLAMA_SERVER";

    if (! juce::File (cfg.serverExe).existsAsFile())
        return "llama-server not found at " + cfg.serverExe;

    if (cfg.modelPath.isEmpty())
        return "MiniCPM model not found - set CHORDSTUDIO_LLM_MODEL";

    if (! juce::File (cfg.modelPath).existsAsFile())
        return "model not found at " + cfg.modelPath;

    return {};
}

juce::String LlamaServer::modelName() const
{
    if (cfg.modelPath.isEmpty())
        return {};

    return juce::File (cfg.modelPath).getFileNameWithoutExtension();
}

juce::String LlamaServer::baseUrl() const
{
    return "http://127.0.0.1:" + juce::String (cfg.port);
}

juce::String LlamaServer::healthUrl() const
{
    return baseUrl() + "/health";
}

bool LlamaServer::probeHealth()
{
    // Anything can be listening on this port. A bare 2xx from /health is not
    // enough to start posting prompts at it, so require the response to look
    // like llama.cpp's health payload before adopting the server.
    int status = 0;
    const auto body = httpGet (healthUrl(), 1500, &status);

    if (status < 200 || status >= 300)
        return false;

    return body.containsIgnoreCase ("status")
        || body.containsIgnoreCase ("slots")
        || body.containsIgnoreCase ("ok");
}

bool LlamaServer::spawnIfNeeded (juce::String& errorOut)
{
    const juce::ScopedLock sl (startLock);

    if (process.isRunning())
        return true;

    juce::StringArray args;
    args.add (cfg.serverExe);
    args.add ("-m");
    args.add (cfg.modelPath);
    args.add ("--host");
    args.add ("127.0.0.1");
    args.add ("--port");
    args.add (juce::String (cfg.port));
    args.add ("-c");
    args.add (juce::String (cfg.contextSize));

    if (cfg.gpuLayers >= 0)
    {
        args.add ("-ngl");
        args.add (juce::String (cfg.gpuLayers));
    }

    // No pipe redirection: nobody drains the child's stdout, so requesting a
    // stream would eventually deadlock the server once the pipe buffer fills.
    if (! process.start (args, 0))
    {
        errorOut = "failed to launch " + cfg.serverExe;
        return false;
    }

    healthy = false;
    started = true;
    return true;
}

bool LlamaServer::ensureReady (int timeoutMs, juce::String& errorOut)
{
    errorOut.clear();

    if (shuttingDown.load())
    {
        errorOut = "shutting down";
        return false;
    }

    if (! isConfigured())
    {
        errorOut = configError();
        return false;
    }

    // An externally started server on the same port is fine; adopt it.
    if (probeHealth())
    {
        healthy = true;
        return true;
    }

    if (healthy.load() && process.isRunning())
        return true;

    healthy = false;

    if (! spawnIfNeeded (errorOut))
    {
        healthy = false;
        return false;
    }

    const auto deadline = juce::Time::getMillisecondCounter()
                              + (juce::uint32) juce::jmax (0, timeoutMs);

    while (juce::Time::getMillisecondCounter() < deadline)
    {
        if (shuttingDown.load())
        {
            errorOut = "shutting down";
            return false;
        }

        if (! process.isRunning())
        {
            errorOut = "llama-server exited early (code "
                           + juce::String (process.getExitCode()) + ")";
            started = false;
            healthy = false;
            return false;
        }

        if (probeHealth())
        {
            healthy = true;
            return true;
        }

        juce::Thread::sleep (300);
    }

    healthy = false;
    errorOut = "timed out waiting for llama-server on port " + juce::String (cfg.port);
    return false;
}

void LlamaServer::stop()
{
    shuttingDown = true;
    healthy = false;

    const juce::ScopedLock sl (startLock);

    if (process.isRunning())
        process.kill();

    started = false;
}
}
