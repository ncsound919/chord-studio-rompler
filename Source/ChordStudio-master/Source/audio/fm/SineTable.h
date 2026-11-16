#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace cs::fm
{
    // 2048-point sine table with linear interpolation. Built lazily but forced
    // by initSineTable() during prepare(), so the audio thread never pays the
    // one-time initialization. Substitutes for std::sin in the hot render loops.
    inline constexpr int kSineTableSize = 2048;

    inline const std::array<float, kSineTableSize + 1>& sineTable()
    {
        static const std::array<float, kSineTableSize + 1> table = []
        {
            std::array<float, kSineTableSize + 1> t {};

            for (int i = 0; i <= kSineTableSize; ++i)
                t[(size_t) i] = static_cast<float> (std::sin (6.28318530717958647692 * i / kSineTableSize));

            return t;
        }();

        return table;
    }

    inline void initSineTable()
    {
        (void) sineTable();
    }

    // phase01 must be in [0, 1).
    inline float sineLookup (double phase01)
    {
        const auto& t = sineTable();
        const double x = phase01 * kSineTableSize;
        const int i = static_cast<int> (x);
        const double f = x - i;
        const int index = i & (kSineTableSize - 1);

        return static_cast<float> (t[(size_t) index] * (1.0 - f) + t[(size_t) index + 1] * f);
    }
}
