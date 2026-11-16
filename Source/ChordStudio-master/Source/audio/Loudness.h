#pragma once

namespace cs
{
    // ITU-R BS.1770-4 / EBU R128 integrated loudness, in LUFS.
    //
    // K-weighting (high-shelf + RLB high-pass), 400 ms blocks with 75 % overlap,
    // absolute gate at -70 LUFS followed by a relative gate 10 LU below the
    // ungated mean. Channel sums follow the spec (not averages), so a stereo
    // signal reads ~3 LU louder than the same signal in mono.
    //
    // channels: array of `numChannels` planar pointers, each `numSamples` long.
    // Returns -infinity for silence.
    double measureIntegratedLufs (const float* const* channels, int numChannels,
                                  int numSamples, double sampleRate);
}
