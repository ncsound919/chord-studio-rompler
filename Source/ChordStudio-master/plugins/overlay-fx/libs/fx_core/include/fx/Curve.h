#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fx
{
    // Drawable modulation curve, ShaperBox-style.
    //
    // A curve is a sorted list of points on a cyclic [0,1) phase domain. The
    // segment LEAVING a point is shaped by that point's weight:
    //   hard   - linear (tight angle, can click on purpose)
    //   medium - smoothstep (rounded corner, instant but click-free)
    //   soft   - cosine ease (smooth sweep)
    // The last point connects back to the first across the phase wrap.
    //
    // Thread contract: edits happen on the message thread only. The audio
    // thread reads a Curve that has been handed off (atomic pointer swap in
    // ModulatorProcessor, mirroring the chainOrder state property). evaluate()
    // and evaluateFast() are allocation-free and lock-free, so a Curve owned by
    // the audio thread is safe to read while the message thread builds the
    // next one.
    class Curve
    {
    public:
        enum class Weight : std::uint8_t
        {
            hard = 0,
            medium = 1,
            soft = 2
        };

        struct Point
        {
            float x { 0.0f };                 // phase position in [0,1]
            float y { 0.0f };                 // value in [0,1]
            Weight w { Weight::hard };        // shape of the segment leaving this point
        };

        static constexpr std::size_t Capacity = 128;   // fixed point capacity (no heap)
        static constexpr int LutSize = 2048;           // power of two, LUT wraps mod 2048

        Curve();

        // Evaluation (audio thread safe). Phase wraps to [0,1).
        float evaluate (float phase) const noexcept;       // exact segment evaluation
        float evaluateFast (float phase) const noexcept;   // LUT + lerp, slightly cheaper

        // Edits (message thread only). Every mutation bumps version().
        bool addPoint (float x, float y, Weight w = Weight::hard);
        bool removePoint (std::size_t index);              // refuses below the 2-point minimum
        void movePoint (std::size_t index, float x, float y);
        void setWeight (std::size_t index, Weight w);
        void flipH();                                      // mirror x (weights travel with points)
        void flipV();                                      // mirror y
        void randomize (bool positions, bool yOnly, std::uint32_t seed);
        void repeat (int times);                          // tile the curve, period becomes 1/times
        void nudge (float amount);                         // cyclic x shift

        // Versioned serialization. Malformed input returns defaultCurve(),
        // never throws, never returns a curve below the 2-point minimum.
        juce::String serialize() const;
        static Curve deserialize (const juce::String& text);

        static Curve defaultCurve();                       // flat 0.5, the neutral fallback

        // Read-only accessors.
        std::size_t size() const noexcept { return count; }
        const Point& point (std::size_t index) const noexcept { return points[index]; }
        std::uint32_t version() const noexcept { return version_.get(); }

    private:
        void sortPoints();
        void rebuildLut();
        float evaluateDirect (float phase) const noexcept;

        std::array<Point, Capacity> points;
        std::size_t count = 2;
        std::array<float, LutSize> lut;
        // juce::Atomic (unlike std::atomic) is copyable, so Curve stays
        // copyable for by-value handoff; loads/stores are still atomic.
        juce::Atomic<std::uint32_t> version_ { 0 };

        JUCE_LEAK_DETECTOR (Curve)
    };
}
