#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cs
{
    struct NoteEvent
    {
        int track = 0;          // 0 comp, 1 bass, 2 melody
        int bar = 1;
        double beat = 1.0;      // 1-based; fractional after swing/humanize
        int midi = 60;
        int velocity = 100;
        double durationBeats = 1.0;
    };

    // A drum pattern placed on the song: pattern bank index and the beat range
    // it plays over (patterns loop inside the range).
    struct DrumPlacement
    {
        int pattern = 0;
        double startBeat = 0.0;
        double lengthBeats = 4.0;
    };

    // An audio file placed on a mixer channel: `offsetSeconds` into the file
    // lines up with startBeat. Warp off: the file plays at its own speed.
    // Warped: the file's audio is `sourceBpm` music that follows the song
    // tempo, by resampling (repitch) or time-stretch (pitch kept).
    struct AudioPlacement
    {
        int channel = 0;
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        std::string path;
        double offsetSeconds = 0.0;
        double gain = 1.0;            // linear
        double fadeInBeats = 0.0;
        double fadeOutBeats = 0.0;
        int warp = 0;                 // AudioWarp: 0 off, 1 repitch, 2 stretch
        double sourceBpm = 0.0;       // the tempo the file's beats are at (warp on)
    };

    struct Sequence
    {
        std::string name = "Untitled";
        // Monotonic publish id. The transport compares this, not the pointer, to
        // decide whether a published arrangement is new (the host allocates a
        // fresh Sequence per publish, so addresses can be recycled).
        std::uint64_t generation = 0;
        double tempo = 92.0;   // BPM; fractional so sampled loops lock (87.35)
        int beatsPerBar = 4;
        int totalBars = 0;
        std::vector<NoteEvent> events;
        // Drum clips from the timeline. When non-empty the drum machine plays
        // these (and nothing before the first clip); when empty it free-runs.
        std::vector<DrumPlacement> drumClips;
        // Audio clips from the timeline (unmuted only), earliest first.
        std::vector<AudioPlacement> audioClips;
        // Song Mode order: source beat ranges played in this order, each with a
        // repeat count (single-timeline song). Empty = normal timeline playback.
        struct SongSpan
        {
            double startBeat = 0.0;
            double lengthBeats = 1.0;
            int repeats = 1;
        };
        std::vector<SongSpan> songSpans;
        std::vector<std::string> trackNames { "Comp", "Bass", "Melody" };
    };

    // A note captured while the transport was recording: beats are measured
    // from the song start (0-based), like the transport playhead.
    struct RecordedNote
    {
        int track = 0;
        int midi = 60;
        int velocity = 100;
        double startBeat = 0.0;
        double endBeat = 0.0;
    };
}
