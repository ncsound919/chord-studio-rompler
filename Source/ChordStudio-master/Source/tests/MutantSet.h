// Deterministic mutants of a valid file, for the malformed-input sweeps (ROADMAP Track 3,
// checklist V5). Pure std, so the JUCE-free core tests and the JUCE tests share one generator:
// empty, truncated at every 1/41, doubled, 1 MB junk, leading/trailing junk, random byte edits,
// and numeric extremes spliced over digit runs.
#pragma once

#include <cctype>
#include <string>
#include <vector>

namespace cs::test
{
    struct MutantRng
    {
        unsigned s;
        unsigned next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    };

    inline std::vector<std::string> mutantsOf (const std::string& seed, MutantRng& rng, int randomEdits = 400)
    {
        std::vector<std::string> out;
        out.push_back ("");
        out.push_back (seed.substr (0, 1));

        for (int i = 1; i <= 40; ++i)
            out.push_back (seed.substr (0, seed.size() * (size_t) i / 41));

        out.push_back (seed + seed);
        out.push_back (std::string (1 << 20, 'A'));
        out.push_back (seed + std::string (1 << 20, '9'));
        out.push_back (std::string (4096, '\n') + seed);

        static const char specials[] = { '\0', '\xff', '\n', '\r', '-', '.', 'e', '9', '=', ',', ':',
                                        ';', ' ', '#', '"', '<', '>', '{', '}', '[', ']', '\\' };

        for (int i = 0; i < randomEdits; ++i)
        {
            auto m = seed;
            const int edits = 1 + (int) (rng.next() % 4);

            for (int e = 0; e < edits && ! m.empty(); ++e)
                m[rng.next() % m.size()] = (rng.next() & 1) ? specials[rng.next() % sizeof (specials)]
                                                            : (char) (rng.next() & 0xff);
            out.push_back (std::move (m));
        }

        static const char* extremes[] = { "nan", "inf", "-inf", "1e999", "-1e999", "99999999999999999999",
                                          "-1", "0", "2147483648", "-2147483649" };

        for (const char* token : extremes)
            for (int i = 0; i < 12; ++i)
            {
                auto m = seed;
                std::vector<size_t> digitStarts;

                for (size_t k = 0; k < m.size(); ++k)
                    if (std::isdigit ((unsigned char) m[k]) && (k == 0 || ! std::isdigit ((unsigned char) m[k - 1])))
                        digitStarts.push_back (k);

                if (digitStarts.empty())
                    break;

                const size_t at = digitStarts[rng.next() % digitStarts.size()];
                size_t end = at;

                while (end < m.size() && (std::isdigit ((unsigned char) m[end]) || m[end] == '.'))
                    ++end;

                m.replace (at, end - at, token);
                out.push_back (std::move (m));
            }

        return out;
    }
}
