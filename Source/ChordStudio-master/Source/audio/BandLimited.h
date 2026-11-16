#pragma once

#include <vector>

namespace cs
{
    struct Sample;

    // Band-limited sample reading for the drum sampler (MPC-grade resampling).
    //
    // A Kaiser-windowed sinc kernel (48 taps at unity rate, table-driven) reads
    // the source at any fractional position. For playback rates above 1 the
    // kernel's cutoff is scaled down by the rate so pitched-up material does
    // not alias; for rates of 2 and above the read moves to a pre-decimated
    // mip level (built once, off the audio thread, by buildMipLevels) so the
    // kernel never exceeds 96 taps. The previous reader was two-point linear:
    // 44.1 kHz material at 48 kHz imaged at -25 dB (8 kHz) / -16 dB (12 kHz)
    // and drooped ~4 dB at 16 kHz.
    namespace bandlimited
    {
        constexpr int kHalfWidth = 24;      // kernel half-width in source samples at scale 1
        constexpr double kCutoff = 0.9;     // fraction of the source Nyquist kept at rate <= 1
        constexpr int kMaxMipLevels = 6;    // covers rates up to 128x (+84 semitones)

        // Reads `data[0..length)` at fractional `position`. `scale` <= 1 widens
        // the kernel by 1/scale and lowers its cutoff by the same factor.
        // Outside the buffer the signal is zero.
        float readAt (const float* data, int length, double position, double scale) noexcept;

        // Reads channel `channel` of `sample` at `position` (level-0 samples)
        // for a playback `rate` (source samples advanced per output sample).
        float read (const Sample& sample, int channel, double position, double rate) noexcept;

        // Both channels of a stereo frame in one pass: the kernel weights are
        // computed once and applied to each channel (bit-identical to two
        // read() calls at half the kernel cost). Mono samples fill both.
        void readFrame (const Sample& sample, double position, double rate, float& left, float& right) noexcept;

        // Builds the 2x-decimated mip chain. Message thread only.
        void buildMipLevels (Sample& sample);
    }
}
