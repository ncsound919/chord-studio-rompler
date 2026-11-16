#include "StretchCache.h"

#if defined(_MSC_VER)
 #pragma warning(push, 0)
#endif
#include "third_party/signalsmith-stretch.h"
#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>

namespace cs
{
    StretchCache::StretchCache() : juce::Thread ("ChordStudio stretch") {}

    StretchCache::~StretchCache()
    {
        setOnRendered (nullptr);
        stopThread (10000);
    }

    juce::File StretchCache::defaultDirectory()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("Chord Studio").getChildFile ("Stretch Cache");
    }

    void StretchCache::setDirectory (const juce::File& d)
    {
        const juce::ScopedLock sl (lock);
        dir = d;
    }

    juce::File StretchCache::targetFor (const juce::String& sourcePath, double factor)
    {
        // Keyed by content, not path: saving a project copies its audio into
        // the project folder, and that copy must not need a fresh render.
        const juce::File src (sourcePath);
        const auto stamp = sourcePath + "|" + juce::String (src.getSize()) + "|" + juce::String (src.getLastModificationTime().toMilliseconds());
        auto& key = identities[stamp];

        if (key.isEmpty())
        {
            juce::MemoryBlock head;
            juce::FileInputStream in (src);

            if (in.openedOk())
                in.readIntoMemoryBlock (head, 256 * 1024);

            key = juce::String::toHexString ((juce::int64) juce::DefaultHashFunctions::generateHash (
                      juce::String::toHexString (head.getData(), (int) head.getSize(), 0), 0x7fffffff))
                  + "-" + juce::String (src.getSize()) + "-" + src.getFileNameWithoutExtension().retainCharacters (
                      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_").substring (0, 40);
        }

        const auto f = juce::String ((int) std::lround (factor * 100000.0));
        return (dir == juce::File() ? defaultDirectory() : dir).getChildFile (key + "-x" + f + ".wav");
    }

    juce::File StretchCache::request (const juce::String& sourcePath, double factor)
    {
        const juce::ScopedLock sl (lock);
        const auto target = targetFor (sourcePath, factor);

        if (target.existsAsFile())
        {
            target.setLastAccessTime (juce::Time::getCurrentTime());
            return target;
        }

        if (running == target.getFullPathName())
            return {};

        queue.erase (std::remove_if (queue.begin(), queue.end(),
                                     [&] (const Job& j) { return j.source == sourcePath; }),
                     queue.end());
        queue.push_back ({ sourcePath, factor, target });

        if (! isThreadRunning())
            startThread (juce::Thread::Priority::low);

        notify();
        return {};
    }

    juce::File StretchCache::renderNow (const juce::String& sourcePath, double factor)
    {
        juce::File target;

        {
            const juce::ScopedLock sl (lock);
            target = targetFor (sourcePath, factor);

            if (target.existsAsFile())
                return target;

            queue.erase (std::remove_if (queue.begin(), queue.end(),
                                         [&] (const Job& j) { return j.target == target; }),
                         queue.end());
        }

        // A background render of the same file may be running: use a temp
        // name of our own and keep whichever lands first.
        target.getParentDirectory().createDirectory();
        const auto temp = target.getSiblingFile (target.getFileNameWithoutExtension() + "-" + juce::Uuid().toString() + ".part");
        juce::String error;

        if (render (juce::File (sourcePath), temp, factor, {}, error) && ! target.existsAsFile())
            temp.moveFileTo (target);

        temp.deleteFile();
        return target.existsAsFile() ? target : juce::File();
    }

    void StretchCache::setOnRendered (std::function<void()> callback)
    {
        const juce::ScopedLock sl (lock);
        onRendered = std::move (callback);
    }

    bool StretchCache::busy() const
    {
        const juce::ScopedLock sl (lock);
        return ! queue.empty() || running.isNotEmpty();
    }

    void StretchCache::run()
    {
        while (! threadShouldExit())
        {
            Job job;

            {
                const juce::ScopedLock sl (lock);

                if (queue.empty())
                {
                    running.clear();
                }
                else
                {
                    job = queue.front();
                    queue.erase (queue.begin());
                    running = job.target.getFullPathName();
                }
            }

            if (job.source.isEmpty())
            {
                wait (500);
                continue;
            }

            job.target.getParentDirectory().createDirectory();
            const auto temp = job.target.getSiblingFile (job.target.getFileNameWithoutExtension() + ".part");
            juce::String error;
            const bool ok = render (juce::File (job.source), temp, job.factor,
                                    [this] { return threadShouldExit(); }, error)
                            && temp.moveFileTo (job.target);
            temp.deleteFile();

            {
                const juce::ScopedLock sl (lock);
                running.clear();
            }

            if (ok)
            {
                trim();
                std::function<void()> callback;

                {
                    const juce::ScopedLock sl (lock);
                    callback = onRendered;
                }

                if (callback)
                    callback();
            }
        }
    }

    void StretchCache::trim()
    {
        juce::File d;

        {
            const juce::ScopedLock sl (lock);
            d = dir == juce::File() ? defaultDirectory() : dir;
        }

        auto all = d.findChildFiles (juce::File::findFiles, false, "*.wav");
        juce::int64 total = 0;

        for (const auto& f : all)
            total += f.getSize();

        if (total <= maxBytes)
            return;

        std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getLastAccessTime() < b.getLastAccessTime(); });

        for (const auto& f : all)
        {
            if (total <= maxBytes)
                break;

            total -= f.getSize();
            f.deleteFile();
        }
    }

    bool StretchCache::render (const juce::File& in, const juce::File& out, double factor,
                               const std::function<bool()>& abort, juce::String& error)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (in));

        if (reader == nullptr || reader->lengthInSamples <= 0 || ! (factor > 0.0) || ! std::isfinite (factor))
        {
            error = "cannot read " + in.getFileName();
            return false;
        }

        factor = juce::jlimit (0.25, 4.0, factor);
        const int channels = (int) juce::jmin (2u, reader->numChannels);
        const double sr = reader->sampleRate;
        const juce::int64 inTotal = reader->lengthInSamples;
        const juce::int64 outTotal = std::max<juce::int64> (1, (juce::int64) std::llround ((double) inTotal * factor));
        const double rate = (double) inTotal / (double) outTotal;   // input per output

        out.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (out.createOutputStream().release());

        if (stream == nullptr)
        {
            error = "cannot write " + out.getFullPathName();
            return false;
        }

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                       .withSampleRate (sr)
                                                       .withNumChannels (channels)
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));

        if (writer == nullptr)
        {
            error = "cannot create " + out.getFileName();
            return false;
        }

        signalsmith::stretch::SignalsmithStretch<float> stretcher;
        stretcher.presetDefault (channels, (float) sr);
        const int seekLength = stretcher.outputSeekLength ((float) rate);

        auto fail = [&] (const juce::String& why)
        {
            writer.reset();
            out.deleteFile();
            error = why;
            return false;
        };

        // Too short to stretch: resample the whole (short) file instead.
        if (inTotal < (juce::int64) seekLength + 1024)
        {
            juce::AudioBuffer<float> src (channels, (int) inTotal), dst (channels, (int) outTotal);
            reader->read (&src, 0, (int) inTotal, 0, true, channels > 1);

            for (int ch = 0; ch < channels; ++ch)
                for (int i = 0; i < (int) outTotal; ++i)
                {
                    const double pos = (double) i * rate;
                    const int i0 = juce::jlimit (0, (int) inTotal - 1, (int) pos);
                    const int i1 = juce::jlimit (0, (int) inTotal - 1, i0 + 1);
                    const float f = (float) (pos - (double) i0);
                    dst.setSample (ch, i, src.getSample (ch, i0) * (1.0f - f) + src.getSample (ch, i1) * f);
                }

            return writer->writeFromAudioSampleBuffer (dst, 0, (int) outTotal) ? true : fail ("write failed");
        }

        // The streaming equivalent of SignalsmithStretch::exact(): prime with
        // outputSeek so the output starts on the first input sample, stream the
        // middle, then flush the tail, so the result is exactly outTotal long
        // and aligned (process() alone leaves ~100-160 ms of latency).
        juce::AudioBuffer<float> inBuf (channels, juce::jmax (seekLength, 16384));
        reader->read (&inBuf, 0, seekLength, 0, true, channels > 1);
        stretcher.outputSeek (inBuf.getArrayOfReadPointers(), seekLength);

        const juce::int64 outputIndex = outTotal - (juce::int64) ((double) seekLength / rate);
        const juce::int64 middleIn = inTotal - seekLength;
        juce::int64 inDone = 0, outDone = 0;
        juce::AudioBuffer<float> outBuf (channels, 8192);

        while (inDone < middleIn)
        {
            if (abort && abort())
                return fail ("cancelled");

            const int k = (int) std::min<juce::int64> (16384, middleIn - inDone);
            reader->read (&inBuf, 0, k, seekLength + inDone, true, channels > 1);
            inDone += k;
            const juce::int64 target = std::max<juce::int64> (0, (juce::int64) std::llround ((double) inDone / (double) middleIn * (double) outputIndex));
            const int produce = (int) std::max<juce::int64> (0, target - outDone);

            if (outBuf.getNumSamples() < produce)
                outBuf.setSize (channels, produce, false, false, true);

            stretcher.process (inBuf.getArrayOfReadPointers(), k, outBuf.getArrayOfWritePointers(), produce);

            if (produce > 0 && ! writer->writeFromAudioSampleBuffer (outBuf, 0, produce))
                return fail ("write failed");

            outDone += produce;
        }

        const int tail = (int) std::max<juce::int64> (0, outTotal - outDone);

        if (tail > 0)
        {
            outBuf.setSize (channels, tail, false, false, true);
            stretcher.flush (outBuf.getArrayOfWritePointers(), tail, (float) rate);

            if (! writer->writeFromAudioSampleBuffer (outBuf, 0, tail))
                return fail ("write failed");
        }

        writer.reset();
        return true;
    }
}
