#include "MidiChordImport.h"

#include "chords/ChordDetector.h"

#include <algorithm>
#include <map>
#include <vector>

namespace cs
{
    namespace
    {
        constexpr juce::int64 kMaxMidiBytes = 16 * 1024 * 1024;
        constexpr int kMaxNotes = 200000;
        // Timestamps are attacker-controlled (a single 0x0FFFFFFF delta at a
        // low PPQN reaches billions of beats). Cap the beat axis so detection
        // has a bounded span to scan; 1e5 beats is ~58 hours at 120 bpm.
        constexpr double kMaxBeats = 1.0e5;
        constexpr int kGmDrumChannel = 10;   // 1-based, as juce::MidiMessage reports it
        constexpr double kFallbackSecondsPerQuarter = 0.5; // 120 bpm, for SMPTE files

        // Seconds per quarter note from the file's first tempo event, else 120 bpm.
        double secondsPerQuarter (const juce::MidiFile& midi)
        {
            for (int t = 0; t < midi.getNumTracks(); ++t)
            {
                const auto* track = midi.getTrack (t);

                for (int i = 0; i < track->getNumEvents(); ++i)
                {
                    const auto& message = track->getEventPointer (i)->message;

                    if (message.isTempoMetaEvent())
                        return message.getTempoSecondsPerQuarterNote();
                }
            }

            return kFallbackSecondsPerQuarter;
        }
    }

    bool importProgressionFromMidi (const juce::File& file, Progression& out, juce::String& error)
    {
        error.clear();
        out = Progression {};

        if (! file.existsAsFile())
        {
            error = "MIDI file not found";
            return false;
        }

        if (file.getSize() > kMaxMidiBytes)
        {
            error = "MIDI file too large";
            return false;
        }

        juce::FileInputStream input (file);

        if (! input.openedOk())
        {
            error = "Cannot open " + file.getFileName();
            return false;
        }

        juce::MidiFile midi;

        if (! midi.readFrom (input))
        {
            error = "Not a valid MIDI file";
            return false;
        }

        const int timeFormat = (int) midi.getTimeFormat();
        const bool smpte = timeFormat < 0;

        double secondsPerBeat = 0.0;

        if (smpte)
        {
            midi.convertTimestampTicksToSeconds();
            secondsPerBeat = secondsPerQuarter (midi);
        }

        const double ticksPerBeat = smpte ? 0.0 : (double) juce::jmax (1, timeFormat);

        const auto toBeats = [smpte, ticksPerBeat, secondsPerBeat] (double stamp)
        {
            return smpte ? stamp / juce::jmax (1e-6, secondsPerBeat) : stamp / ticksPerBeat;
        };

        std::vector<DetectedNote> notes;
        std::map<juce::uint32, std::pair<double, int>> active; // (channel<<7)|note -> (start, velocity)

        for (int t = 0; t < midi.getNumTracks(); ++t)
        {
            const auto* track = midi.getTrack (t);

            for (int i = 0; i < track->getNumEvents(); ++i)
            {
                const auto& message = track->getEventPointer (i)->message;

                // Percussion lives on GM channel 10; drum hits are not harmony.
                if (message.getChannel() == kGmDrumChannel)
                    continue;

                const int note = message.getNoteNumber();
                const juce::uint32 key = ((juce::uint32) message.getChannel() << 7)
                                             | (juce::uint32) (note & 0x7f);
                const double beat = juce::jlimit (0.0, kMaxBeats,
                                                  toBeats (message.getTimeStamp()));

                if (message.isNoteOn())
                {
                    if (active.size() > (size_t) kMaxNotes)
                        continue;

                    active[key] = { beat, message.getVelocity() };
                }
                else if (message.isNoteOff())
                {
                    const auto found = active.find (key);

                    if (found == active.end())
                        continue;

                    DetectedNote n;
                    n.startBeat = found->second.first;
                    n.durationBeats = std::max (0.05, beat - found->second.first);
                    n.midi = note;
                    n.velocity = found->second.second;
                    notes.push_back (n);
                    active.erase (found);

                    if ((int) notes.size() >= kMaxNotes)
                        break;
                }
            }
        }

        if (notes.empty())
        {
            error = "No playable notes found in " + file.getFileName();
            return false;
        }

        if (! detectProgression (notes, out))
        {
            error = "No chords detected in " + file.getFileName();
            return false;
        }

        out.name = file.getFileNameWithoutExtension().toStdString();
        return true;
    }
}
