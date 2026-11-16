#include "fx/Curve.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace fx
{
    namespace
    {
        constexpr float pi = 3.14159265358979323846f;

        inline float wrap01 (float v) noexcept { return v - std::floor (v); }

        inline float clamp01 (float v) noexcept { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

        // Segment interpolation shaped by the weight of the point leaving the segment.
        inline float interp (float y0, float y1, float t, Curve::Weight w) noexcept
        {
            switch (w)
            {
                case Curve::Weight::medium: t = t * t * (3.0f - 2.0f * t); break;
                case Curve::Weight::soft:   t = 0.5f * (1.0f - std::cos (pi * t)); break;
                case Curve::Weight::hard:
                default:                    break;
            }
            return y0 + t * (y1 - y0);
        }

        // "%.7g" keeps 7 significant digits: enough to round-trip a float in [0,1]
        // to well under the 1e-5 test tolerance without scientific-notation noise.
        inline juce::String fmt (float v)
        {
            char buf[32];
            std::snprintf (buf, sizeof (buf), "%.7g", (double) v);
            return juce::String (buf);
        }
    }

    Curve::Curve()
    {
        points[0] = { 0.0f, 0.5f, Weight::hard };
        points[1] = { 1.0f, 0.5f, Weight::hard };
        count = 2;
        rebuildLut();
    }

    Curve Curve::defaultCurve()
    {
        return Curve();
    }

    //==============================================================================
    float Curve::evaluateDirect (float phase) const noexcept
    {
        const auto n = (int) count;
        if (n < 2)
            return 0.5f;

        // Phase before the first point or at/after the last point lives on the
        // closing segment that wraps from the last point back to the first.
        if (phase < points[0].x || phase >= points[n - 1].x)
        {
            const float xa = points[n - 1].x;
            const float xb = points[0].x + 1.0f;
            // Phase below the first point is on the far side of the wrap: shift
            // it past 1.0 so t lands in [0,1).
            const float ph = phase < xa ? phase + 1.0f : phase;
            const float t = (xb > xa) ? (ph - xa) / (xb - xa) : 0.0f;
            return interp (points[n - 1].y, points[0].y, t, points[n - 1].w);
        }

        int i = 0;
        while (points[(std::size_t) i + 1].x <= phase)
            ++i;

        const float xa = points[(std::size_t) i].x;
        const float xb = points[(std::size_t) i + 1].x;
        const float t = (xb > xa) ? (phase - xa) / (xb - xa) : 0.0f;
        return interp (points[(std::size_t) i].y, points[(std::size_t) i + 1].y, t, points[(std::size_t) i].w);
    }

    float Curve::evaluate (float phase) const noexcept
    {
        return evaluateDirect (wrap01 (phase));
    }

    float Curve::evaluateFast (float phase) const noexcept
    {
        const float pos = wrap01 (phase) * (float) LutSize;
        int i0 = (int) pos;
        if (i0 >= LutSize)
            i0 = LutSize - 1;
        const float f = pos - (float) i0;
        const int i1 = (i0 + 1) & (LutSize - 1);   // cyclic: lut[0] is the value at phase 1.0
        return lut[(std::size_t) i0] + f * (lut[(std::size_t) i1] - lut[(std::size_t) i0]);
    }

    //==============================================================================
    bool Curve::addPoint (float x, float y, Weight w)
    {
        if (count >= Capacity)
            return false;

        x = clamp01 (x);
        y = clamp01 (y);

        std::size_t i = 0;
        while (i < count && points[i].x < x)
            ++i;

        if (i < count && points[i].x == x)
        {
            // Occupied slot: move the existing point rather than stacking a
            // duplicate x (a duplicate would create an ambiguous segment).
            points[i].y = y;
            points[i].w = w;
        }
        else
        {
            for (std::size_t k = count; k > i; --k)
                points[k] = points[k - 1];
            points[i] = { x, y, w };
            ++count;
        }

        rebuildLut();
        return true;
    }

    bool Curve::removePoint (std::size_t index)
    {
        if (count <= 2 || index >= count)
            return false;

        for (std::size_t k = index; k + 1 < count; ++k)
            points[k] = points[k + 1];
        --count;
        rebuildLut();
        return true;
    }

    void Curve::movePoint (std::size_t index, float x, float y)
    {
        if (index >= count)
            return;

        points[index].x = clamp01 (x);
        points[index].y = clamp01 (y);
        sortPoints();
        rebuildLut();
    }

    void Curve::setWeight (std::size_t index, Weight w)
    {
        if (index >= count)
            return;
        points[index].w = w;
        rebuildLut();
    }

    void Curve::flipH()
    {
        for (std::size_t i = 0; i < count; ++i)
            points[i].x = 1.0f - points[i].x;
        sortPoints();
        rebuildLut();
    }

    void Curve::flipV()
    {
        for (std::size_t i = 0; i < count; ++i)
            points[i].y = 1.0f - points[i].y;
        rebuildLut();
    }

    void Curve::randomize (bool positions, bool yOnly, std::uint32_t seed)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> dist (0.0f, 1.0f);

        if (positions && ! yOnly)
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                points[i].x = dist (rng);
                points[i].y = dist (rng);
            }
            sortPoints();
        }
        else
        {
            for (std::size_t i = 0; i < count; ++i)
                points[i].y = dist (rng);
        }

        rebuildLut();
    }

    void Curve::repeat (int times)
    {
        if (times <= 1 || count == 0)
            return;

        // Never exceed capacity: tile as many copies as fit.
        times = std::min (times, (int) (Capacity / count));
        if (times <= 1)
            return;

        std::array<Point, Capacity> tmp;
        std::size_t out = 0;
        const float inv = 1.0f / (float) times;

        for (int k = 0; k < times; ++k)
            for (std::size_t i = 0; i < count; ++i)
                tmp[out++] = { points[i].x * inv + (float) k * inv, points[i].y, points[i].w };

        for (std::size_t i = 0; i < out; ++i)
            points[i] = tmp[i];
        count = out;
        rebuildLut();
    }

    void Curve::nudge (float amount)
    {
        for (std::size_t i = 0; i < count; ++i)
            points[i].x = wrap01 (points[i].x + amount);
        sortPoints();
        rebuildLut();
    }

    //==============================================================================
    juce::String Curve::serialize() const
    {
        juce::String s = "CV1|";
        s << (int) count;
        for (std::size_t i = 0; i < count; ++i)
            s << "|" << fmt (points[i].x) << "," << fmt (points[i].y) << "," << (int) points[i].w;
        return s;
    }

    Curve Curve::deserialize (const juce::String& text)
    {
        const auto parts = juce::StringArray::fromTokens (text, "|", "");
        if (parts.size() < 2 || parts[0] != "CV1")
            return defaultCurve();

        const int n = parts[1].getIntValue();
        if (n < 2 || n > (int) Capacity)
            return defaultCurve();
        if ((int) parts.size() < 2 + n)
            return defaultCurve();

        Curve c;
        std::size_t out = 0;

        for (int i = 0; i < n; ++i)
        {
            const auto vals = juce::StringArray::fromTokens (parts[2 + i], ",", "");
            if (vals.size() != 3)
                return defaultCurve();

            // Reject NaN/Inf spellings before parsing (getFloatValue would
            // silently read them as 0).
            for (int v = 0; v < 2; ++v)
            {
                const auto low = vals[v].toLowerCase();
                if (low.contains ("n") || low.contains ("i"))
                    return defaultCurve();
            }

            const float x = vals[0].getFloatValue();
            const float y = vals[1].getFloatValue();
            const int w = vals[2].getIntValue();

            if (! std::isfinite (x) || ! std::isfinite (y))
                return defaultCurve();
            if (w < 0 || w > 2)
                return defaultCurve();

            c.points[out++] = { clamp01 (x), clamp01 (y), (Weight) w };
        }

        c.count = out;
        c.sortPoints();
        c.rebuildLut();
        return c;
    }

    //==============================================================================
    void Curve::sortPoints()
    {
        // Insertion sort: count is small (<=128) and edits are usually nearly sorted.
        for (std::size_t i = 1; i < count; ++i)
        {
            const Point key = points[i];
            std::size_t j = i;
            while (j > 0 && points[j - 1].x > key.x)
            {
                points[j] = points[j - 1];
                --j;
            }
            points[j] = key;
        }
    }

    void Curve::rebuildLut()
    {
        for (int i = 0; i < LutSize; ++i)
            lut[(std::size_t) i] = evaluateDirect ((float) i / (float) LutSize);
        version_.set (version_.get() + 1);
    }
}
