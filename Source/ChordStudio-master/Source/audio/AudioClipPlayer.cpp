#include "AudioClipPlayer.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        constexpr double kDeclickSamples = 64.0;
    }

    double clipFileSeconds (const AudioClipVoice& v, double beat, double realSecondsPerBeat) noexcept
    {
        const double spb = v.srcSecondsPerBeat > 0.0 ? v.srcSecondsPerBeat : realSecondsPerBeat;
        return v.fileScale * (v.offsetSeconds + (beat - v.startBeat) * spb);
    }

    int renderAudioClips (const AudioClipSet& set, const BeatSpan* spans, int numSpans,
                          double samplesPerBeat, double sampleRate,
                          juce::AudioBuffer<float>* out, bool* touched, int numChannels) noexcept
    {
        if (spans == nullptr || numSpans <= 0 || ! (samplesPerBeat > 0.0) || ! (sampleRate > 0.0))
            return 0;

        const double realSecondsPerBeat = samplesPerBeat / sampleRate;
        int missed = 0;

        for (int s = 0; s < numSpans; ++s)
        {
            const auto& span = spans[s];
            const int n = span.endSample - span.startSample;

            if (n <= 0)
                continue;

            const double spanStart = span.startBeat;
            const double spanEnd = spanStart + (double) n / samplesPerBeat;

            for (const auto& c : set.clips)
            {
                if (c.startBeat >= spanEnd)
                    break;   // sorted by start: nothing later can overlap

                const double clipEnd = c.startBeat + c.lengthBeats;

                if (clipEnd <= spanStart || c.file == nullptr || c.channel < 0 || c.channel >= numChannels)
                    continue;

                auto& dest = out[c.channel];

                if (dest.getNumSamples() < span.endSample || dest.getNumChannels() < 2)
                    continue;

                const auto& file = *c.file;
                const double fileRate = file.sampleRate;

                // File frames advanced per output sample.
                const double secondsPerBeatInFile = c.fileScale * (c.srcSecondsPerBeat > 0.0 ? c.srcSecondsPerBeat : realSecondsPerBeat);
                const double ratio = secondsPerBeatInFile * fileRate / samplesPerBeat;

                const int i0 = juce::jlimit (0, n, (int) std::ceil ((c.startBeat - spanStart) * samplesPerBeat - 1.0e-9));
                const int i1 = juce::jlimit (0, n, (int) std::ceil ((clipEnd - spanStart) * samplesPerBeat - 1.0e-9));

                if (i1 <= i0)
                    continue;

                // File position of the first covered sample. At the file's own
                // rate it is rounded to a whole frame so reads are exact copies.
                const double beatAt0 = spanStart + (double) i0 / samplesPerBeat;
                double pos0 = clipFileSeconds (c, beatAt0, realSecondsPerBeat) * fileRate;

                if (std::abs (ratio - 1.0) < 1.0e-9)
                    pos0 = std::round (pos0);

                const double fileEnd = (double) file.numFrames;
                const double lengthSamples = c.lengthBeats * samplesPerBeat;
                const double fadeIn = c.fadeInBeats * samplesPerBeat;
                const double fadeOut = c.fadeOutBeats * samplesPerBeat;
                const double startSampleInClip = (beatAt0 - c.startBeat) * samplesPerBeat;
                float* l = dest.getWritePointer (0, span.startSample);
                float* r = dest.getWritePointer (1, span.startSample);
                bool any = false;

                for (int i = i0; i < i1; ++i)
                {
                    const double k = (double) (i - i0);
                    const double pos = pos0 + k * ratio;

                    if (pos >= fileEnd)
                        break;

                    const double inClip = startSampleInClip + k;
                    const double toEnd = lengthSamples - inClip;
                    double g = c.gain;
                    g *= std::min (1.0, (inClip + 1.0) / kDeclickSamples);
                    g *= std::min (1.0, toEnd / kDeclickSamples);

                    if (fadeIn > 0.0 && inClip < fadeIn)
                        g *= inClip / fadeIn;

                    if (fadeOut > 0.0 && toEnd < fadeOut)
                        g *= std::max (0.0, toEnd / fadeOut);

                    if (span.rampIn > 0 && i < span.rampIn)
                        g *= (double) (i + 1) / (double) (span.rampIn + 1);

                    if (span.rampOut > 0 && n - i <= span.rampOut)
                        g *= (double) (n - i - 1) / (double) span.rampOut;

                    if (g <= 0.0 || pos < 0.0)
                        continue;

                    float fl = 0.0f, fr = 0.0f;

                    if (! file.read (pos, ratio, fl, fr))
                    {
                        ++missed;
                        continue;
                    }

                    l[i] += (float) (fl * g);
                    r[i] += (float) (fr * g);
                    any = true;
                }

                if (any && touched != nullptr)
                    touched[c.channel] = true;
            }
        }

        return missed;
    }

    std::vector<float> computeFilePeaks (const juce::File& file, int buckets, double& seconds)
    {
        seconds = 0.0;
        buckets = juce::jlimit (1, 1 << 16, buckets);
        std::vector<float> peaks ((size_t) buckets, 0.0f);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return {};

        const juce::int64 total = reader->lengthInSamples;
        seconds = (double) total / reader->sampleRate;
        const int channels = (int) juce::jmin (2u, reader->numChannels);
        juce::AudioBuffer<float> buf (channels, 65536);

        for (juce::int64 pos = 0; pos < total; pos += buf.getNumSamples())
        {
            const int n = (int) std::min<juce::int64> (buf.getNumSamples(), total - pos);
            reader->read (&buf, 0, n, pos, true, channels > 1);

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* d = buf.getReadPointer (ch);

                for (int i = 0; i < n; ++i)
                {
                    const auto b = (size_t) std::min<juce::int64> (buckets - 1, (pos + i) * buckets / total);
                    peaks[b] = std::max (peaks[b], std::abs (d[i]));
                }
            }
        }

        return peaks;
    }
}
