#pragma once

#include "Sample.h"

namespace cs
{
    // Non-destructive sample edit operations. Produces a new Sample; the source
    // is never modified. (Time-stretch/warp is deliberately not here.)
    struct SampleEditOptions
    {
        int startSample = -1;      // -1 = beginning
        int endSample = -1;        // -1 = end
        bool normalize = false;
        bool reverse = false;
        double fadeInMs = 0.0;
        double fadeOutMs = 0.0;
        double gainDb = 0.0;
        bool removeDc = false;
        // Time-stretch factor preserving pitch: 1.0 = unchanged, >1 = longer.
        double stretchRatio = 1.0;
    };

    SamplePtr applySampleEdit (const Sample& source, const SampleEditOptions& options);
}
