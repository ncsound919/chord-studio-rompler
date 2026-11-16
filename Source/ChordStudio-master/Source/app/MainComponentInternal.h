#pragma once

#include "chords/ChordSymbol.h"

// Helpers shared by the MainComponent translation units.
//
// These were file-scope statics in a single 4,900-line MainComponent.cpp. That
// file is now split by responsibility (bridge, drums, hardware, export, LLM),
// so the helpers had to become shared. They are `inline` rather than `static`
// so every translation unit sees one definition, not a private copy.

#include <JuceHeader.h>

#include "audio/Sample.h"
#include "chords/Archetype.h"
#include "chords/Chord.h"
#include "chords/ChordEngine.h"
#include "chords/Harmony.h"
#include "chords/Persona.h"
#include "chords/Scale.h"
#include "chords/SongForm.h"
#include "chords/Voicing.h"
#include "music/TrackRole.h"

#include <optional>
#include <utility>
#include <vector>

namespace csapp
{
    inline const juce::Colour kBackground { 0xff08080b };

    inline juce::File defaultVst3Folder()
    {
        const juce::File common ("C:/Program Files/Common Files/VST3");

        if (common.isDirectory())
            return common;

        return juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    }

    // Debug builds only: a release build must not let an environment variable
    // point the WebView -- and with it the full native bridge -- at another
    // origin.
    inline juce::String devServerUrl()
    {
       #if JUCE_DEBUG
        const auto url = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_WEB_DEV", {});

        // Local dev servers only.
        if (url.startsWith ("http://localhost:") || url.startsWith ("http://127.0.0.1:"))
            return url;
       #endif

        return {};
    }

    // Channels 0..kRoleCount-1 have arrangement roles; extras are plain channels.
    // Never cast an out-of-range index to TrackRole (roleId/roleName index a
    // fixed table).
    inline juce::String channelDisplayName (int index)
    {
        if (index >= 0 && index < cs::kRoleCount)
            return juce::String (cs::roleName ((cs::TrackRole) index));

        return "Channel " + juce::String (index + 1);
    }

    // External dictionaries in data/, next to the executable or the working
    // directory. All optional and all additive: scales.csv is produced by
    // scripts/import-scales.mjs, while styles.csv, writers.csv, personas.csv
    // and archetypes.csv let a user add harmonic personalities, arrangement
    // personalities, player touches and loop seeds without a rebuild. Each
    // loader ignores an id that already exists, so these files can only extend
    // the built-in sets.
    inline void loadExternalData()
    {
        const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                .getParentDirectory();
        const auto workingDir = juce::File::getCurrentWorkingDirectory();

        auto locate = [&exeDir, &workingDir] (const char* fileName)
        {
            for (const auto& dir : { exeDir, workingDir })
            {
                const auto candidate = dir.getChildFile ("data").getChildFile (fileName);

                if (candidate.existsAsFile())
                    return candidate;
            }

            return juce::File();
        };

        const auto scales = locate ("scales.csv");

        if (scales.existsAsFile())
            cs::loadScalesFromCsv (scales.getFullPathName().toStdString());

        const auto styles = locate ("styles.csv");

        if (styles.existsAsFile())
            cs::loadStyleProfilesFromCsv (styles.getFullPathName().toStdString());

        const auto writers = locate ("writers.csv");

        if (writers.existsAsFile())
            cs::loadWriterProfilesFromCsv (writers.getFullPathName().toStdString());

        const auto personas = locate ("personas.csv");

        if (personas.existsAsFile())
            cs::loadPersonasFromCsv (personas.getFullPathName().toStdString());

        const auto archetypes = locate ("archetypes.csv");

        if (archetypes.existsAsFile())
            cs::loadArchetypesFromCsv (archetypes.getFullPathName().toStdString());
    }

    inline juce::String mimeFor (const juce::String& path)
    {
        const auto ext = path.fromLastOccurrenceOf (".", false, false).toLowerCase();

        if (ext == "html")  return "text/html";
        if (ext == "js")    return "text/javascript";
        if (ext == "mjs")   return "text/javascript";
        if (ext == "wasm")  return "application/wasm";
        if (ext == "onnx")  return "application/octet-stream";
        if (ext == "css")   return "text/css";
        if (ext == "json")  return "application/json";
        if (ext == "svg")   return "image/svg+xml";
        if (ext == "png")   return "image/png";
        if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
        if (ext == "ico")   return "image/x-icon";
        if (ext == "woff2") return "font/woff2";
        if (ext == "woff")  return "font/woff";
        if (ext == "ttf")   return "font/ttf";
        if (ext == "otf")   return "font/otf";
        if (ext == "map")   return "application/json";

        return "application/octet-stream";
    }

    inline juce::var chordToVar (const cs::GeneratedChord& gc,
                          int sectionIndex,
                          const juce::String& sectionName,
                          const juce::String& roleLabel)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("bar", gc.bar);
        o->setProperty ("beat", gc.beat);
        o->setProperty ("roman", juce::String (gc.roman));
        o->setProperty ("symbol", juce::String (gc.chord.symbol()));

        juce::Array<juce::var> notes;
        for (int n : gc.voicing.notes)
            notes.add (n);
        o->setProperty ("voicing", notes);

        o->setProperty ("bassMidi", gc.bass.midi);
        o->setProperty ("sectionIndex", sectionIndex);
        o->setProperty ("sectionName", sectionName);
        o->setProperty ("role", roleLabel);
        o->setProperty ("roleLabel", roleLabel);

        return juce::var (o);
    }

    inline const std::vector<std::pair<int, const char*>>& reharmOptions()
    {
        static const std::vector<std::pair<int, const char*>> options {
            { 0, "None" }, { 1, "Tritone subs" }, { 3, "Extended" },
            { 4, "Modal interchange" }, { 8, "Backdoor" }, { 9, "Negative harmony" },
            { 11, "Tritone sec-doms" }
        };

        return options;
    }

    inline bool containsOnlyDigits (const juce::String& s)
    {
        if (s.isEmpty())
            return false;

        for (auto c : s)
            if (! juce::CharacterFunctions::isDigit (c))
                return false;

        return true;
    }

    inline juce::var firstProperty (const juce::DynamicObject& obj,
                             std::initializer_list<const char*> names,
                             bool& found)
    {
        for (auto* name : names)
        {
            const juce::Identifier id (name);

            if (obj.hasProperty (id))
            {
                found = true;
                return obj.getProperty (id);
            }
        }

        found = false;
        return {};
    }

    inline bool toNumber (const juce::var& value, double& out)
    {
        if (value.isDouble() || value.isInt() || value.isInt64() || value.isBool())
        {
            out = (double) value;
            return true;
        }

        if (value.isString())
        {
            const auto s = value.toString().trim();

            if (s.isNotEmpty()
                && (containsOnlyDigits (s)
                    || (s.startsWithChar ('-') && containsOnlyDigits (s.substring (1)))))
            {
                out = s.getDoubleValue();
                return true;
            }
        }

        return false;
    }

    inline int keyNameToPc (const juce::String& raw)
    {
        const auto name = raw.trim().upToFirstOccurrenceOf (" ", false, false);

        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static const char* flats[] = { "", "Db", "", "Eb", "", "", "Gb", "", "Ab", "", "Bb", "" };

        for (int i = 0; i < 12; ++i)
            if (name.equalsIgnoreCase (names[i]) || name.equalsIgnoreCase (flats[i]))
                return i;

        return -1;
    }

    // Parses a chord symbol such as "Cmaj7", "F#m7b5" or "Am7/G" into the
    // engine's Chord. nullopt for an unknown root *or quality*: an unknown
    // quality used to fall back silently to a major triad (37% of the
    // ChordSeqAI vocabulary). See cs::normalizeChordQuality.
    inline std::optional<cs::Chord> parseChordSymbol (const juce::String& text)
    {
        return cs::parseChordSymbolStrict (text.toStdString());
    }

    inline cs::Voicing voicingFor (const cs::Chord& chord, const cs::Voicing* previous,
                            const std::vector<std::pair<std::string, double>>& blend,
                            cs::VoicingStyle fallback)
    {
        const auto candidates = cs::generateVoicingCandidates (chord, 4);

        if (candidates.empty())
        {
            cs::Voicing fallbackVoicing;
            fallbackVoicing.rootPc = chord.rootPc;
            fallbackVoicing.notes = { 60 + chord.rootPc, 64 + chord.rootPc, 67 + chord.rootPc };
            fallbackVoicing.bassNote = fallbackVoicing.notes.front();
            return fallbackVoicing;
        }

        // Preview/export pick the heaviest blended voicing style deterministically.
        cs::VoicingStyle target = fallback;
        double best = -1.0;

        for (const auto& b : blend)
        {
            cs::VoicingStyle style;

            if (cs::voicingStyleFromId (b.first, style) && b.second > best)
            {
                best = b.second;
                target = style;
            }
        }

        std::vector<cs::Voicing> preferred;

        for (const auto& v : candidates)
            if (v.style == target)
                preferred.push_back (v);

        return cs::pickBestVoicing (preferred.empty() ? candidates : preferred, previous);
    }

    inline bool writeSampleToWav (const cs::Sample& sample, const juce::File& file)
    {
        file.deleteFile();

        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;

        // 24-bit PCM unless the audio peaks above 0 dBFS (normalize + gain, a
        // hot resample): integer WAV would hard-clip it on reload, so those
        // are written as 32-bit float.
        float peak = 0.0f;

        for (int ch = 0; ch < juce::jlimit (1, 2, sample.numChannels()); ++ch)
            peak = juce::jmax (peak, sample.buffer.getMagnitude (ch, 0, sample.numSamples()));

        const bool needsFloat = peak > 1.0f;

        auto options = juce::AudioFormatWriterOptions {}
                           .withSampleRate (sample.sampleRate)
                           .withNumChannels (juce::jlimit (1, 2, sample.numChannels()))
                           .withBitsPerSample (needsFloat ? 32 : 24)
                           .withSampleFormat (needsFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                         : juce::AudioFormatWriterOptions::SampleFormat::integral);

        auto writer = wav.createWriterFor (stream, options);

        if (writer == nullptr)
            return false;

        // A short write (disk full, locked file, >4 GB) must not be recorded as a
        // successful save: the caller persists this filename into the .csk, so a
        // header-only WAV here silently produced an unloadable project.
        const auto wrote = writer->writeFromAudioSampleBuffer (sample.buffer, 0, sample.numSamples());

        if (! wrote)
            file.deleteFile();

        return wrote;
    }
}
