#pragma once

#include <JuceHeader.h>

namespace romp
{
    /**
        Extracts a root note from a sample filename.

        ROM-derived packs need the note a one-shot was recorded at, otherwise a
        C2 sample played at C5 is pitched an octave too high. Accepted forms,
        case-insensitive, with any of `_ - . ( [ space` as the separator:

            piano_C4.wav        -> 60
            piano_F#3.wav       -> 54
            piano_Bb2.wav       -> 46
            piano_C-1.wav       -> 0
            piano_root60.wav    -> 60
            piano_r_072.wav     -> 72
            piano-060.wav       -> 60

        A bare number is only accepted when it is a three-digit MIDI note or is
        prefixed by `root`/`r`, so names like `bass01` or `DX7` are not
        misread. The last valid token wins.

        @returns the MIDI note number, or `fallback` when no token is found.
    */
    inline int rootNoteFromFileName (const juce::String& fileName, int fallback = 60,
                                     bool* found = nullptr)
    {
        const auto base = fileName.upToLastOccurrenceOf (".", false, false);
        const int n = base.length();
        int result = fallback;

        if (found != nullptr)
            *found = false;

        auto setResult = [&] (int value)
        {
            result = value;

            if (found != nullptr)
                *found = true;
        };

        auto isSeparator = [] (juce::juce_wchar c)
        {
            return c == '_' || c == '-' || c == '.' || c == '(' || c == '['
                || c == ' ' || c == ')';
        };

        auto isDigit = [] (juce::juce_wchar c) { return c >= '0' && c <= '9'; };

        auto noteLetter = [] (juce::juce_wchar c) -> int
        {
            switch (juce::CharacterFunctions::toUpperCase (c))
            {
                case 'C': return 0;
                case 'D': return 2;
                case 'E': return 4;
                case 'F': return 5;
                case 'G': return 7;
                case 'A': return 9;
                case 'B': return 11;
                default:  return -1;
            }
        };

        for (int i = 0; i < n; ++i)
        {
            const bool atTokenStart = (i == 0) || isSeparator (base[i - 1]);

            // --- explicit root number: root60 / root_072 / r60 -------------
            if (atTokenStart
                && juce::CharacterFunctions::toUpperCase (base[i]) == 'R')
            {
                int j = i + 1;

                if (j < n && juce::CharacterFunctions::toUpperCase (base[j]) == 'O')
                {
                    if (j + 3 < n
                        && juce::CharacterFunctions::toUpperCase (base[j + 1]) == 'O'
                        && juce::CharacterFunctions::toUpperCase (base[j + 2]) == 'T')
                        j += 3;
                    else
                        continue;
                }

                while (j < n && isSeparator (base[j]))
                    ++j;

                int value = 0, digits = 0;

                while (j < n && isDigit (base[j]) && digits < 3)
                {
                    value = value * 10 + (base[j] - '0');
                    ++j;
                    ++digits;
                }

                if (digits > 0 && value >= 0 && value <= 127)
                    setResult (value);
            }

            // --- note name: C4 / F#3 / Bb2 / C-1 --------------------------
            if (atTokenStart)
            {
                const int pc = noteLetter (base[i]);

                if (pc >= 0)
                {
                    int j = i + 1;
                    int semitone = pc;

                    if (j < n && base[j] == '#')
                    {
                        semitone = (semitone + 1) % 12;
                        ++j;
                    }
                    else if (j < n && (base[j] == 'b' || base[j] == 'B'))
                    {
                        // Only treat 'b' as a flat when an octave follows;
                        // otherwise "B" alone is the note B.
                        if (j + 1 < n && (isDigit (base[j + 1]) || base[j + 1] == '-'))
                        {
                            semitone = (semitone + 11) % 12;
                            ++j;
                        }
                    }

                    int sign = 1;

                    if (j < n && base[j] == '-')
                    {
                        sign = -1;
                        ++j;
                    }

                    if (j < n && isDigit (base[j]))
                    {
                        const int octave = sign * (base[j] - '0');
                        const int midi = 12 * (octave + 1) + semitone;

                        if (midi >= 0 && midi <= 127)
                            result = midi;
                    }
                }
            }

            // --- bare three-digit MIDI note: _060 / -072 ------------------
            if (atTokenStart && isDigit (base[i])
                && (i + 2 < n) && isDigit (base[i + 1]) && isDigit (base[i + 2])
                && (i + 3 >= n || ! isDigit (base[i + 3]))
                && (i == 0 || isSeparator (base[i - 1])))
            {
                const int value = (base[i] - '0') * 100 + (base[i + 1] - '0') * 10
                                + (base[i + 2] - '0');

                if (value >= 0 && value <= 127)
                    setResult (value);
            }
        }

        return result;
    }
} // namespace romp
