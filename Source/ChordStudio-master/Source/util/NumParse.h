#pragma once

#include <charconv>
#include <string>
#include <system_error>

// Locale-independent number parsing for the data files (styles, personas, ...).
//
// std::atof / std::strtod honour the C locale that setlocale() installed, so on a
// comma-decimal locale "1.5" parses as 1. ChordStudio hosts third-party plugins
// in-process and any of them may call setlocale(LC_ALL, ""), so the C library's
// locale is not ours to rely on. std::from_chars is specified to be
// locale-independent ('.' decimal separator, no grouping).
//
// Header-only and pure std: usable from the JUCE-free core.
namespace cs::num
{
    // Leading whitespace and a '+' sign are accepted (as atof does); anything that
    // does not start with a number yields `fallback`, like atof yields 0.
    inline double parseDouble (const std::string& text, double fallback = 0.0) noexcept
    {
        const char* p = text.c_str();
        const char* const end = p + text.size();

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
            ++p;

        if (p < end && *p == '+')
            ++p;

        double value = 0.0;
        const auto result = std::from_chars (p, end, value);
        return result.ec == std::errc() ? value : fallback;
    }
}
