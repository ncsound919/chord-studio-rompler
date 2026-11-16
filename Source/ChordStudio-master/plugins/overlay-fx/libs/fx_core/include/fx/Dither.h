#pragma once

// Word-length reduction for the last stage of a master: TPDF dither (+-1 LSB)
// and real quantisation to 16 or 24 bits, optionally with 2nd-order noise
// shaping (error feedback, NTF (1 - z^-1)^2: the requantisation noise moves
// out of the midrange toward Nyquist). Only useful when the host renders at
// that bit depth; at 32-bit float the output is simply on the grid.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fx
{
    class Dither
    {
    public:
        void setBits (int bits) noexcept
        {
            bits = std::clamp (bits, 8, 24);
            lsb = 1.0 / (double) (1u << (bits - 1));
        }

        void setShaped (bool on) noexcept { shaped = on; }
        void reset() noexcept { e1[0] = e1[1] = e2[0] = e2[1] = 0.0; }
        double stepSize() const noexcept { return lsb; }

        float processSample (int ch, float x) noexcept
        {
            ch &= 1;
            double v = (double) x;
            if (shaped) v -= 2.0 * e1[ch] - e2[ch];
            const double d = (uniform() - uniform()) * lsb;   // TPDF, +-1 LSB
            double q = std::round ((v + d) / lsb) * lsb;
            q = std::clamp (q, -1.0, 1.0 - lsb);
            if (shaped)
            {
                e2[ch] = e1[ch];
                e1[ch] = std::clamp (q - v, -4.0 * lsb, 4.0 * lsb);   // bounded so a clip cannot run away
            }
            return (float) q;
        }

    private:
        double uniform() noexcept
        {
            rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
            return (double) (rng >> 11) * (1.0 / 9007199254740992.0);
        }

        double lsb { 1.0 / 32768.0 };
        bool shaped { false };
        double e1[2] {}, e2[2] {};
        std::uint64_t rng { 0x9E3779B97F4A7C15ull };
    };
}
