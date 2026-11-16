// Standalone tests for the MIDI writer, the control-surface map, and drum voice
// allocation. Pure C++ -- no JUCE -- so these run anywhere the theory tests do.
//
// The writer is checked by parsing its output back byte by byte rather than by
// eyeballing a hex dump: a malformed length or a wrong status nibble produces a
// file that opens in some DAWs and silently misbehaves in others.
#include "midi/MidiMapData.h"
#include "music/MidiWriter.h"
#include "music/Sequence.h"
#include "drums/VoiceAllocator.h"

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    int checks = 0;
    int failures = 0;

    void check (bool condition, const std::string& label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("  FAIL: %s\n", label.c_str());
        }
    }

    // ---- A minimal SMF reader, used only to verify what we wrote -----------

    struct MidiEvent
    {
        uint32_t tick = 0;
        std::vector<uint8_t> bytes;   // channel message, or FF <type> <data>
        uint8_t metaType = 0;         // 0 when not a meta event
        std::string text;             // meta payload as text
    };

    struct MidiTrack
    {
        std::vector<MidiEvent> events;
    };

    struct MidiDoc
    {
        int format = 0;
        int numTracks = 0;
        int ppq = 0;
        std::vector<MidiTrack> tracks;
        bool ok = false;
        std::string error;
    };

    struct Reader
    {
        const std::vector<uint8_t>& d;
        size_t p = 0;
        bool bad = false;

        explicit Reader (const std::vector<uint8_t>& data) : d (data) {}

        uint8_t u8()
        {
            if (p >= d.size()) { bad = true; return 0; }
            return d[p++];
        }

        uint32_t u16() { const uint32_t a = u8(); return (a << 8) | u8(); }
        uint32_t u32() { const uint32_t a = u16(); return (a << 16) | u16(); }

        uint32_t varLen()
        {
            uint32_t value = 0;

            for (int i = 0; i < 4; ++i)
            {
                const uint8_t b = u8();
                value = (value << 7) | (uint32_t) (b & 0x7f);

                if ((b & 0x80) == 0)
                    return value;
            }

            bad = true;
            return value;
        }

        std::string tag()
        {
            std::string s;
            for (int i = 0; i < 4; ++i) s += (char) u8();
            return s;
        }
    };

    MidiDoc parseMidi (const std::string& path)
    {
        MidiDoc doc;
        std::ifstream in (path, std::ios::binary);

        if (! in.is_open()) { doc.error = "cannot open"; return doc; }

        const std::vector<uint8_t> data ((std::istreambuf_iterator<char> (in)),
                                         std::istreambuf_iterator<char>());
        Reader r (data);

        if (r.tag() != "MThd") { doc.error = "no MThd"; return doc; }
        if (r.u32() != 6)      { doc.error = "bad header length"; return doc; }

        doc.format = (int) r.u16();
        doc.numTracks = (int) r.u16();
        doc.ppq = (int) r.u16();

        for (int t = 0; t < doc.numTracks; ++t)
        {
            if (r.tag() != "MTrk") { doc.error = "no MTrk"; return doc; }

            const uint32_t length = r.u32();
            const size_t endOfTrack = r.p + length;
            MidiTrack track;
            uint32_t tick = 0;
            uint8_t runningStatus = 0;

            while (r.p < endOfTrack && ! r.bad)
            {
                tick += r.varLen();
                MidiEvent e;
                e.tick = tick;

                uint8_t status = r.u8();

                if (status < 0x80)
                {
                    // Running status: reuse the previous status byte.
                    if (runningStatus == 0) { doc.error = "data byte with no status"; return doc; }
                    --r.p;
                    status = runningStatus;
                }

                if (status == 0xFF)
                {
                    e.metaType = r.u8();
                    const uint32_t len = r.varLen();

                    for (uint32_t i = 0; i < len; ++i)
                    {
                        const uint8_t b = r.u8();
                        e.bytes.push_back (b);
                        e.text += (char) b;
                    }

                    if (e.metaType == 0x2F) { track.events.push_back (e); break; }
                }
                else
                {
                    runningStatus = status;
                    e.bytes.push_back (status);
                    const uint8_t high = status & 0xF0;
                    const int dataBytes = (high == 0xC0 || high == 0xD0) ? 1 : 2;

                    for (int i = 0; i < dataBytes; ++i)
                        e.bytes.push_back (r.u8());
                }

                track.events.push_back (e);
            }

            if (r.p != endOfTrack) { doc.error = "track length mismatch"; return doc; }

            doc.tracks.push_back (std::move (track));
        }

        doc.ok = ! r.bad && r.p == data.size();

        if (! doc.ok && doc.error.empty())
            doc.error = "trailing or truncated data";

        return doc;
    }

    std::string tempPath (const char* name)
    {
        return (std::filesystem::temp_directory_path() / name).string();
    }

    cs::Sequence makeSequence()
    {
        cs::Sequence s;
        s.name = "Test Song";
        s.tempo = 120;
        s.beatsPerBar = 4;
        s.totalBars = 1;
        s.trackNames = { "Comp", "Bass", "Melody" };

        for (int t = 0; t < 3; ++t)
        {
            cs::NoteEvent e;
            e.track = t;
            e.bar = 1;
            e.beat = 1.0 + t;
            e.midi = 60 + t;
            e.velocity = 100;
            e.durationBeats = 1.0;
            s.events.push_back (e);
        }

        return s;
    }
}

int main()
{
    using namespace cs;

    // --- MIDI writer: structure -------------------------------------------
    {
        const auto path = tempPath ("cs_writer_basic.mid");
        check (writeMidiFile (makeSequence(), path), "writer reports success");

        const auto doc = parseMidi (path);
        check (doc.ok, "output parses cleanly as an SMF (" + doc.error + ")");
        check (doc.format == 1, "format 1");
        check (doc.ppq == 480, "480 ticks per quarter note");
        // One conductor track carrying tempo/time signature, plus one per part.
        check (doc.numTracks == 4, "conductor track + one track per part");
        check ((int) doc.tracks.size() == doc.numTracks, "header track count matches the chunks");

        std::filesystem::remove (path);
    }

    // --- MIDI writer: the conductor track ----------------------------------
    {
        const auto path = tempPath ("cs_writer_conductor.mid");
        writeMidiFile (makeSequence(), path);
        const auto doc = parseMidi (path);

        bool hasTempo = false, hasTimeSig = false;
        std::string name;

        for (const auto& e : doc.tracks[0].events)
        {
            if (e.metaType == 0x51 && e.bytes.size() == 3)
            {
                hasTempo = true;
                const uint32_t us = ((uint32_t) e.bytes[0] << 16)
                                  | ((uint32_t) e.bytes[1] << 8)
                                  | (uint32_t) e.bytes[2];
                check (us == 500000, "120 bpm is 500000 microseconds per quarter");
            }

            if (e.metaType == 0x58 && e.bytes.size() == 4)
            {
                hasTimeSig = true;
                check (e.bytes[0] == 4, "time signature numerator is the beats per bar");
            }

            if (e.metaType == 0x03)
                name = e.text;
        }

        check (hasTempo, "conductor track carries the tempo");
        check (hasTimeSig, "conductor track carries the time signature");
        check (name == "Test Song", "conductor track is named after the sequence");

        // No notes belong on the conductor track.
        bool anyNote = false;
        for (const auto& e : doc.tracks[0].events)
            if (! e.bytes.empty() && (e.bytes[0] & 0xF0) == 0x90)
                anyNote = true;
        check (! anyNote, "conductor track holds no notes");

        std::filesystem::remove (path);
    }

    // --- MIDI writer: one channel per part ---------------------------------
    {
        // Every part used to emit on channel 0, so each track's program change
        // clobbered the one before it.
        const auto path = tempPath ("cs_writer_channels.mid");
        writeMidiFile (makeSequence(), path);
        const auto doc = parseMidi (path);

        std::vector<int> channels;

        for (size_t t = 1; t < doc.tracks.size(); ++t)
            for (const auto& e : doc.tracks[t].events)
                if (! e.bytes.empty() && (e.bytes[0] & 0xF0) == 0x90)
                    channels.push_back (e.bytes[0] & 0x0F);

        check (channels.size() == 3, "one note-on per part");
        check (channels[0] == 0 && channels[1] == 1 && channels[2] == 2,
               "parts land on their own channels");

        // Each part's name reaches the file.
        std::vector<std::string> names;
        for (size_t t = 1; t < doc.tracks.size(); ++t)
            for (const auto& e : doc.tracks[t].events)
                if (e.metaType == 0x03)
                    names.push_back (e.text);

        check (names.size() == 3 && names[0] == "Comp" && names[1] == "Bass"
                   && names[2] == "Melody",
               "each part carries its own track name");

        std::filesystem::remove (path);
    }

    // --- MIDI writer: the GM drum channel is left alone --------------------
    {
        auto s = makeSequence();
        s.trackNames.clear();
        s.events.clear();

        for (int t = 0; t < 12; ++t)
        {
            s.trackNames.push_back ("Part " + std::to_string (t));
            cs::NoteEvent e;
            e.track = t;
            e.midi = 60;
            s.events.push_back (e);
        }

        const auto path = tempPath ("cs_writer_gm.mid");
        writeMidiFile (s, path);
        const auto doc = parseMidi (path);

        bool usedDrumChannel = false;

        for (size_t t = 1; t < doc.tracks.size(); ++t)
            for (const auto& e : doc.tracks[t].events)
                if (! e.bytes.empty() && (e.bytes[0] & 0x0F) == 9
                    && (e.bytes[0] & 0x80) != 0)
                    usedDrumChannel = true;

        check (! usedDrumChannel, "melodic parts skip the GM percussion channel");
        std::filesystem::remove (path);
    }

    // --- MIDI writer: a long name must not corrupt the file ----------------
    {
        // The track-name length used to be written as one raw byte, so any name
        // of 128 characters or more produced a file no reader could parse.
        auto s = makeSequence();
        s.name = std::string (400, 'A');
        s.trackNames[0] = std::string (300, 'B');

        const auto path = tempPath ("cs_writer_longname.mid");
        check (writeMidiFile (s, path), "writer handles a long name");

        const auto doc = parseMidi (path);
        check (doc.ok, "long names still produce a parseable file (" + doc.error + ")");

        bool found = false;
        for (const auto& e : doc.tracks[0].events)
            if (e.metaType == 0x03 && e.text.size() == 400)
                found = true;
        check (found, "the long name survives intact");

        std::filesystem::remove (path);
    }

    // --- MIDI writer: degenerate input -------------------------------------
    {
        // A sequence with events but no declared parts used to index an empty
        // vector and segfault.
        cs::Sequence s;
        s.trackNames.clear();
        cs::NoteEvent e;
        e.track = 0;
        s.events.push_back (e);

        const auto path = tempPath ("cs_writer_notracks.mid");
        check (writeMidiFile (s, path), "a sequence with no declared parts still writes");

        const auto doc = parseMidi (path);
        check (doc.ok, "and the result is a valid file (" + doc.error + ")");
        check (doc.numTracks == 2, "one conductor track plus a synthesised part");

        std::filesystem::remove (path);
    }

    // --- MIDI writer: zero-length notes ------------------------------------
    {
        cs::Sequence s;
        s.trackNames = { "Comp" };
        cs::NoteEvent e;
        e.durationBeats = 0.0;
        s.events.push_back (e);

        const auto path = tempPath ("cs_writer_zerolen.mid");
        writeMidiFile (s, path);
        const auto doc = parseMidi (path);
        check (doc.ok, "a zero-length note still writes a valid file");

        uint32_t onTick = 0, offTick = 0;
        for (const auto& ev : doc.tracks[1].events)
        {
            if (ev.bytes.empty()) continue;
            if ((ev.bytes[0] & 0xF0) == 0x90) onTick = ev.tick;
            if ((ev.bytes[0] & 0xF0) == 0x80) offTick = ev.tick;
        }

        check (offTick > onTick, "a zero-length note still ends after it starts");
        std::filesystem::remove (path);
    }

    // --- Control map: defaults must not collide ----------------------------
    {
        MidiMapData map;

        // Erase defaulted to CC 21, which is also fader 2 in this unit's own
        // layout, and faders resolve first -- so the binding was dead weight
        // that only made fader 2 ambiguous.
        check (map.faderIndexForCc (21, 1) == 1, "CC 21 is fader 2");
        check (map.functionIndexForCc (21, 1) < 0, "CC 21 is not also a function");

        int collisions = 0;

        for (int cc = 1; cc <= 127; ++cc)
        {
            int owners = 0;
            if (map.faderIndexForCc (cc, 1) >= 0) ++owners;
            if (map.knobIndexForCc (cc, 1) >= 0) ++owners;
            if (map.switchIndexForCc (cc, 1) >= 0) ++owners;
            if (map.transportIndexForCc (cc, 1) >= 0) ++owners;
            if (map.functionIndexForCc (cc, 1) >= 0) ++owners;
            if (owners > 1) ++collisions;
        }

        check (collisions == 0, "no CC in the default map is claimed by two controls");
    }

    // --- Control map: CC 0 means unassigned --------------------------------
    {
        MidiMapData map;
        check (map.functionIndexForCc (0, 1) < 0,
               "CC 0 does not match every unassigned function slot");
    }

    // --- Control map: channel filtering ------------------------------------
    {
        MidiMapData map;
        check (map.padIndexForNote (36, 7) == 0, "omni accepts any channel");

        map.channelFilter = 10;
        check (map.padIndexForNote (36, 10) == 0, "the filtered channel is accepted");
        check (map.padIndexForNote (36, 9) < 0, "other channels are rejected");
    }

    // --- Control map: rebinding replaces, never shadows ---------------------
    {
        MidiMapData map;
        const int fader2 = map.faderCc[1];

        const int cleared = map.clearCcBinding (fader2, "knob", 0);
        map.knobCc[0] = fader2;

        check (cleared == 1, "rebinding clears exactly the old owner");
        check (map.knobIndexForCc (fader2, 1) == 0, "the new owner responds");
        check (map.faderIndexForCc (fader2, 1) < 0, "the old owner no longer does");
        check (map.ccBindingName (fader2) == "knob0", "the map reports the new owner");
    }

    {
        MidiMapData map;
        const int padNote = map.padNotes[5];
        map.clearNoteBinding (padNote, "function", 2);
        map.functionNotes[2] = padNote;

        check (map.functionIndexForNote (padNote, 1) == 2, "the function responds");
        check (map.padIndexForNote (padNote, 1) < 0, "the pad that had the note gives it up");
    }

    // --- Control map: persistence ------------------------------------------
    {
        MidiMapData map;
        map.channelFilter = 3;
        map.padNotes[0] = 99;
        map.knobCc[2] = 77;
        map.functionNotes[1] = 64;

        MidiMapData restored;
        check (restored.fromText (map.toText()), "map round-trips through text");
        check (restored.channelFilter == 3, "channel filter survives");
        check (restored.padNotes[0] == 99, "pad note survives");
        check (restored.knobCc[2] == 77, "knob CC survives");
        check (restored.functionNotes[1] == 64, "function note survives");
    }

    {
        // A corrupt map used to be loaded verbatim. A channel filter of 99
        // matches nothing, so every message would be dropped with no clue why.
        MidiMapData map;
        check (map.fromText ("channel=99\npad=999,-7\nknob=300,-1,5,6\n"),
               "a corrupt map still loads");
        check (map.channelFilter == 0, "an impossible channel filter falls back to omni");
        check (map.padNotes[0] == -1, "an out-of-range pad note becomes unassigned");
        check (map.padNotes[1] == -1, "a negative pad note becomes unassigned");
        check (map.knobCc[0] == 0, "an out-of-range CC becomes unassigned");
        check (map.padIndexForNote (999, 1) < 0, "and nothing matches the junk");
    }

    // --- Control map: velocity curve + presets -----------------------------
    {
        MidiMapData map;
        check (map.velocityCurve == 1, "velocity curve defaults to linear");

        map.velocityCurve = 2;
        map.channelFilter = 5;

        MidiMapData restored;
        check (restored.fromText (map.toText()), "map with a velocity curve round-trips");
        check (restored.velocityCurve == 2, "velocity curve survives");
        check (restored.channelFilter == 5, "channel filter survives alongside it");

        MidiMapData bad;
        bad.fromText ("velocity=9\n");
        check (bad.velocityCurve == 1, "an out-of-range velocity curve falls back to linear");
    }

    {
        // clearBindings blanks everything so a fresh layout can be learned.
        MidiMapData map;
        map.clearBindings();

        check (map.padIndexForNote (36, 1) < 0, "cleared pads no longer match");
        check (map.knobIndexForCc (3, 1) < 0, "cleared knobs no longer match");
        check (map.faderIndexForCc (20, 1) < 0, "cleared faders no longer match");
        check (map.channelFilter == 0, "clearing resets the channel filter");

        // resetToDefaults brings the measured layout back.
        map.resetToDefaults();
        check (map.padIndexForNote (36, 1) == 0, "defaults restore pad 0 note 36");
        check (map.knobIndexForCc (3, 1) == 0, "defaults restore knob 0 CC 3");
        check (map.faderIndexForCc (20, 1) == 0, "defaults restore fader 0 CC 20");
    }

    // --- Voice allocation ---------------------------------------------------
    {
        VoiceAllocator a;
        check (a.activeCount() == 0, "starts with an empty pool");

        const int first = a.allocate (0);
        const int second = a.allocate (0);
        check (first != second, "a retrigger takes a free voice rather than cutting the last");
        check (a.activeCount() == 2, "both voices are accounted for");

        a.freeVoice (first);
        check (a.activeCount() == 1, "a finished voice returns to the pool");
        check (a.allocate (1) == first, "and is handed out again");
    }

    {
        // The engine now retires voices as the sampler finishes them. Without
        // that the pool saturated after kMaxVoices hits and every later trigger
        // stole a voice even with the pool silent.
        VoiceAllocator a;

        for (int i = 0; i < VoiceAllocator::kMaxVoices; ++i)
            a.allocate (i % 8);

        check (a.activeCount() == VoiceAllocator::kMaxVoices, "the pool fills up");

        for (int v = 0; v < VoiceAllocator::kMaxVoices; ++v)
            a.freeVoice (v);

        check (a.activeCount() == 0, "retiring every voice empties the pool");

        const int reused = a.allocate (3);
        check (a.isActive (reused) && a.padOf (reused) == 3,
               "the next hit gets a clean voice instead of stealing");
    }

    {
        // When the pool really is exhausted, the oldest voice of the same pad
        // goes first so a busy pad does not cut a different one short.
        VoiceAllocator a;
        const int oldestOnPad2 = a.allocate (2);
        a.allocate (2);

        for (int i = 2; i < VoiceAllocator::kMaxVoices; ++i)
            a.allocate (5);

        check (a.activeCount() == VoiceAllocator::kMaxVoices, "pool exhausted");
        check (a.allocate (2) == oldestOnPad2, "steals the oldest voice of the same pad");
    }

    {
        VoiceAllocator a;
        for (int i = 0; i < VoiceAllocator::kMaxVoices; ++i)
            a.allocate (1);

        // No voice of pad 7 exists, so the globally oldest is taken.
        const int stolen = a.allocate (7);
        check (stolen >= 0 && a.padOf (stolen) == 7, "falls back to the globally oldest voice");
    }

    {
        VoiceAllocator a;
        a.allocate (0);
        a.releaseAll();
        check (a.activeCount() == 0, "releaseAll empties the pool");
        check (a.padOf (0) < 0, "and clears pad ownership");
    }

    {
        // Out-of-range indices must not corrupt the pool.
        VoiceAllocator a;
        a.freeVoice (-1);
        a.freeVoice (VoiceAllocator::kMaxVoices);
        check (! a.isActive (-1) && ! a.isActive (VoiceAllocator::kMaxVoices),
               "out-of-range voices are inert");
        check (a.padOf (-1) < 0 && a.orderOf (-1) == 0, "and report nothing");
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
