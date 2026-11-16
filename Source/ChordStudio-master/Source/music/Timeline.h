#pragma once

#include "Sequence.h"
#include <functional>
#include <string>
#include <vector>

namespace cs
{
    // The user-owned half of the song: clips placed on the shared beat clock.
    //
    // The generated arrangement (cs::buildSequence) is derived state and is
    // rebuilt from the chord engine whenever a setting changes; anything the
    // user plays or draws must not live there or a regenerate would erase it.
    // Clips live here instead, are saved with the project, and are compiled
    // into the flat Sequence the transport plays (compileInto), so the audio
    // thread and the offline bounce keep reading one event vector.
    //
    // Everything is in beats from the song start (0-based), the same clock as
    // the transport playhead, so a Rompler, the CS-6 synth, a hosted VST and
    // the drum machine all place material against one grid.

    constexpr int kTimelineChannels = 16;   // mixer channels (AudioEngine::kNumTracks)

    struct ClipNote
    {
        double startBeat = 0.0;       // within the clip, 0-based
        double durationBeats = 1.0;
        int midi = 60;
        int velocity = 100;
    };

    struct MidiClip
    {
        int id = 0;
        int channel = 0;              // mixer channel 0..kTimelineChannels-1
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        bool muted = false;
        std::string name;
        std::vector<ClipNote> notes;
    };

    // A drum pattern placed on the timeline. Data only for now: the drum
    // engine still plays its own pattern/chain (phase 2 wires these in).
    struct DrumClip
    {
        int id = 0;
        int pattern = 0;              // pattern bank index
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        bool muted = false;
    };

    // An audio file on a channel lane. Plays at the file's own speed; beats
    // only place it. offsetSeconds is where in the file the clip starts.
    struct AudioClip
    {
        int id = 0;
        int channel = 0;
        double startBeat = 0.0;
        double lengthBeats = 4.0;
        bool muted = false;
        std::string path;             // absolute file path
        double offsetSeconds = 0.0;
        double gainDb = 0.0;          // -60..+12
        double fadeInBeats = 0.0;
        double fadeOutBeats = 0.0;
        int warp = 0;                 // kAudioWarpOff / Repitch / Stretch
        double sourceBpm = 0.0;       // > 0 when warped

        // Source seconds per song beat at `songTempo`.
        double secondsPerBeat (double songTempo) const noexcept
        {
            return warp != 0 && sourceBpm > 0.0 ? 60.0 / sourceBpm : 60.0 / (songTempo > 0.0 ? songTempo : 120.0);
        }
    };

    constexpr int kAudioWarpOff = 0;
    constexpr int kAudioWarpRepitch = 1;
    constexpr int kAudioWarpStretch = 2;

    // One stretch of a block (or bounce chunk) where a drum clip is active.
    struct DrumSegment
    {
        int pattern = 0;
        int startSample = 0;
        int endSample = 0;
        double beatsIntoClip = 0.0;   // song position minus the clip's start, at startSample
    };

    // Splits beats [rangeStart, rangeEnd), which occupy samples
    // [sampleStart, sampleEnd) at `samplesPerBeat`, at every drum-clip edge and
    // returns the stretches where a clip is active (gaps are omitted). Where
    // clips overlap the one that starts latest wins. Segments are contiguous
    // and the last ends exactly on sampleEnd. Returns how many were written.
    int computeDrumSegments (const std::vector<DrumPlacement>& clips, double rangeStart, double rangeEnd,
                             int sampleStart, int sampleEnd, double samplesPerBeat,
                             DrumSegment* out, int maxOut);

    // A named position on the timeline (MPC locator). Song Mode uses these as
    // sections; the UI also uses them for navigation and loop points.
    struct Marker
    {
        int id = 0;
        double beat = 0.0;
        std::string name;
    };

    // One step of the single-timeline song: play the section starting at
    // `markerId` (up to the next marker, or the timeline end) `repeats` times.
    struct SongStep
    {
        int markerId = 0;
        int repeats = 1;
    };

    class Timeline
    {
    public:
        static constexpr int kMaxClips = 4096;
        static constexpr int kMaxNotes = 400000;   // across all clips

        const std::vector<MidiClip>& midiClips() const noexcept { return midi; }
        const std::vector<DrumClip>& drumClips() const noexcept { return drums; }
        const std::vector<AudioClip>& audioClips() const noexcept { return audio; }
        const std::vector<Marker>& markers() const noexcept { return markerList; }
        const AudioClip* findAudioClip (int id) const noexcept;
        bool empty() const noexcept { return midi.empty() && drums.empty() && audio.empty(); }
        void clear();

        // --- markers (locators) ---
        // Returns the new marker id, or 0 when full / out of range. Beat is
        // clamped to [0, 1e6].
        int addMarker (double beat, const std::string& name = {});
        bool moveMarker (int id, double beat);
        bool renameMarker (int id, const std::string& name);
        bool removeMarker (int id);

        // --- song (single timeline) ---
        const std::vector<SongStep>& song() const noexcept { return songSteps; }
        // Appends a step (repeats clamped 1..64). Returns false when full/unknown marker.
        bool addSongStep (int markerId, int repeats);
        bool setSongStep (int index, int markerId, int repeats);
        bool removeSongStep (int index);
        void clearSong() { songSteps.clear(); }

        // Returns the new clip id, or 0 when full / invalid.
        int addMidiClip (int channel, double startBeat, double lengthBeats, const std::string& name = {});
        int addDrumClip (int pattern, double startBeat, double lengthBeats);
        // `path` must be non-empty and free of line breaks.
        int addAudioClip (int channel, double startBeat, double lengthBeats, const std::string& path,
                          double offsetSeconds = 0.0, int warp = kAudioWarpOff, double sourceBpm = 0.0);
        // Warp mode + source tempo (20..400, required when warp is on).
        bool setAudioClipWarp (int clipId, int warp, double sourceBpm);
        // Points every audio clip using `from` at `to`; returns how many.
        int relinkAudio (const std::string& from, const std::string& to);
        // Rewrites every audio clip path through `map` (project save/load).
        void mapAudioPaths (const std::function<std::string (const std::string&)>& map);
        // gainDb clamped to -60..+12; fades clamped to 0..clip length.
        bool setAudioClipParams (int clipId, double gainDb, double fadeInBeats, double fadeOutBeats);
        // Moves an audio clip's left edge to `newStartBeat` keeping the audio
        // where it is in time: the file offset follows (at `songTempo`, or the
        // clip's source tempo when warped). Refused if it would start before
        // the file or leave the clip empty.
        bool trimAudioClipStart (int clipId, double newStartBeat, double songTempo);

        // A live take: one clip per channel, starting on the bar the first
        // note fell in and ending on the bar after the last note ends, so
        // clip edges sit on bars. Returns the number of notes stored.
        int addRecordedTake (const std::vector<RecordedNote>& notes, int beatsPerBar);

        bool addNote (int clipId, const ClipNote& note);
        bool removeNote (int clipId, int noteIndex);
        // Replaces a note (re-sorted); returns its new index or -1.
        int setNote (int clipId, int noteIndex, const ClipNote& note);
        // Copies a clip (notes included) to sit right after the original;
        // returns the new id or 0.
        int duplicateClip (int clipId);
        // Splits a clip at an absolute beat strictly inside it; returns the id
        // of the right-hand clip or 0. Notes are assigned by their start (a
        // note that crosses the cut is cut at it); a split drum clip's right
        // half restarts its pattern at the cut.
        // An audio clip's right half advances its file offset by the cut
        // (at `songTempo`, or the clip's source tempo when warped).
        int splitClip (int clipId, double atBeat, double songTempo = 120.0);
        bool setDrumClipPattern (int clipId, int pattern);
        bool moveClip (int clipId, double startBeat);
        bool resizeClip (int clipId, double lengthBeats);
        bool setClipChannel (int clipId, int channel);
        bool setClipMuted (int clipId, bool muted);
        bool removeClip (int clipId);

        // Last beat any clip reaches (0 when empty).
        double endBeat() const noexcept;

        // Appends this timeline's notes to `seq` as NoteEvents (bar/beat from
        // seq.beatsPerBar), clipping notes to their clip, and extends
        // seq.totalBars to cover the clips. Muted clips are skipped.
        void compileInto (Sequence& seq) const;

        // Compact line text for the project file; fromText validates every
        // field (untrusted input) and leaves `out` empty on failure.
        std::string toText() const;
        static bool fromText (const std::string& text, Timeline& out, std::string& error);

    private:
        MidiClip* findMidi (int id);
        AudioClip* findAudio (int id);
        Marker* findMarker (int id);
        int clipCount() const noexcept { return (int) (midi.size() + drums.size() + audio.size()); }
        int allocateId() noexcept { return nextId++; }
        int noteCount() const noexcept;

        std::vector<MidiClip> midi;
        std::vector<DrumClip> drums;
        std::vector<AudioClip> audio;
        std::vector<Marker> markerList;
        std::vector<SongStep> songSteps;
        int nextId = 1;
    };
}
