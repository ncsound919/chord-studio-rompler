#include "ProgressionIo.h"

#include "chords/Scale.h"

#include <cmath>

namespace cs
{
    namespace
    {
        // A note must be a real number; anything else in the array is dropped
        // rather than coerced, so a hostile/garbage file cannot inject a bogus
        // pitch through a string or null slot.
        bool isNumericNote (const juce::var& v)
        {
            return v.isInt() || v.isInt64() || v.isDouble();
        }

        // A pitch must be a real MIDI note. Out-of-range, NaN and infinite values are dropped like
        // any other non-note (previously they were cast straight to int -- undefined for NaN/inf/
        // huge doubles -- and a 500 or -1 reached playback, where it becomes an invalid MIDI byte).
        bool midiNoteFrom (const juce::var& v, int& note)
        {
            if (v.isDouble())
            {
                const double d = (double) v;

                if (! std::isfinite (d) || d < 0.0 || d >= 128.0)
                    return false;

                note = (int) d;
                return true;
            }

            const juce::int64 i = (juce::int64) v;

            if (i < 0 || i > 127)
                return false;

            note = (int) i;
            return true;
        }
    }

    bool parseProgression (const juce::var& document, Progression& out, juce::String& error)
    {
        error.clear();
        out = Progression {};

        auto* rootObj = document.getDynamicObject();

        if (rootObj == nullptr)
        {
            error = "Not a valid .progression file";
            return false;
        }

        // MPC writes a top-level "progression" object, but three of its own
        // factory files (GuitarJazz1, GuitarPop3, RhodesBallad) ship the typo
        // "progession". Accept both; prefer the correctly spelled key.
        auto* prog = rootObj->getProperty ("progression").getDynamicObject();

        if (prog == nullptr)
            prog = rootObj->getProperty ("progession").getDynamicObject();

        if (prog == nullptr)
        {
            error = "Not a valid .progression file";
            return false;
        }

        // The document is untrusted: a malformed chord array or an unexpected
        // type must degrade to an error, not propagate an exception into the
        // WebView bridge call.
        try
        {
            out.name = prog->getProperty ("name").toString().toStdString();
            out.rootNote = prog->getProperty ("rootNote").toString().toStdString();
            out.scale = prog->getProperty ("scale").toString().toStdString();
            {
                // MPC writes 0..8; keep register arithmetic away from int overflow (and a NaN /
                // huge double away from an undefined cast). Missing or non-numeric keeps the
                // previous behaviour (0).
                const auto octave = prog->getProperty ("recordingOctave");

                if (octave.isDouble())
                {
                    const double d = (double) octave;
                    out.recordingOctave = std::isfinite (d) ? (int) juce::jlimit (-2.0, 10.0, d) : 0;
                }
                else if (octave.isInt() || octave.isInt64())
                    out.recordingOctave = (int) juce::jlimit ((juce::int64) -2, (juce::int64) 10, (juce::int64) octave);
                else
                    out.recordingOctave = 0;
            }

            // Optional Critic score (0..100) written by ChordStudio's export for
            // external consumers (Recourse). Absent, or any out-of-range/hostile
            // value, stays -1 ("not scored") rather than being coerced into a
            // bogus target.
            {
                const auto sc = prog->getProperty ("score");

                if (sc.isDouble())
                {
                    const double d = (double) sc;
                    out.score = std::isfinite (d) ? (int) juce::jlimit (0.0, 100.0, d) : -1;
                }
                else if (sc.isInt() || sc.isInt64())
                {
                    const juce::int64 i = (juce::int64) sc;
                    out.score = (i >= 0 && i <= 100) ? (int) i : -1;
                }
            }

            // Derived so callers do not re-resolve MPC's display strings
            // ("Natural Minor", "A#", ...) themselves.
            out.scaleId = resolveScaleId (out.scale);
            out.rootPc = noteNameToPitchClass (out.rootNote);
            out.styleId = prog->getProperty ("styleId").toString().toStdString();
            out.writerId = prog->getProperty ("writerId").toString().toStdString();

            if (auto* chords = prog->getProperty ("chords").getArray())
            {
                for (const auto& c : *chords)
                {
                    if (auto* co = c.getDynamicObject())
                    {
                        ProgressionChord chord;
                        chord.name = co->getProperty ("name").toString().toStdString();
                        chord.role = co->getProperty ("role").toString().toStdString();
                        chord.roleKind = progressionRoleFromName (chord.role);

                        if (auto* notes = co->getProperty ("notes").getArray())
                            for (const auto& n : *notes)
                            {
                                int note = 0;

                                if (isNumericNote (n) && midiNoteFrom (n, note))
                                    chord.notes.push_back (note);
                            }

                        // Optional generated bass (extension). Range-checked like
                        // notes; anything out of range stays -1 (unknown).
                        {
                            const auto bass = co->getProperty ("bass");

                            if (bass.isInt() || bass.isInt64())
                            {
                                const juce::int64 b = (juce::int64) bass;
                                chord.bassMidi = (b >= 0 && b <= 127) ? (int) b : -1;
                            }
                        }

                        out.chords.push_back (std::move (chord));
                    }
                }
            }
        }
        catch (const std::exception& e)
        {
            error = "Could not read progression: " + juce::String (e.what());
            out = Progression {};
            return false;
        }
        catch (...)
        {
            error = "Could not read progression";
            out = Progression {};
            return false;
        }

        return true;
    }
}
