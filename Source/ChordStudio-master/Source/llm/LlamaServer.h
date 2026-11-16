#pragma once

#include <JuceHeader.h>
#include <atomic>

namespace cs
{
    /**
        Owns a local llama.cpp server process (llama-server) serving the MiniCPM
        GGUF over its OpenAI-compatible HTTP API.

        Discovery order (all overridable via environment variables):
          - executable: CHORDSTUDIO_LLAMA_SERVER, else a "llama-server(.exe)"
            found next to this app, in the WinGet package dir, or on PATH.
          - model:      CHORDSTUDIO_LLM_MODEL, else the first MiniCPM *.gguf in
                        ~/models.
          - port:       CHORDSTUDIO_LLM_PORT (default 11434, the conventional
                        local MiniCPM endpoint; if a server is already healthy
                        there it is reused rather than spawning a second one).
          - set CHORDSTUDIO_LLM_ENABLED=0 to disable the integration entirely.
    */
    class LlamaServer
    {
    public:
        struct Config
        {
            juce::String serverExe;
            juce::String modelPath;
            int port = 11434;
            int contextSize = 4096;
            int gpuLayers = 99;   // offload everything; llama.cpp ignores it on CPU-only builds
            bool enabled = true;
        };

        LlamaServer();
        explicit LlamaServer (Config config);
        ~LlamaServer();

        static Config discover();

        bool isConfigured() const;
        juce::String configError() const;
        juce::String modelName() const;
        const Config& config() const noexcept { return cfg; }

        juce::String baseUrl() const;
        juce::String healthUrl() const;

        /** Blocking. Spawns the server if needed and waits until /health responds
            or the timeout expires. Safe to call from a background thread; do not
            call it from the message thread. */
        bool ensureReady (int timeoutMs, juce::String& errorOut);

        bool isHealthy() const noexcept { return healthy.load(); }

        /** Kills the process if this object launched it. Idempotent. */
        void stop();

    private:
        bool spawnIfNeeded (juce::String& errorOut);
        bool probeHealth();

        Config cfg;
        juce::CriticalSection startLock;
        juce::ChildProcess process;
        std::atomic<bool> healthy { false };
        std::atomic<bool> started { false };
        std::atomic<bool> shuttingDown { false };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LlamaServer)
    };
}
