#pragma once

#include <JuceHeader.h>
#include "RtPublisher.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace cs
{
    // One audio file played by timeline clips, read from disk in fixed chunks.
    //
    // The audio thread never touches the disk: it looks a chunk up in an
    // atomic table and reads it, or plays silence (an underrun) when the
    // streamer's thread has not loaded it yet. Chunks are padded with their
    // neighbours' samples so the band-limited reader never straddles two.
    class StreamFile
    {
    public:
        static constexpr int kChunkFrames = 32768;
        static constexpr int kPad = 128;   // >= the widest kernel (24 taps / 0.25 scale = 96)
        static constexpr int kChunkStride = kChunkFrames + 2 * kPad;

        struct Chunk
        {
            float* data[2] = { nullptr, nullptr };   // pool memory, kChunkStride frames each
            StreamFile* owner = nullptr;
            int index = -1;
            std::uint64_t lastWanted = 0;
        };

        juce::String path;              // empty for an in-memory source
        double sampleRate = 44100.0;
        juce::int64 numFrames = 0;
        int numChannels = 0;

        double lengthSeconds() const noexcept { return sampleRate > 0.0 ? (double) numFrames / sampleRate : 0.0; }
        int numChunks() const noexcept { return chunkCount; }

        // --- audio thread ---
        // Reads a stereo frame at file position `pos` (frames) advancing `rate`
        // file frames per output sample. Outside the file: silence, true.
        // Not loaded yet: silence, false.
        bool read (double pos, double rate, float& left, float& right) const noexcept;
        bool isChunkLoaded (int index) const noexcept;

        std::atomic<int> underruns { 0 };

    private:
        friend class ClipStreamer;
        int chunkCount = 0;
        std::unique_ptr<std::atomic<Chunk*>[]> table;
        std::shared_ptr<const juce::AudioBuffer<float>> memory;   // tests / in-memory sources
        std::atomic<bool> dead { false };
    };

    using StreamFilePtr = std::shared_ptr<StreamFile>;

    // A file-frame range a clip will need soon, most urgent first.
    struct StreamWant
    {
        StreamFile* file = nullptr;
        juce::int64 firstFrame = 0;
        juce::int64 endFrame = 0;   // exclusive
    };

    // Loads chunks of open files into a fixed pool on its own thread, ahead of
    // the playhead (the engine supplies the wanted ranges), and frees chunks
    // the render can no longer reach (RenderClock, as RtPublisher does).
    class ClipStreamer : private juce::Thread
    {
    public:
        explicit ClipStreamer (RenderClock& clock, int poolChunks = 320);
        ~ClipStreamer() override;

        // Message thread: opens the file's header (no audio is decoded) and
        // shares one handle per path. Null + error when it cannot be read.
        StreamFilePtr open (const juce::String& path, juce::String& error);
        // An in-memory source (tests, generated audio).
        StreamFilePtr openMemory (std::shared_ptr<const juce::AudioBuffer<float>> buffer, double rate);
        // Message thread: drops handles nothing outside the streamer still
        // holds; their chunks go back to the pool once the render is past them.
        void collectUnused();

        // Supplies the wanted ranges each service pass (called on the
        // streamer's thread; must not block on the audio thread).
        void setWantProvider (std::function<void (std::vector<StreamWant>&)> provider);

        void startStreaming() { startThread (juce::Thread::Priority::high); }
        void stopStreaming() { stopThread (2000); }

        // Any thread but audio: loads every chunk of [firstFrame, endFrame)
        // now (offline bounce, tests). Returns false if the pool ran out.
        bool prefetchSync (StreamFile& file, juce::int64 firstFrame, juce::int64 endFrame);

        // One service pass (the thread's loop body); exposed for tests.
        void serviceOnce();

        int freeChunks() const;
        int poolSize() const noexcept { return poolChunks; }

    private:
        void run() override;
        void ensurePool();
        StreamFile::Chunk* allocate();
        bool loadChunk (StreamFile& file, int index);
        void retire (StreamFile::Chunk* c);
        void reclaimRetired();
        juce::AudioFormatReader* readerFor (StreamFile& file);

        RenderClock& clock;
        const int poolChunks;
        std::vector<float> poolMemory;
        std::vector<StreamFile::Chunk> chunks;
        std::vector<StreamFile::Chunk*> freeList;
        std::vector<StreamFile::Chunk*> inUse;
        std::vector<std::pair<StreamFile::Chunk*, std::uint64_t>> retired;
        std::uint64_t pass = 1;

        mutable juce::CriticalSection lock;          // files, pool, readers (never the audio thread)
        juce::AudioFormatManager formats;
        std::map<juce::String, StreamFilePtr> files;
        std::vector<StreamFilePtr> memoryFiles;
        std::vector<StreamFilePtr> dying;
        std::map<StreamFile*, std::unique_ptr<juce::AudioFormatReader>> readers;
        std::function<void (std::vector<StreamWant>&)> wantProvider;
        std::vector<StreamWant> wants;
    };
}
