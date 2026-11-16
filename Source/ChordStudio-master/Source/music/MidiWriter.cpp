#include "MidiWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace cs
{
    namespace
    {
        constexpr int kPPQ = 480;

        // Channel 10 (index 9) is reserved for percussion by General MIDI, so a
        // melodic part placed there would play as drums in most DAWs.
        constexpr int kDrumChannel = 9;
        constexpr int kNumChannels = 16;

        void writeU16 (std::vector<uint8_t>& out, uint32_t v)
        {
            out.push_back ((uint8_t) ((v >> 8) & 0xff));
            out.push_back ((uint8_t) (v & 0xff));
        }

        void writeU32 (std::vector<uint8_t>& out, uint32_t v)
        {
            out.push_back ((uint8_t) ((v >> 24) & 0xff));
            out.push_back ((uint8_t) ((v >> 16) & 0xff));
            out.push_back ((uint8_t) ((v >> 8) & 0xff));
            out.push_back ((uint8_t) (v & 0xff));
        }

        void writeVarLen (std::vector<uint8_t>& out, uint32_t value)
        {
            uint8_t buffer[5];
            int n = 0;
            buffer[n++] = (uint8_t) (value & 0x7f);

            while ((value >>= 7) > 0)
                buffer[n++] = (uint8_t) ((value & 0x7f) | 0x80);

            while (n > 0)
                out.push_back (buffer[--n]);
        }

        struct RawEvent
        {
            uint32_t tick = 0;
            int order = 0;              // 0 = off/meta, 1 = on
            std::vector<uint8_t> bytes;
        };

        // A meta event's length is a variable-length quantity, not a single
        // byte. Writing it raw produced a corrupt file for any text of 128
        // characters or more, and silently truncated past 255.
        RawEvent metaEvent (uint8_t type, const uint8_t* data, size_t size)
        {
            RawEvent e;
            e.tick = 0;
            e.order = 0;
            e.bytes = { 0xFF, type };
            writeVarLen (e.bytes, (uint32_t) size);
            e.bytes.insert (e.bytes.end(), data, data + size);
            return e;
        }

        RawEvent textMeta (uint8_t type, const std::string& text)
        {
            // Meta text is bounded so one long name cannot dominate the file.
            const std::string clipped = text.size() > 8192 ? text.substr (0, 8192) : text;
            return metaEvent (type,
                              reinterpret_cast<const uint8_t*> (clipped.data()),
                              clipped.size());
        }

        int64_t absTick (const NoteEvent& ev, int beatsPerBar)
        {
            const double beats = (double) (ev.bar - 1) * (double) beatsPerBar + (ev.beat - 1.0);
            return (int64_t) std::llround (beats * (double) kPPQ);
        }

        // Every part used to emit on channel 0, so each track's program change
        // overwrote the previous one and all of them shared a single channel's
        // state. One channel per part, skipping the GM drum channel.
        int channelForTrack (int track)
        {
            const int wrapped = track % (kNumChannels - 1);
            return wrapped < kDrumChannel ? wrapped : wrapped + 1;
        }

        void appendChunk (std::vector<uint8_t>& file, std::vector<RawEvent> events)
        {
            std::stable_sort (events.begin(), events.end(),
                              [] (const RawEvent& a, const RawEvent& b)
                              {
                                  if (a.tick != b.tick) return a.tick < b.tick;
                                  return a.order < b.order;
                              });

            std::vector<uint8_t> payload;
            uint32_t previous = 0;

            for (const auto& re : events)
            {
                writeVarLen (payload, re.tick - previous);
                previous = re.tick;
                payload.insert (payload.end(), re.bytes.begin(), re.bytes.end());
            }

            // End of track
            writeVarLen (payload, 0);
            payload.push_back (0xFF);
            payload.push_back (0x2F);
            payload.push_back (0x00);

            const char* mtrk = "MTrk";
            file.insert (file.end(), mtrk, mtrk + 4);
            writeU32 (file, (uint32_t) payload.size());
            file.insert (file.end(), payload.begin(), payload.end());
        }
    }

    bool writeMidiFile (const Sequence& sequence, const std::string& path)
    {
        const int beatsPerBar = sequence.beatsPerBar > 0 ? sequence.beatsPerBar : 4;

        // At least one part, even for a sequence that declares no track names:
        // events were previously folded into trackEvents[0] of an empty vector,
        // which is a straight out-of-bounds write.
        const int numParts = std::max (1, (int) sequence.trackNames.size());

        std::vector<std::vector<RawEvent>> partEvents ((size_t) numParts);

        for (const auto& ev : sequence.events)
        {
            const int t = (ev.track >= 0 && ev.track < numParts) ? ev.track : 0;
            const int channel = channelForTrack (t);
            const int64_t start = absTick (ev, beatsPerBar);
            const int64_t end = start + (int64_t) std::llround (ev.durationBeats * (double) kPPQ);
            const uint8_t note = (uint8_t) std::max (0, std::min (127, ev.midi));
            const uint8_t vel = (uint8_t) std::max (1, std::min (127, ev.velocity));

            RawEvent on;
            on.tick = (uint32_t) std::max<int64_t> (0, start);
            on.order = 1;
            on.bytes = { (uint8_t) (0x90 | channel), note, vel };
            partEvents[(size_t) t].push_back (std::move (on));

            RawEvent off;
            // A zero-length note would otherwise emit its off before its on.
            off.tick = (uint32_t) std::max<int64_t> (start + 1, end);
            off.order = 0;
            off.bytes = { (uint8_t) (0x80 | channel), note, 0x40 };
            partEvents[(size_t) t].push_back (std::move (off));
        }

        // Format 1, with a conductor track carrying tempo, time signature and
        // the sequence name, then one track per part. Tempo used to live inside
        // the first part's note track, which is legal but awkward for any tool
        // that expects the conventional layout.
        std::vector<uint8_t> file;
        const char* magic = "MThd";
        file.insert (file.end(), magic, magic + 4);
        writeU32 (file, 6);
        writeU16 (file, 1);                              // format 1
        writeU16 (file, (uint32_t) (numParts + 1));      // + conductor
        writeU16 (file, (uint32_t) kPPQ);

        {
            std::vector<RawEvent> conductor;
            conductor.push_back (textMeta (0x03, sequence.name));

            const uint32_t usPerQuarter = (uint32_t) (60000000.0 / std::max (20.0, sequence.tempo));
            const uint8_t tempoBytes[3] = { (uint8_t) ((usPerQuarter >> 16) & 0xff),
                                            (uint8_t) ((usPerQuarter >> 8) & 0xff),
                                            (uint8_t) (usPerQuarter & 0xff) };
            conductor.push_back (metaEvent (0x51, tempoBytes, 3));

            const uint8_t timeSig[4] = { (uint8_t) std::min (255, beatsPerBar), 0x02, 0x18, 0x08 };
            conductor.push_back (metaEvent (0x58, timeSig, 4));

            appendChunk (file, std::move (conductor));
        }

        const uint8_t programs[3] = { 0, 33, 4 };

        for (int t = 0; t < numParts; ++t)
        {
            auto chunk = std::move (partEvents[(size_t) t]);
            const int channel = channelForTrack (t);

            // The part's own name, which was never written before -- every
            // exported track arrived in the DAW unnamed.
            if (t < (int) sequence.trackNames.size())
                chunk.push_back (textMeta (0x03, sequence.trackNames[(size_t) t]));

            RawEvent program;
            program.tick = 0;
            program.order = 0;
            program.bytes = { (uint8_t) (0xC0 | channel), t < 3 ? programs[t] : (uint8_t) 0 };
            chunk.push_back (std::move (program));

            appendChunk (file, std::move (chunk));
        }

        std::ofstream out (path, std::ios::binary);

        if (! out.is_open())
            return false;

        out.write (reinterpret_cast<const char*> (file.data()), (std::streamsize) file.size());
        return out.good();
    }
}
