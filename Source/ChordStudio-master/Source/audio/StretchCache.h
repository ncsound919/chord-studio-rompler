#pragma once

#include <JuceHeader.h>
#include <functional>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace cs
{
    // Pitch-preserving time-stretched copies of timeline audio files, rendered
    // on a background thread (Signalsmith Stretch, streamed file to file) into
    // a disk cache, so a "Stretch" clip follows the song tempo and the audio
    // thread still only streams a plain file.
    class StretchCache : private juce::Thread
    {
    public:
        StretchCache();
        ~StretchCache() override;

        static juce::File defaultDirectory();
        void setDirectory (const juce::File& dir);   // before first use
        void setMaxBytes (juce::int64 bytes) { maxBytes = bytes; }

        // Message thread. `factor` = output length / input length (>1 slower).
        // Returns the rendered file when it exists, otherwise an empty File and
        // queues the render (a newer request for the same source replaces a
        // queued older one).
        juce::File request (const juce::String& sourcePath, double factor);
        // Called on the render thread after each finished render (the owner
        // hops to its own thread). Pass nullptr to stop callbacks.
        void setOnRendered (std::function<void()> callback);

        bool busy() const;
        // Renders (or finds) the stretched file now, on the calling thread
        // (offline bounce). Empty File on failure.
        juce::File renderNow (const juce::String& sourcePath, double factor);

        // Streams `in` through the stretcher into a 32-bit float WAV `out`
        // `factor` times as long. Any thread. False (and no `out`) on failure
        // or when `abort` returns true.
        static bool render (const juce::File& in, const juce::File& out, double factor,
                            const std::function<bool()>& abort, juce::String& error);

    private:
        struct Job { juce::String source; double factor = 1.0; juce::File target; };

        void run() override;
        juce::File targetFor (const juce::String& sourcePath, double factor);
        void trim();

        juce::File dir;
        juce::int64 maxBytes = (juce::int64) 8 * 1024 * 1024 * 1024;
        mutable juce::CriticalSection lock;
        std::vector<Job> queue;
        juce::String running;
        std::map<juce::String, juce::String> identities;   // "path|size|mtime" -> content key
        std::function<void()> onRendered;                    // under lock
    };
}
