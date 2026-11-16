#include "ClipStreamer.h"
#include "BandLimited.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        // (juce::jlimit<int64> drags juce_dsp's SIMD overloads into overload resolution.)
        inline juce::int64 clamp64 (juce::int64 lo, juce::int64 hi, juce::int64 v) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
    }

    // ---------------------------------------------------------------- StreamFile

    bool StreamFile::isChunkLoaded (int index) const noexcept
    {
        return index >= 0 && index < chunkCount && table[(size_t) index].load (std::memory_order_acquire) != nullptr;
    }

    bool StreamFile::read (double pos, double rate, float& left, float& right) const noexcept
    {
        left = right = 0.0f;

        if (! (pos >= 0.0) || pos >= (double) numFrames || chunkCount <= 0)
            return true;

        const auto ip = (juce::int64) pos;
        const int index = (int) (ip / kChunkFrames);

        if (index >= chunkCount)
            return true;

        const Chunk* c = table[(size_t) index].load (std::memory_order_acquire);

        if (c == nullptr)
            return false;

        const double local = pos - (double) ((juce::int64) index * kChunkFrames) + (double) kPad;
        const float* l = c->data[0];
        const float* r = numChannels > 1 ? c->data[1] : c->data[0];

        // Whole-sample reads at the file's own rate copy the sample (the sinc
        // kernel is not an identity at integer positions).
        if (std::abs (rate - 1.0) < 1.0e-9)
        {
            const double nearest = std::round (local);

            if (std::abs (local - nearest) < 1.0e-9)
            {
                const int i = juce::jlimit (0, kChunkStride - 1, (int) nearest);
                left = l[i];
                right = r[i];
                return true;
            }
        }

        const double scale = rate > 1.0 ? std::max (0.25, 1.0 / rate) : 1.0;
        left = bandlimited::readAt (l, kChunkStride, local, scale);
        right = numChannels > 1 ? bandlimited::readAt (r, kChunkStride, local, scale) : left;
        return true;
    }

    // ---------------------------------------------------------------- ClipStreamer

    ClipStreamer::ClipStreamer (RenderClock& renderClock, int pool)
        : juce::Thread ("ChordStudio clip streamer"), clock (renderClock), poolChunks (juce::jmax (8, pool))
    {
        formats.registerBasicFormats();
    }

    ClipStreamer::~ClipStreamer()
    {
        stopThread (4000);
    }

    void ClipStreamer::ensurePool()
    {
        if (! chunks.empty())
            return;

        // Allocated on first use, so a session with no audio clips pays nothing.
        poolMemory.assign ((size_t) poolChunks * 2 * StreamFile::kChunkStride, 0.0f);
        chunks.resize ((size_t) poolChunks);

        for (int i = 0; i < poolChunks; ++i)
        {
            auto& c = chunks[(size_t) i];
            c.data[0] = poolMemory.data() + (size_t) i * 2 * StreamFile::kChunkStride;
            c.data[1] = c.data[0] + StreamFile::kChunkStride;
            freeList.push_back (&c);
        }
    }

    StreamFilePtr ClipStreamer::open (const juce::String& path, juce::String& error)
    {
        const juce::ScopedLock sl (lock);
        const auto it = files.find (path);

        if (it != files.end())
            return it->second;

        const juce::File file (path);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0 || reader->numChannels < 1)
        {
            error = "cannot read audio file: " + file.getFileName();
            return nullptr;
        }

        auto f = std::make_shared<StreamFile>();
        f->path = path;
        f->sampleRate = reader->sampleRate;
        f->numFrames = reader->lengthInSamples;
        f->numChannels = (int) juce::jmin (2u, reader->numChannels);
        f->chunkCount = (int) ((f->numFrames + StreamFile::kChunkFrames - 1) / StreamFile::kChunkFrames);
        f->table = std::make_unique<std::atomic<StreamFile::Chunk*>[]> ((size_t) f->chunkCount);

        for (int i = 0; i < f->chunkCount; ++i)
            f->table[(size_t) i].store (nullptr);

        readers[f.get()] = std::move (reader);
        files[path] = f;
        return f;
    }

    StreamFilePtr ClipStreamer::openMemory (std::shared_ptr<const juce::AudioBuffer<float>> buffer, double rate)
    {
        if (buffer == nullptr || buffer->getNumSamples() <= 0 || buffer->getNumChannels() <= 0 || rate <= 0.0)
            return nullptr;

        auto f = std::make_shared<StreamFile>();
        f->sampleRate = rate;
        f->numFrames = buffer->getNumSamples();
        f->numChannels = juce::jmin (2, buffer->getNumChannels());
        f->chunkCount = (int) ((f->numFrames + StreamFile::kChunkFrames - 1) / StreamFile::kChunkFrames);
        f->table = std::make_unique<std::atomic<StreamFile::Chunk*>[]> ((size_t) f->chunkCount);

        for (int i = 0; i < f->chunkCount; ++i)
            f->table[(size_t) i].store (nullptr);

        f->memory = std::move (buffer);
        const juce::ScopedLock sl (lock);
        memoryFiles.push_back (f);
        return f;
    }

    void ClipStreamer::collectUnused()
    {
        const juce::ScopedLock sl (lock);

        for (auto it = files.begin(); it != files.end();)
        {
            if (it->second.use_count() == 1)
            {
                it->second->dead = true;
                dying.push_back (std::move (it->second));
                it = files.erase (it);
            }
            else
            {
                ++it;
            }
        }

        for (auto it = memoryFiles.begin(); it != memoryFiles.end();)
        {
            if (it->use_count() == 1)
            {
                (*it)->dead = true;
                dying.push_back (std::move (*it));
                it = memoryFiles.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    void ClipStreamer::setWantProvider (std::function<void (std::vector<StreamWant>&)> provider)
    {
        const juce::ScopedLock sl (lock);
        wantProvider = std::move (provider);
    }

    void ClipStreamer::retire (StreamFile::Chunk* c)
    {
        if (c->owner != nullptr && c->index >= 0 && c->index < c->owner->chunkCount)
            c->owner->table[(size_t) c->index].store (nullptr, std::memory_order_release);

        c->owner = nullptr;
        c->index = -1;
        inUse.erase (std::remove (inUse.begin(), inUse.end(), c), inUse.end());
        retired.push_back ({ c, clock.now() });
    }

    void ClipStreamer::reclaimRetired()
    {
        // +2 ticks: a block that loaded the pointer before it was cleared has
        // provably finished (see RtPublisher::collect).
        const bool rendering = clock.isRendering();
        const auto now = clock.now();

        for (auto it = retired.begin(); it != retired.end();)
        {
            if (! rendering || now >= it->second + 2)
            {
                freeList.push_back (it->first);
                it = retired.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    StreamFile::Chunk* ClipStreamer::allocate()
    {
        ensurePool();
        reclaimRetired();

        if (freeList.empty())
        {
            // Evict the least recently wanted chunk that this pass does not
            // need; it becomes reusable once the render is past it.
            StreamFile::Chunk* victim = nullptr;

            for (auto* c : inUse)
                if (c->lastWanted < pass && (victim == nullptr || c->lastWanted < victim->lastWanted))
                    victim = c;

            if (victim != nullptr)
                retire (victim);

            reclaimRetired();
        }

        if (freeList.empty())
            return nullptr;

        auto* c = freeList.back();
        freeList.pop_back();
        return c;
    }

    juce::AudioFormatReader* ClipStreamer::readerFor (StreamFile& file)
    {
        const auto it = readers.find (&file);

        if (it != readers.end())
            return it->second.get();

        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (juce::File (file.path)));
        auto* raw = r.get();

        if (raw != nullptr)
            readers[&file] = std::move (r);

        return raw;
    }

    bool ClipStreamer::loadChunk (StreamFile& file, int index)
    {
        if (index < 0 || index >= file.chunkCount || file.dead.load())
            return true;

        if (file.table[(size_t) index].load (std::memory_order_acquire) != nullptr)
            return true;

        auto* c = allocate();

        if (c == nullptr)
            return false;

        const juce::int64 start = (juce::int64) index * StreamFile::kChunkFrames - StreamFile::kPad;
        const int count = StreamFile::kChunkStride;
        juce::FloatVectorOperations::clear (c->data[0], count);
        juce::FloatVectorOperations::clear (c->data[1], count);

        // Only the part inside the file is read; padding past either end is 0.
        const juce::int64 from = std::max<juce::int64> (0, start);
        const juce::int64 to = std::min<juce::int64> (file.numFrames, start + count);
        const int skip = (int) (from - start);
        const int n = (int) std::max<juce::int64> (0, to - from);

        if (n > 0)
        {
            if (file.memory != nullptr)
            {
                for (int ch = 0; ch < file.numChannels; ++ch)
                    juce::FloatVectorOperations::copy (c->data[ch] + skip, file.memory->getReadPointer (ch, (int) from), n);
            }
            else if (auto* reader = readerFor (file))
            {
                float* dest[2] = { c->data[0] + skip, c->data[1] + skip };
                reader->read (dest, file.numChannels, from, n);
            }
        }

        c->owner = &file;
        c->index = index;
        c->lastWanted = pass;
        inUse.push_back (c);
        file.table[(size_t) index].store (c, std::memory_order_release);
        return true;
    }

    bool ClipStreamer::prefetchSync (StreamFile& file, juce::int64 firstFrame, juce::int64 endFrame)
    {
        const juce::ScopedLock sl (lock);
        const int a = (int) clamp64 (0, file.chunkCount, firstFrame / StreamFile::kChunkFrames);
        const int b = (int) clamp64 (0, file.chunkCount, (endFrame + StreamFile::kChunkFrames - 1) / StreamFile::kChunkFrames);
        bool ok = true;
        ++pass;

        for (int i = a; i < b; ++i)
        {
            if (auto* c = file.table[(size_t) i].load (std::memory_order_acquire))
                c->lastWanted = pass;
            else
                ok = loadChunk (file, i) && ok;
        }

        return ok;
    }

    void ClipStreamer::serviceOnce()
    {
        std::function<void (std::vector<StreamWant>&)> provider;

        {
            const juce::ScopedLock sl (lock);

            // Files nothing uses any more: their chunks go back to the pool.
            for (auto& f : dying)
            {
                for (auto* c : std::vector<StreamFile::Chunk*> (inUse))
                    if (c->owner == f.get())
                        retire (c);

                readers.erase (f.get());
            }

            dying.clear();
            provider = wantProvider;
        }

        // Outside the lock: the provider takes the engine's lock, and the
        // engine calls open() while holding it.
        wants.clear();

        if (provider)
            provider (wants);

        const juce::ScopedLock sl (lock);
        ++pass;

        // Mark everything wanted first, so loading the first range cannot
        // evict a chunk a later range needs.
        for (const auto& w : wants)
        {
            if (w.file == nullptr || w.file->dead.load())
                continue;

            const int a = (int) clamp64 (0, w.file->chunkCount, w.firstFrame / StreamFile::kChunkFrames);
            const int b = (int) clamp64 (0, w.file->chunkCount, (w.endFrame + StreamFile::kChunkFrames - 1) / StreamFile::kChunkFrames);

            for (int i = a; i < b; ++i)
                if (auto* c = w.file->table[(size_t) i].load (std::memory_order_acquire))
                    c->lastWanted = pass;
        }

        int budget = 24;   // chunks per pass (~0.7 s of audio each); the rest next pass

        for (const auto& w : wants)
        {
            if (w.file == nullptr || w.file->dead.load())
                continue;

            const int a = (int) clamp64 (0, w.file->chunkCount, w.firstFrame / StreamFile::kChunkFrames);
            const int b = (int) clamp64 (0, w.file->chunkCount, (w.endFrame + StreamFile::kChunkFrames - 1) / StreamFile::kChunkFrames);

            for (int i = a; i < b && budget > 0; ++i)
                if (! w.file->isChunkLoaded (i))
                {
                    if (! loadChunk (*w.file, i))
                        return;   // pool full of wanted chunks: try again next pass

                    --budget;
                }
        }
    }

    int ClipStreamer::freeChunks() const
    {
        const juce::ScopedLock sl (lock);
        return chunks.empty() ? poolChunks : (int) freeList.size();
    }

    void ClipStreamer::run()
    {
        while (! threadShouldExit())
        {
            serviceOnce();
            wait (8);
        }
    }
}
