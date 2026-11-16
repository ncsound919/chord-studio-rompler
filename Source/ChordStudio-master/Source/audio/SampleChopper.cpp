#include "SampleChopper.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        constexpr int kHop = 128;                 // onset-function resolution
        constexpr int kMinSliceSamples = 64;
        constexpr int kZeroCrossingSearch = 32;

        // Mono mix of the sample.
        std::vector<float> monoOf (const Sample& sample)
        {
            const int n = sample.numSamples();
            const int channels = sample.numChannels();
            std::vector<float> mono ((size_t) n, 0.0f);

            for (int ch = 0; ch < channels; ++ch)
            {
                const float* data = sample.buffer.getReadPointer (ch);

                for (int i = 0; i < n; ++i)
                    mono[(size_t) i] += data[i] / (float) channels;
            }

            return mono;
        }

        bool crossesZero (const std::vector<float>& x, int i)
        {
            return i >= 1 && i < (int) x.size()
                   && ((x[(size_t) (i - 1)] <= 0.0f && x[(size_t) i] > 0.0f)
                       || (x[(size_t) (i - 1)] >= 0.0f && x[(size_t) i] < 0.0f));
        }

        int snapNearest (const std::vector<float>& x, int position)
        {
            for (int d = 0; d <= kZeroCrossingSearch; ++d)
            {
                if (crossesZero (x, position - d)) return position - d;
                if (crossesZero (x, position + d)) return position + d;
            }

            return position;
        }

        // Only look backwards: a cut after the onset would clip the attack.
        int snapAtOrBefore (const std::vector<float>& x, int position)
        {
            if (position <= 0 || position >= (int) x.size())
                return std::max (0, position);

            if (std::abs (x[(size_t) position]) < 1.0e-4f)
                return position;

            for (int d = 0; d <= kZeroCrossingSearch; ++d)
                if (crossesZero (x, position - d))
                    return position - d;

            return position;
        }

        std::vector<SliceRange> tile (std::vector<int> cuts, int length, int minLength)
        {
            std::sort (cuts.begin(), cuts.end());
            cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());

            std::vector<SliceRange> slices;
            int carry = -1;   // start of a leading sliver waiting for a neighbour

            for (size_t i = 0; i < cuts.size(); ++i)
            {
                const int start = std::clamp (cuts[i], 0, length);
                const int end = i + 1 < cuts.size() ? std::clamp (cuts[i + 1], 0, length) : length;

                if (end - start < minLength)
                {
                    // A sliver folds into its neighbour rather than vanishing:
                    // the previous slice, or (at the head) the next one, so
                    // the start of the sample is never dropped.
                    if (! slices.empty())
                        slices.back().end = end;
                    else if (carry < 0)
                        carry = start;

                    continue;
                }

                slices.push_back ({ carry >= 0 ? carry : start, end });
                carry = -1;
            }

            // Everything was shorter than minLength: keep it as one slice.
            if (slices.empty() && carry >= 0 && length > carry)
                slices.push_back ({ carry, length });

            return slices;
        }
    }

    std::vector<int> detectOnsets (const Sample& sample, float threshold01, int minGapSamples)
    {
        const int n = sample.numSamples();

        if (n <= 0 || sample.numChannels() <= 0 || threshold01 <= 0.0f || threshold01 > 1.0f)
            return {};

        const auto x = monoOf (sample);

        // Pre-emphasis makes the onset function follow transients (broadband
        // attacks) rather than slow level changes of sustained material.
        std::vector<float> hf ((size_t) n, 0.0f);

        for (int i = 1; i < n; ++i)
            hf[(size_t) i] = x[(size_t) i] - 0.97f * x[(size_t) (i - 1)];

        const int frames = (n + kHop - 1) / kHop;
        std::vector<double> energy ((size_t) frames, 0.0);
        double peakEnergy = 0.0;

        for (int f = 0; f < frames; ++f)
        {
            double e = 0.0;

            for (int i = f * kHop; i < std::min (n, (f + 1) * kHop); ++i)
                e += (double) hf[(size_t) i] * (double) hf[(size_t) i];

            energy[(size_t) f] = e / kHop;
            peakEnergy = std::max (peakEnergy, energy[(size_t) f]);
        }

        if (peakEnergy <= 1.0e-12)
            return {};

        // Onset strength: rise in log energy over the previous two frames,
        // ignoring frames in the noise floor.
        const double floorEnergy = peakEnergy * 1.0e-5;
        std::vector<double> strength ((size_t) frames, 0.0);
        double maxStrength = 0.0;

        for (int f = 0; f < frames; ++f)
        {
            const double now = std::log (energy[(size_t) f] + floorEnergy);
            double before = std::log (floorEnergy);

            for (int b = 1; b <= 2; ++b)
                if (f - b >= 0)
                    before = std::max (before, std::log (energy[(size_t) (f - b)] + floorEnergy));

            strength[(size_t) f] = std::max (0.0, now - before);
            maxStrength = std::max (maxStrength, strength[(size_t) f]);
        }

        if (maxStrength <= 0.0)
            return {};

        // Threshold relative to the strongest hit; at least a 3 dB jump.
        const double threshold = std::max ((double) threshold01 * maxStrength, std::log (2.0));
        const int minGap = std::max (kMinSliceSamples, minGapSamples);
        std::vector<int> onsets;

        for (int f = 0; f < frames; ++f)
        {
            const double s = strength[(size_t) f];

            if (s < threshold)
                continue;

            // Local maximum over +-2 frames.
            bool isPeak = true;

            for (int d = -2; d <= 2 && isPeak; ++d)
                if (d != 0 && f + d >= 0 && f + d < frames && strength[(size_t) (f + d)] > s)
                    isPeak = false;

            if (! isPeak)
                continue;

            // Refine to the sample: find where the rectified signal (fast
            // attack envelope) first rises past a quarter of its local peak,
            // then back up to where the *transient* left the floor. The
            // backtrack reads the pre-emphasised signal: on the raw signal any
            // sustained material under the break (a pad, a bass note) held it
            // open, so every slice started up to a full hop (128 samples,
            // 2.7 ms) before its hit.
            const int from = std::max (1, (f - 1) * kHop);
            const int to = std::min (n, (f + 2) * kHop);
            float localPeak = 0.0f, localPeakHf = 0.0f;

            for (int i = from; i < to; ++i)
            {
                localPeak = std::max (localPeak, std::abs (x[(size_t) i]));
                localPeakHf = std::max (localPeakHf, std::abs (hf[(size_t) i]));
            }

            const float floorHf = (float) std::sqrt (energy[(size_t) std::max (0, f - 2)]);
            float env = 0.0f;
            int onset = f * kHop;

            for (int i = from; i < to; ++i)
            {
                const float a = std::abs (x[(size_t) i]);
                env = a > env ? a : env * 0.995f;

                if (env > std::max (0.25f * localPeak, 2.0f * floorHf))
                {
                    int j = i;
                    const float quiet = std::max (0.02f * localPeakHf, 2.0f * floorHf);

                    while (j > from && std::abs (hf[(size_t) (j - 1)]) > quiet && i - j < kHop)
                        --j;

                    onset = j;
                    break;
                }
            }

            onset = snapAtOrBefore (x, onset);

            if (! onsets.empty() && onset - onsets.back() < minGap)
                continue;

            onsets.push_back (onset);
        }

        return onsets;
    }

    std::vector<SliceRange> chopSample (const Sample& sample, const ChopOptions& options)
    {
        const int n = sample.numSamples();

        if (n <= 0 || sample.numChannels() <= 0)
            return {};

        const auto x = monoOf (sample);
        std::vector<int> cuts;

        switch (options.mode)
        {
            case ChopMode::Threshold:
            {
                cuts = detectOnsets (sample, options.threshold01, options.minSliceSamples);

                if (cuts.empty())
                    return {};

                // Keep a lead-in before the first hit only if it has audio;
                // leading silence is not a slice.
                float leadPeak = 0.0f, allPeak = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    allPeak = std::max (allPeak, std::abs (x[(size_t) i]));

                    if (i < cuts.front())
                        leadPeak = std::max (leadPeak, std::abs (x[(size_t) i]));
                }

                if (cuts.front() > options.minSliceSamples && leadPeak > 0.05f * allPeak)
                    cuts.insert (cuts.begin(), 0);

                return tile (cuts, n, std::max (kMinSliceSamples, options.minSliceSamples));
            }

            case ChopMode::Regions:
            {
                const int count = std::clamp (options.regions, 1, 128);

                for (int r = 0; r < count; ++r)
                {
                    const int at = (int) std::llround ((double) r * (double) n / (double) count);
                    cuts.push_back (options.snapToZero && r > 0 ? snapNearest (x, at) : at);
                }

                break;
            }

            case ChopMode::Bpm:
            {
                const double bpm = std::clamp (options.bpm, 20.0, 400.0);
                const double beats = std::clamp (options.sliceBeats, 1.0 / 32.0, 64.0);
                const double length = sample.sampleRate * 60.0 / bpm * beats;

                for (int r = 0; r < 128 && (double) r * length < (double) n; ++r)
                {
                    const int at = (int) std::llround ((double) r * length);
                    cuts.push_back (options.snapToZero && r > 0 ? snapNearest (x, at) : at);
                }

                break;
            }

            case ChopMode::Manual:
            {
                for (int m : options.markers)
                    if (m >= 0 && m < n)
                        cuts.push_back (options.snapToZero ? snapNearest (x, m) : m);

                // Sorted, with the head cut first, before capping at 128:
                // truncating the unsorted list could drop cut 0 (and with it
                // the start of the sample) or keep late markers over early ones.
                std::sort (cuts.begin(), cuts.end());
                cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());

                if (cuts.empty() || cuts.front() > 0)
                    cuts.insert (cuts.begin(), 0);

                if ((int) cuts.size() > 128)
                    cuts.resize (128);

                break;
            }
        }

        return tile (cuts, n, kMinSliceSamples);
    }

    std::vector<SliceRange> detectSlices (const Sample& sample, float threshold01, int minGapSamples)
    {
        if (threshold01 <= 0.0f || threshold01 > 1.0f)
            return {};

        ChopOptions options;
        options.mode = ChopMode::Threshold;
        options.threshold01 = threshold01;
        options.minSliceSamples = minGapSamples;
        return chopSample (sample, options);
    }

    bool assignSlicesToPads (const std::vector<SliceRange>& slices,
                             int firstPad, int padCount)
    {
        if (slices.empty() || firstPad < 0)
            return false;

        return (int) slices.size() <= padCount - firstPad;
    }
}
