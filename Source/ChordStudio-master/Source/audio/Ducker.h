#pragma once

#include <vector>

namespace cs
{
    // Key-driven ducking for a mixer channel: the host-side twin of the automix
    // reference `duck` stage (packages/automix/src/render/chain.ts). The key is
    // band-limited (default 40-150 Hz, the kick's body), followed by a peak
    // envelope, and above `thresholdDb` the channel is pulled down dB for dB,
    // capped at `depthDb` (an infinite-ratio compressor with a range).
    //
    // Mixing-practice defaults for an 808/bass under a kick are 2-6 dB of
    // reduction, a few ms of attack and ~80-150 ms (a 1/16 note) of release;
    // automix computes the values per song and writes them here.
    //
    // The output is a gain lane, delayed by the ducked channel's insert latency
    // so the dip lands on the kick after plugin delay compensation (the host is
    // responsible for key-signal latency, as in every DAW that offers
    // sidechains). Pure C++, allocation-free after prepare(), audio-thread safe.
    struct DuckSettings
    {
        int keyChannel = -1;        // drum-machine output channel 0..23; -1 = off
        // Host mixer track 0..15 used as the key instead; -1 = off. When both
        // keys are set the track key wins. The host feeds it the key track's
        // post-insert output, which already carries that track's insert
        // latency (the gain delay only covers the difference).
        int keyTrack = -1;
        float depthDb = 0.0f;       // maximum reduction, >= 0
        float thresholdDb = -30.0f; // key-band envelope level where ducking starts (dBFS)
        float attackMs = 5.0f;
        float releaseMs = 100.0f;
        float keyLowHz = 40.0f;
        float keyHighHz = 150.0f;

        bool active() const noexcept
        {
            return (keyChannel >= 0 || keyTrack >= 0) && depthDb > 0.0f;
        }
    };

    class Ducker
    {
    public:
        // Allocates the delay line: `maxDelaySamples` of latency can be absorbed.
        void prepare (double sampleRate, int maxDelaySamples);
        void reset() noexcept;

        // Writes `n` linear gains (0 < g <= 1) into `gainOut`. `key` may be null
        // (no key this block, e.g. a stem render without drums): the envelope
        // then releases. `delaySamples` is clamped to the prepared capacity.
        void process (const float* key, int n, const DuckSettings& s, int delaySamples,
                      float* gainOut) noexcept;

        // Reduction (dB, >= 0) most recently computed, before the delay line.
        float currentReductionDb() const noexcept { return lastReductionDb; }

    private:
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            double z1 = 0, z2 = 0;
            double tick (double x) noexcept
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        void design (const DuckSettings& s) noexcept;

        double sampleRate = 48000.0;
        Biquad hp, lp;
        float designedLow = -1.0f, designedHigh = -1.0f;
        double env = 0.0;
        float lastReductionDb = 0.0f;
        std::vector<float> ring;
        int writePos = 0;
    };
}
