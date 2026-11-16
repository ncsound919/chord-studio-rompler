#pragma once

#include <JuceHeader.h>
#include <vector>

#include "Sample.h"

namespace cs
{
    // A half-open region [start, end) of a Sample's frame indices.
    struct SliceRange
    {
        int start = 0;
        int end = 0;
    };

    // MPC Chop Mode.
    //   Threshold -- transient detection. Slices start at detected hits and
    //                tile: each ends where the next begins (MPC semantics), so
    //                tails are kept and nothing between hits is thrown away.
    //   Regions   -- N equal slices.
    //   Bpm       -- slices of `sliceBeats` beats at `bpm` (e.g. 1 = quarter
    //                notes, 0.25 = sixteenths) for tempo-known loops.
    //   Manual    -- slices between caller-supplied markers.
    enum class ChopMode { Threshold = 0, Regions = 1, Bpm = 2, Manual = 3 };

    struct ChopOptions
    {
        ChopMode mode = ChopMode::Threshold;
        // Threshold: 0..1 sensitivity relative to the strongest hit (lower =
        // more slices). minSliceSamples: hits closer than this merge.
        float threshold01 = 0.5f;
        int minSliceSamples = 64;
        int regions = 16;
        double bpm = 90.0;
        double sliceBeats = 1.0;
        std::vector<int> markers;
        // Move each cut to a nearby zero crossing (never later than a detected
        // onset, so the attack is not clipped).
        bool snapToZero = true;
    };

    std::vector<SliceRange> chopSample (const Sample& sample, const ChopOptions& options);

    // Threshold chop (kept for existing callers): see ChopOptions.
    // Returns empty when the sample is silent or threshold is out of range.
    std::vector<SliceRange> detectSlices (const Sample& sample,
                                          float threshold01,
                                          int minGapSamples);

    // Onset positions (samples) the threshold chop cuts at. Exposed for tests
    // and for drawing markers.
    std::vector<int> detectOnsets (const Sample& sample, float threshold01, int minGapSamples);

    // MPC-style sequential assignment: slice i -> pad (firstPad + i).
    // Returns false if a slice would land beyond padCount or slices are empty.
    bool assignSlicesToPads (const std::vector<SliceRange>& slices,
                             int firstPad, int padCount);
}
