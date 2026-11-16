#pragma once

#include <JuceHeader.h>

#include <vector>

namespace cs::automix
{
    // ------------------------------------------------------------------------
    // Stem capture: what the host hands the TypeScript engine (packages/automix)
    // so it can analyse the song. The engine runs in the WebView, so every stem
    // crosses the bridge as a string; mono 16-bit at a reduced rate keeps a
    // 30 s stem near 1.9 MB of base64 instead of ~17 MB of stereo float.

    struct StemPcm
    {
        juce::String pcm16Base64;   // interleaved (mono) signed 16-bit LE, RFC 4648 base64
        int frames = 0;
        double sampleRate = 0.0;
        float peak = 0.0f;          // of the encoded signal, 0..1 (0 = silent stem)
    };

    // Downmixes `audio` to mono, low-passes below the new Nyquist (so the
    // engine's de-esser / masking analysis does not see aliased highs),
    // resamples from `sourceRate` to `targetRate`, keeps at most `maxFrames`
    // output frames, and encodes 16-bit with clipping. Pure; any thread.
    StemPcm encodeStemForAutomix (const juce::AudioBuffer<float>& audio, double sourceRate,
                                  double targetRate, int maxFrames);

    // Mono downmix + anti-aliased resample (the first half of
    // encodeStemForAutomix), as float. Pure; any thread.
    std::vector<float> monoAtRate (const juce::AudioBuffer<float>& audio, double sourceRate, double targetRate);

    // Streaming form of monoAtRate: push a whole song in blocks, keeping only
    // the filter/interpolator state between them, so a capture never holds a
    // song-length buffer. Output is appended to `out`.
    class MonoStreamResampler
    {
    public:
        MonoStreamResampler (double sourceRate, double targetRate);
        void push (const juce::AudioBuffer<float>& block, int numSamples, std::vector<float>& out);
        // Flushes what is left (the last ~2 input samples) at the end of the stream.
        void finish (std::vector<float>& out);

    private:
        double ratio;
        bool filtering;
        juce::IIRFilter lp1, lp2;
        juce::LagrangeInterpolator interp;
        std::vector<float> pending;
    };

    // 16-bit base64 of a mono float lane (the second half of encodeStemForAutomix).
    StemPcm encodeMonoPcm16 (const float* mono, int frames, double sampleRate);

    // ------------------------------------------------------------------------
    // Representative excerpts. An automixer "performs best when it has heard
    // the entire session", but "a representative amount of each track actively
    // doing what it's doing" is enough (iZotope, Mix Assistant). The bridge
    // cannot carry every stem of a whole song, so the capture renders the whole
    // song, measures where each stem is active, and keeps a budget of windows
    // chosen to cover every stem -- the same windows for every stem, so levels
    // and masking between stems stay coherent.
    //
    // activity[stem][block] = the stem is audible in that block. Returns the
    // start block of each chosen window (ascending, non-overlapping), at most
    // floor(budgetBlocks / windowBlocks) of them. A song no longer than the
    // budget is taken whole (one window starting at 0 covering everything).
    std::vector<int> chooseAnalysisWindows (const std::vector<std::vector<bool>>& activity,
                                            int windowBlocks, int budgetBlocks);

    // The automix TrackRole id (packages/automix plan/schema.ts) for a host
    // channel, from its arrangement role (cs::TrackRole). Empty for channels
    // with no arrangement role: the engine then classifies by name + audio.
    juce::String automixRoleHintForChannel (int channel);

    // ------------------------------------------------------------------------
    // IR portability. Automix writes each Overlay Reverb IR into an
    // "Automix/IR" folder and stores its absolute path in the plugin state.
    // These keep that path pointing at a real file when the project moves.

    // True for a file the automix wrote (it lives in a folder "IR" inside a
    // folder "Automix"). User-chosen IRs are never copied or rewritten.
    bool isAutomixIrFile (const juce::File& file);

    // Save: for every Overlay Reverb slot in a project tree (createProjectState
    // format: <slot name=".." state="<JUCE base64 of binary XML>"/>) whose
    // irPath is an automix IR outside `irDir`, copies the file into `irDir`
    // and rewrites irPath to the copy. Only the tree changes; the live plugin
    // keeps reading the original, which still exists. Returns an empty string,
    // or why an IR could not be carried (the save should still proceed).
    juce::String carryAutomixIrs (juce::XmlElement& project, const juce::File& irDir, int& carried);

    // Load: for every Overlay Reverb slot whose irPath no longer exists but a
    // file of that name is in `irDir` (the project folder moved or was copied
    // to another machine), rewrites irPath to it. Returns how many were fixed.
    int repairAutomixIrs (juce::XmlElement& project, const juce::File& irDir);
}
