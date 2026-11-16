#pragma once

#include "ClipStreamer.h"
#include <JuceHeader.h>
#include <vector>

namespace cs
{
    // A timeline audio clip, ready for the audio thread. Its file streams from
    // disk (ClipStreamer); rendering never touches the disk or allocates.
    //
    // Song beat b plays file second
    //     fileScale * (offsetSeconds + (b - startBeat) * srcSecondsPerBeat)
    // where srcSecondsPerBeat is 60 / the clip's source tempo for a warped
    // clip, or 0 for "real time" (60 / the song tempo at render), and
    // fileScale is the stretched file's length factor (1 for the original).
    struct AudioClipVoice
    {
        int channel = 0;
        double startBeat = 0.0;
        double lengthBeats = 0.0;
        double offsetSeconds = 0.0;
        double srcSecondsPerBeat = 0.0;
        double fileScale = 1.0;
        float gain = 1.0f;
        double fadeInBeats = 0.0;
        double fadeOutBeats = 0.0;
        StreamFilePtr file;   // never null in a published set
    };

    struct AudioClipSet
    {
        std::vector<AudioClipVoice> clips;   // earliest first
    };

    // Samples [startSample, endSample) of a block play song beats from
    // startBeat on. rampIn/rampOut fade every clip in/out over that many
    // samples at the span's edges (play start, stop, locate, loop wrap).
    struct BeatSpan
    {
        int startSample = 0;
        int endSample = 0;
        double startBeat = 0.0;
        int rampIn = 0;
        int rampOut = 0;
    };

    // Seconds into the file that song beat `beat` plays (see AudioClipVoice).
    double clipFileSeconds (const AudioClipVoice& v, double beat, double realSecondsPerBeat) noexcept;

    // Adds every clip that sounds in `spans` into out[clip.channel] (stereo,
    // at least endSample long) and sets touched[clip.channel]. Clip edges get
    // a short declick on top of the clip's fades. Audio thread safe. Returns
    // the number of samples that hit a chunk not yet streamed in (played as
    // silence).
    int renderAudioClips (const AudioClipSet& set, const BeatSpan* spans, int numSpans,
                          double samplesPerBeat, double sampleRate,
                          juce::AudioBuffer<float>* out, bool* touched, int numChannels) noexcept;

    // Max |sample| per bucket over the whole file, read sequentially from
    // disk. Any thread but audio; can take a while for a long file.
    std::vector<float> computeFilePeaks (const juce::File& file, int buckets, double& seconds);
}
