#include "Timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <locale>
#include <map>
#include <sstream>

namespace cs
{
    namespace
    {
        constexpr double kMaxBeat = 1.0e6;   // far beyond any song; keeps arithmetic finite

        bool okBeat (double v) { return std::isfinite (v) && v >= 0.0 && v <= kMaxBeat; }
        bool okLength (double v) { return std::isfinite (v) && v > 0.0 && v <= kMaxBeat; }

        std::string cleanName (const std::string& s)
        {
            std::string out;

            for (char c : s)
                if (c != '\n' && c != '\r' && out.size() < 64)
                    out.push_back (c);

            return out;
        }
    }

    int computeDrumSegments (const std::vector<DrumPlacement>& clips, double rangeStart, double rangeEnd,
                             int sampleStart, int sampleEnd, double samplesPerBeat,
                             DrumSegment* out, int maxOut)
    {
        if (clips.empty() || maxOut <= 0 || ! (rangeEnd > rangeStart) || sampleEnd <= sampleStart)
            return 0;

        auto sampleAt = [&] (double beat)
        {
            if (beat >= rangeEnd)
                return sampleEnd;

            return std::clamp (sampleStart + (int) std::llround ((beat - rangeStart) * samplesPerBeat), sampleStart, sampleEnd);
        };

        int written = 0;
        double t = rangeStart;

        for (int guard = 0; guard < 64 && t < rangeEnd && written < maxOut; ++guard)
        {
            const DrumPlacement* active = nullptr;
            double next = rangeEnd;

            for (const auto& c : clips)
            {
                const double end = c.startBeat + c.lengthBeats;

                if (c.startBeat <= t && t < end)
                {
                    if (active == nullptr || c.startBeat >= active->startBeat)
                        active = &c;
                }

                if (c.startBeat > t)
                    next = std::min (next, c.startBeat);

                if (end > t)
                    next = std::min (next, end);
            }

            // A later-starting clip inside the active one takes over at its start
            // (already in `next`); an active clip ends at min(its end, next).
            if (active != nullptr)
            {
                const int s0 = sampleAt (t);
                const int s1 = sampleAt (next);

                if (s1 > s0)
                {
                    DrumSegment seg;
                    seg.pattern = active->pattern;
                    seg.startSample = s0;
                    seg.endSample = s1;
                    seg.beatsIntoClip = t - active->startBeat;
                    out[written++] = seg;
                }
            }

            if (! (next > t))
                break;

            t = next;
        }

        return written;
    }

    void Timeline::clear()
    {
        midi.clear();
        drums.clear();
        audio.clear();
        markerList.clear();
        songSteps.clear();
        nextId = 1;
    }

    int Timeline::addMarker (double beat, const std::string& name)
    {
        if ((int) markerList.size() >= kMaxClips || ! std::isfinite (beat) || beat < 0.0 || beat > 1.0e6)
            return 0;

        Marker m;
        m.id = allocateId();
        m.beat = beat;
        m.name = name.substr (0, 128);
        const int id = m.id;
        markerList.push_back (std::move (m));
        std::stable_sort (markerList.begin(), markerList.end(),
                          [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });
        return id;
    }

    Marker* Timeline::findMarker (int id)
    {
        for (auto& m : markerList)
            if (m.id == id)
                return &m;

        return nullptr;
    }

    bool Timeline::moveMarker (int id, double beat)
    {
        if (! std::isfinite (beat) || beat < 0.0 || beat > 1.0e6)
            return false;

        if (auto* m = findMarker (id))
        {
            m->beat = beat;
            std::stable_sort (markerList.begin(), markerList.end(),
                              [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });
            return true;
        }

        return false;
    }

    bool Timeline::renameMarker (int id, const std::string& name)
    {
        if (auto* m = findMarker (id))
        {
            m->name = name.substr (0, 128);
            return true;
        }

        return false;
    }

    bool Timeline::removeMarker (int id)
    {
        for (auto it = markerList.begin(); it != markerList.end(); ++it)
            if (it->id == id)
            {
                markerList.erase (it);
                songSteps.erase (std::remove_if (songSteps.begin(), songSteps.end(),
                                                 [id] (const SongStep& s) { return s.markerId == id; }),
                                 songSteps.end());
                return true;
            }

        return false;
    }

    bool Timeline::addSongStep (int markerId, int repeats)
    {
        if ((int) songSteps.size() >= kMaxClips)
            return false;

        bool found = false;

        for (const auto& m : markerList)
            if (m.id == markerId)
            {
                found = true;
                break;
            }

        if (! found)
            return false;

        songSteps.push_back ({ markerId, std::max (1, std::min (64, repeats)) });
        return true;
    }

    bool Timeline::setSongStep (int index, int markerId, int repeats)
    {
        if (index < 0 || index >= (int) songSteps.size())
            return false;

        bool found = false;

        for (const auto& m : markerList)
            if (m.id == markerId)
            {
                found = true;
                break;
            }

        if (! found)
            return false;

        songSteps[(size_t) index] = { markerId, std::max (1, std::min (64, repeats)) };
        return true;
    }

    bool Timeline::removeSongStep (int index)
    {
        if (index < 0 || index >= (int) songSteps.size())
            return false;

        songSteps.erase (songSteps.begin() + index);
        return true;
    }

    int Timeline::noteCount() const noexcept
    {
        int n = 0;

        for (const auto& c : midi)
            n += (int) c.notes.size();

        return n;
    }

    MidiClip* Timeline::findMidi (int id)
    {
        for (auto& c : midi)
            if (c.id == id)
                return &c;

        return nullptr;
    }

    AudioClip* Timeline::findAudio (int id)
    {
        for (auto& c : audio)
            if (c.id == id)
                return &c;

        return nullptr;
    }

    const AudioClip* Timeline::findAudioClip (int id) const noexcept
    {
        for (const auto& c : audio)
            if (c.id == id)
                return &c;

        return nullptr;
    }

    namespace
    {
        bool okPath (const std::string& p)
        {
            return ! p.empty() && p.size() <= 4096 && p.find_first_of ("\r\n") == std::string::npos;
        }

        bool okOffset (double v) { return std::isfinite (v) && v >= 0.0 && v <= 1.0e5; }
    }

    namespace
    {
        bool okWarp (int warp, double bpm)
        {
            return warp == kAudioWarpOff || ((warp == kAudioWarpRepitch || warp == kAudioWarpStretch)
                                             && std::isfinite (bpm) && bpm >= 20.0 && bpm <= 400.0);
        }
    }

    int Timeline::addAudioClip (int channel, double startBeat, double lengthBeats, const std::string& path,
                                double offsetSeconds, int warp, double sourceBpm)
    {
        if (clipCount() >= kMaxClips || ! okBeat (startBeat) || ! okLength (lengthBeats)
            || ! okPath (path) || ! okOffset (offsetSeconds) || ! okWarp (warp, sourceBpm))
            return 0;

        AudioClip c;
        c.id = allocateId();
        c.channel = std::clamp (channel, 0, kTimelineChannels - 1);
        c.startBeat = startBeat;
        c.lengthBeats = lengthBeats;
        c.path = path;
        c.offsetSeconds = offsetSeconds;
        c.warp = warp;
        c.sourceBpm = warp != kAudioWarpOff ? sourceBpm : 0.0;
        audio.push_back (std::move (c));
        return audio.back().id;
    }

    bool Timeline::setAudioClipWarp (int clipId, int warp, double sourceBpm)
    {
        auto* c = findAudio (clipId);

        if (c == nullptr || ! okWarp (warp, sourceBpm))
            return false;

        c->warp = warp;
        c->sourceBpm = warp != kAudioWarpOff ? sourceBpm : 0.0;
        return true;
    }

    int Timeline::relinkAudio (const std::string& from, const std::string& to)
    {
        if (! okPath (to))
            return 0;

        int n = 0;

        for (auto& c : audio)
            if (c.path == from)
            {
                c.path = to;
                ++n;
            }

        return n;
    }

    void Timeline::mapAudioPaths (const std::function<std::string (const std::string&)>& map)
    {
        for (auto& c : audio)
        {
            auto mapped = map (c.path);

            if (okPath (mapped))
                c.path = std::move (mapped);
        }
    }

    bool Timeline::setAudioClipParams (int clipId, double gainDb, double fadeInBeats, double fadeOutBeats)
    {
        auto* c = findAudio (clipId);

        if (c == nullptr || ! std::isfinite (gainDb) || ! std::isfinite (fadeInBeats) || ! std::isfinite (fadeOutBeats))
            return false;

        c->gainDb = std::clamp (gainDb, -60.0, 12.0);
        c->fadeInBeats = std::clamp (fadeInBeats, 0.0, c->lengthBeats);
        c->fadeOutBeats = std::clamp (fadeOutBeats, 0.0, c->lengthBeats);
        return true;
    }

    bool Timeline::trimAudioClipStart (int clipId, double newStartBeat, double songTempo)
    {
        auto* c = findAudio (clipId);

        if (c == nullptr || ! okBeat (newStartBeat) || ! (songTempo > 0.0) || ! std::isfinite (songTempo))
            return false;

        const double secondsPerBeat = c->secondsPerBeat (songTempo);

        const double delta = newStartBeat - c->startBeat;
        const double offset = c->offsetSeconds + delta * secondsPerBeat;
        const double length = c->lengthBeats - delta;

        if (offset < -1.0e-9 || ! okLength (length) || ! okOffset (std::max (0.0, offset)))
            return false;

        c->startBeat = newStartBeat;
        c->lengthBeats = length;
        c->offsetSeconds = std::max (0.0, offset);
        c->fadeInBeats = std::min (c->fadeInBeats, length);
        c->fadeOutBeats = std::min (c->fadeOutBeats, length);
        return true;
    }

    int Timeline::addMidiClip (int channel, double startBeat, double lengthBeats, const std::string& name)
    {
        if (clipCount() >= kMaxClips || ! okBeat (startBeat) || ! okLength (lengthBeats))
            return 0;

        MidiClip c;
        c.id = allocateId();
        c.channel = std::clamp (channel, 0, kTimelineChannels - 1);
        c.startBeat = startBeat;
        c.lengthBeats = lengthBeats;
        c.name = cleanName (name);
        midi.push_back (std::move (c));
        return midi.back().id;
    }

    int Timeline::addDrumClip (int pattern, double startBeat, double lengthBeats)
    {
        if (clipCount() >= kMaxClips || ! okBeat (startBeat) || ! okLength (lengthBeats))
            return 0;

        DrumClip c;
        c.id = allocateId();
        c.pattern = std::clamp (pattern, 0, 15);
        c.startBeat = startBeat;
        c.lengthBeats = lengthBeats;
        drums.push_back (c);
        return c.id;
    }

    int Timeline::addRecordedTake (const std::vector<RecordedNote>& notes, int beatsPerBar)
    {
        const double bar = (double) std::max (1, beatsPerBar);
        std::map<int, std::vector<const RecordedNote*>> byChannel;

        for (const auto& n : notes)
            if (okBeat (n.startBeat) && std::isfinite (n.endBeat))
                byChannel[std::clamp (n.track, 0, kTimelineChannels - 1)].push_back (&n);

        int stored = 0;

        for (const auto& [channel, list] : byChannel)
        {
            if (noteCount() + (int) list.size() > kMaxNotes)
                break;

            double first = kMaxBeat, last = 0.0;

            for (const auto* n : list)
            {
                first = std::min (first, n->startBeat);
                last = std::max (last, std::max (n->endBeat, n->startBeat + 0.01));
            }

            const double start = std::floor (first / bar) * bar;
            const double end = std::max (start + bar, std::ceil (last / bar) * bar);
            const int id = addMidiClip (channel, start, end - start, "Take");

            if (id == 0)
                continue;

            auto* clip = findMidi (id);

            for (const auto* n : list)
            {
                ClipNote cn;
                cn.startBeat = n->startBeat - start;
                cn.durationBeats = std::max (0.01, n->endBeat - n->startBeat);
                cn.midi = std::clamp (n->midi, 0, 127);
                cn.velocity = std::clamp (n->velocity, 1, 127);
                clip->notes.push_back (cn);
                ++stored;
            }

            std::stable_sort (clip->notes.begin(), clip->notes.end(),
                              [] (const ClipNote& a, const ClipNote& b) { return a.startBeat < b.startBeat; });
        }

        return stored;
    }

    bool Timeline::addNote (int clipId, const ClipNote& note)
    {
        auto* c = findMidi (clipId);

        if (c == nullptr || noteCount() >= kMaxNotes || ! okBeat (note.startBeat) || ! okLength (note.durationBeats))
            return false;

        ClipNote n = note;
        n.midi = std::clamp (n.midi, 0, 127);
        n.velocity = std::clamp (n.velocity, 1, 127);
        const auto at = std::upper_bound (c->notes.begin(), c->notes.end(), n,
                                          [] (const ClipNote& a, const ClipNote& b) { return a.startBeat < b.startBeat; });
        c->notes.insert (at, n);
        return true;
    }

    bool Timeline::removeNote (int clipId, int noteIndex)
    {
        auto* c = findMidi (clipId);

        if (c == nullptr || noteIndex < 0 || noteIndex >= (int) c->notes.size())
            return false;

        c->notes.erase (c->notes.begin() + noteIndex);
        return true;
    }

    int Timeline::setNote (int clipId, int noteIndex, const ClipNote& note)
    {
        auto* c = findMidi (clipId);

        if (c == nullptr || noteIndex < 0 || noteIndex >= (int) c->notes.size()
            || ! okBeat (note.startBeat) || ! okLength (note.durationBeats))
            return -1;

        ClipNote n = note;
        n.midi = std::clamp (n.midi, 0, 127);
        n.velocity = std::clamp (n.velocity, 1, 127);
        c->notes.erase (c->notes.begin() + noteIndex);
        const auto at = std::upper_bound (c->notes.begin(), c->notes.end(), n,
                                          [] (const ClipNote& a, const ClipNote& b) { return a.startBeat < b.startBeat; });
        const int index = (int) (at - c->notes.begin());
        c->notes.insert (at, n);
        return index;
    }

    int Timeline::duplicateClip (int clipId)
    {
        if (clipCount() >= kMaxClips)
            return 0;

        if (const auto* c = findMidi (clipId))
        {
            if (noteCount() + (int) c->notes.size() > kMaxNotes)
                return 0;

            MidiClip copy = *c;
            copy.id = allocateId();
            copy.startBeat = c->startBeat + c->lengthBeats;
            midi.push_back (std::move (copy));
            return midi.back().id;
        }

        for (const auto& d : drums)
            if (d.id == clipId)
            {
                DrumClip copy = d;
                copy.id = allocateId();
                copy.startBeat = d.startBeat + d.lengthBeats;
                drums.push_back (copy);
                return copy.id;
            }

        if (const auto* a = findAudio (clipId))
        {
            AudioClip copy = *a;
            copy.id = allocateId();
            copy.startBeat = a->startBeat + a->lengthBeats;
            audio.push_back (std::move (copy));
            return audio.back().id;
        }

        return 0;
    }

    int Timeline::splitClip (int clipId, double atBeat, double songTempo)
    {
        if (clipCount() >= kMaxClips || ! std::isfinite (atBeat))
            return 0;

        if (auto* c = findMidi (clipId))
        {
            const double cut = atBeat - c->startBeat;

            if (cut <= 0.0 || cut >= c->lengthBeats)
                return 0;

            MidiClip right;
            right.id = allocateId();
            right.channel = c->channel;
            right.muted = c->muted;
            right.name = c->name;
            right.startBeat = atBeat;
            right.lengthBeats = c->lengthBeats - cut;
            std::vector<ClipNote> left;

            for (const auto& n : c->notes)
            {
                if (n.startBeat >= cut)
                {
                    ClipNote r = n;
                    r.startBeat -= cut;
                    right.notes.push_back (r);
                }
                else
                {
                    left.push_back (n);
                }
            }

            c->notes = std::move (left);
            c->lengthBeats = cut;
            midi.push_back (std::move (right));   // note: invalidates c
            return midi.back().id;
        }

        for (auto& d : drums)
            if (d.id == clipId)
            {
                const double cut = atBeat - d.startBeat;

                if (cut <= 0.0 || cut >= d.lengthBeats)
                    return 0;

                DrumClip right = d;
                right.id = allocateId();
                right.startBeat = atBeat;
                right.lengthBeats = d.lengthBeats - cut;
                d.lengthBeats = cut;
                drums.push_back (right);
                return right.id;
            }

        if (auto* a = findAudio (clipId))
        {
            const double cut = atBeat - a->startBeat;

            if (cut <= 0.0 || cut >= a->lengthBeats || ! (songTempo > 0.0) || ! std::isfinite (songTempo))
                return 0;

            const double secondsPerBeat = a->secondsPerBeat (songTempo);

            AudioClip right = *a;
            right.id = allocateId();
            right.startBeat = atBeat;
            right.lengthBeats = a->lengthBeats - cut;
            right.offsetSeconds = a->offsetSeconds + cut * secondsPerBeat;
            right.fadeInBeats = 0.0;
            right.fadeOutBeats = std::min (a->fadeOutBeats, right.lengthBeats);
            a->lengthBeats = cut;
            a->fadeOutBeats = 0.0;
            a->fadeInBeats = std::min (a->fadeInBeats, cut);
            audio.push_back (std::move (right));   // invalidates a
            return audio.back().id;
        }

        return 0;
    }

    bool Timeline::setDrumClipPattern (int clipId, int pattern)
    {
        for (auto& d : drums)
            if (d.id == clipId)
            {
                d.pattern = std::clamp (pattern, 0, 15);
                return true;
            }

        return false;
    }

    bool Timeline::moveClip (int clipId, double startBeat)
    {
        if (! okBeat (startBeat))
            return false;

        if (auto* c = findMidi (clipId)) { c->startBeat = startBeat; return true; }

        for (auto& d : drums)
            if (d.id == clipId) { d.startBeat = startBeat; return true; }

        if (auto* a = findAudio (clipId)) { a->startBeat = startBeat; return true; }

        return false;
    }

    bool Timeline::resizeClip (int clipId, double lengthBeats)
    {
        if (! okLength (lengthBeats))
            return false;

        if (auto* c = findMidi (clipId)) { c->lengthBeats = lengthBeats; return true; }

        for (auto& d : drums)
            if (d.id == clipId) { d.lengthBeats = lengthBeats; return true; }

        if (auto* a = findAudio (clipId))
        {
            a->lengthBeats = lengthBeats;
            a->fadeInBeats = std::min (a->fadeInBeats, lengthBeats);
            a->fadeOutBeats = std::min (a->fadeOutBeats, lengthBeats);
            return true;
        }

        return false;
    }

    bool Timeline::setClipChannel (int clipId, int channel)
    {
        if (auto* c = findMidi (clipId))
        {
            c->channel = std::clamp (channel, 0, kTimelineChannels - 1);
            return true;
        }

        if (auto* a = findAudio (clipId))
        {
            a->channel = std::clamp (channel, 0, kTimelineChannels - 1);
            return true;
        }

        return false;
    }

    bool Timeline::setClipMuted (int clipId, bool muted)
    {
        if (auto* c = findMidi (clipId)) { c->muted = muted; return true; }

        for (auto& d : drums)
            if (d.id == clipId) { d.muted = muted; return true; }

        if (auto* a = findAudio (clipId)) { a->muted = muted; return true; }

        return false;
    }

    bool Timeline::removeClip (int clipId)
    {
        const auto m = std::find_if (midi.begin(), midi.end(), [clipId] (const MidiClip& c) { return c.id == clipId; });

        if (m != midi.end()) { midi.erase (m); return true; }

        const auto d = std::find_if (drums.begin(), drums.end(), [clipId] (const DrumClip& c) { return c.id == clipId; });

        if (d != drums.end()) { drums.erase (d); return true; }

        const auto a = std::find_if (audio.begin(), audio.end(), [clipId] (const AudioClip& c) { return c.id == clipId; });

        if (a != audio.end()) { audio.erase (a); return true; }

        return false;
    }

    double Timeline::endBeat() const noexcept
    {
        double end = 0.0;

        for (const auto& c : midi)  end = std::max (end, c.startBeat + c.lengthBeats);
        for (const auto& c : drums) end = std::max (end, c.startBeat + c.lengthBeats);
        for (const auto& c : audio) end = std::max (end, c.startBeat + c.lengthBeats);
        return end;
    }

    void Timeline::compileInto (Sequence& seq) const
    {
        const int bpb = seq.beatsPerBar > 0 ? seq.beatsPerBar : 4;
        int highBar = seq.totalBars;

        for (const auto& c : midi)
        {
            if (c.muted)
                continue;

            while ((int) seq.trackNames.size() <= c.channel)
                seq.trackNames.push_back ("Ch " + std::to_string (seq.trackNames.size() + 1));

            for (const auto& n : c.notes)
            {
                if (n.startBeat < 0.0 || n.startBeat >= c.lengthBeats)
                    continue;

                const double abs = c.startBeat + n.startBeat;
                NoteEvent e;
                e.track = c.channel;
                e.bar = (int) std::floor (abs / (double) bpb) + 1;
                e.beat = std::fmod (abs, (double) bpb) + 1.0;
                e.midi = n.midi;
                e.velocity = n.velocity;
                e.durationBeats = std::max (0.01, std::min (n.durationBeats, c.lengthBeats - n.startBeat));
                seq.events.push_back (e);
            }

            highBar = std::max (highBar, (int) std::ceil ((c.startBeat + c.lengthBeats) / (double) bpb - 1.0e-9));
        }

        for (const auto& d : drums)
            if (! d.muted)
                highBar = std::max (highBar, (int) std::ceil ((d.startBeat + d.lengthBeats) / (double) bpb - 1.0e-9));

        for (const auto& a : audio)
        {
            if (a.muted)
                continue;

            while ((int) seq.trackNames.size() <= a.channel)
                seq.trackNames.push_back ("Ch " + std::to_string (seq.trackNames.size() + 1));

            highBar = std::max (highBar, (int) std::ceil ((a.startBeat + a.lengthBeats) / (double) bpb - 1.0e-9));
        }

        seq.totalBars = highBar;

        // Drum clips, earliest first, for the drum machine to follow.
        for (const auto& d : drums)
            if (! d.muted)
                seq.drumClips.push_back ({ d.pattern, d.startBeat, d.lengthBeats });

        std::stable_sort (seq.drumClips.begin(), seq.drumClips.end(),
                          [] (const DrumPlacement& a, const DrumPlacement& b) { return a.startBeat < b.startBeat; });

        for (const auto& a : audio)
        {
            if (a.muted)
                continue;

            AudioPlacement p;
            p.channel = a.channel;
            p.startBeat = a.startBeat;
            p.lengthBeats = a.lengthBeats;
            p.path = a.path;
            p.offsetSeconds = a.offsetSeconds;
            p.gain = std::pow (10.0, a.gainDb / 20.0);
            p.fadeInBeats = a.fadeInBeats;
            p.fadeOutBeats = a.fadeOutBeats;
            p.warp = a.warp;
            p.sourceBpm = a.sourceBpm;
            seq.audioClips.push_back (std::move (p));
        }

        std::stable_sort (seq.audioClips.begin(), seq.audioClips.end(),
                          [] (const AudioPlacement& a, const AudioPlacement& b) { return a.startBeat < b.startBeat; });

        // Song Mode: resolve each step against the sorted markers into an
        // ordered list of source spans (a marker's section runs to the next
        // marker, or to the timeline end).
        if (! songSteps.empty() && ! markerList.empty())
        {
            const double end = endBeat();

            for (const auto& step : songSteps)
            {
                int index = -1;

                for (int i = 0; i < (int) markerList.size(); ++i)
                    if (markerList[(size_t) i].id == step.markerId)
                    {
                        index = i;
                        break;
                    }

                if (index < 0)
                    continue;

                const double start = markerList[(size_t) index].beat;
                const double next = index + 1 < (int) markerList.size()
                                        ? markerList[(size_t) (index + 1)].beat
                                        : end;
                const double length = next - start;

                if (length <= 1.0e-6)
                    continue;

                Sequence::SongSpan span;
                span.startBeat = start;
                span.lengthBeats = length;
                span.repeats = std::max (1, std::min (64, step.repeats));
                seq.songSpans.push_back (span);
            }
        }
    }

    std::string Timeline::toText() const
    {
        std::ostringstream o;
        o.imbue (std::locale::classic());   // decimal point must not follow the user's locale
        o.precision (10);
        o << "T1 " << nextId << "\n";

        for (const auto& c : midi)
        {
            o << "M " << c.id << ' ' << c.channel << ' ' << c.startBeat << ' ' << c.lengthBeats << ' '
              << (c.muted ? 1 : 0) << ' ' << c.notes.size() << ' ' << c.name << "\n";

            for (const auto& n : c.notes)
                o << "N " << n.startBeat << ' ' << n.durationBeats << ' ' << n.midi << ' ' << n.velocity << "\n";
        }

        for (const auto& d : drums)
            o << "D " << d.id << ' ' << d.pattern << ' ' << d.startBeat << ' ' << d.lengthBeats << ' '
              << (d.muted ? 1 : 0) << "\n";

        for (const auto& a : audio)
            o << "A2 " << a.id << ' ' << a.channel << ' ' << a.startBeat << ' ' << a.lengthBeats << ' '
              << (a.muted ? 1 : 0) << ' ' << a.offsetSeconds << ' ' << a.gainDb << ' ' << a.fadeInBeats << ' '
              << a.fadeOutBeats << ' ' << a.warp << ' ' << a.sourceBpm << ' ' << a.path << "\n";

        for (const auto& m : markerList)
            o << "K " << m.id << ' ' << m.beat << ' ' << m.name << "\n";

        for (const auto& s : songSteps)
            o << "S " << s.markerId << ' ' << s.repeats << "\n";

        return o.str();
    }

    bool Timeline::fromText (const std::string& text, Timeline& out, std::string& error)
    {
        out.clear();
        std::istringstream in (text);
        in.imbue (std::locale::classic());
        std::string line;

        if (! std::getline (in, line) || line.rfind ("T1 ", 0) != 0)
        {
            error = "not a timeline";
            return false;
        }

        int next = std::atoi (line.c_str() + 3);
        int totalNotes = 0;
        MidiClip* open = nullptr;
        int remaining = 0;

        auto fail = [&] (const char* why)
        {
            out.clear();
            error = why;
            return false;
        };

        while (std::getline (in, line))
        {
            if (line.empty())
                continue;

            std::istringstream l (line);
            l.imbue (std::locale::classic());
            std::string tag;
            l >> tag;

            if (tag == "M")
            {
                if (remaining != 0 || out.clipCount() >= kMaxClips)
                    return fail ("bad clip");

                MidiClip c;
                int muted = 0, count = 0;

                if (! (l >> c.id >> c.channel >> c.startBeat >> c.lengthBeats >> muted >> count)
                    || c.id <= 0 || c.channel < 0 || c.channel >= kTimelineChannels
                    || ! okBeat (c.startBeat) || ! okLength (c.lengthBeats)
                    || count < 0 || count > kMaxNotes - totalNotes)
                    return fail ("bad clip");

                std::getline (l, c.name);

                if (! c.name.empty() && c.name.front() == ' ')
                    c.name.erase (0, 1);

                c.name = cleanName (c.name);
                c.muted = muted != 0;
                out.midi.push_back (std::move (c));
                open = &out.midi.back();
                remaining = count;
                totalNotes += count;
                open->notes.reserve ((size_t) std::min (count, 4096));
            }
            else if (tag == "N")
            {
                ClipNote n;

                if (open == nullptr || remaining <= 0
                    || ! (l >> n.startBeat >> n.durationBeats >> n.midi >> n.velocity)
                    || ! okBeat (n.startBeat) || ! okLength (n.durationBeats)
                    || n.midi < 0 || n.midi > 127 || n.velocity < 1 || n.velocity > 127)
                    return fail ("bad note");

                open->notes.push_back (n);
                --remaining;
            }
            else if (tag == "D")
            {
                if (remaining != 0 || out.clipCount() >= kMaxClips)
                    return fail ("bad drum clip");

                DrumClip d;
                int muted = 0;

                if (! (l >> d.id >> d.pattern >> d.startBeat >> d.lengthBeats >> muted)
                    || d.id <= 0 || d.pattern < 0 || d.pattern > 15
                    || ! okBeat (d.startBeat) || ! okLength (d.lengthBeats))
                    return fail ("bad drum clip");

                d.muted = muted != 0;
                out.drums.push_back (d);
            }
            else if (tag == "A" || tag == "A2")
            {
                if (remaining != 0 || out.clipCount() >= kMaxClips)
                    return fail ("bad audio clip");

                AudioClip a;
                int muted = 0;

                if (! (l >> a.id >> a.channel >> a.startBeat >> a.lengthBeats >> muted >> a.offsetSeconds
                         >> a.gainDb >> a.fadeInBeats >> a.fadeOutBeats)
                    || a.id <= 0 || a.channel < 0 || a.channel >= kTimelineChannels
                    || ! okBeat (a.startBeat) || ! okLength (a.lengthBeats) || ! okOffset (a.offsetSeconds)
                    || ! std::isfinite (a.gainDb) || a.gainDb < -60.0 || a.gainDb > 12.0
                    || ! std::isfinite (a.fadeInBeats) || a.fadeInBeats < 0.0 || a.fadeInBeats > a.lengthBeats
                    || ! std::isfinite (a.fadeOutBeats) || a.fadeOutBeats < 0.0 || a.fadeOutBeats > a.lengthBeats)
                    return fail ("bad audio clip");

                // A2 adds the warp mode and source tempo; plain A (older
                // builds) is unwarped.
                if (tag == "A2" && (! (l >> a.warp >> a.sourceBpm) || ! okWarp (a.warp, a.sourceBpm)))
                    return fail ("bad audio clip");

                if (a.warp == kAudioWarpOff)
                    a.sourceBpm = 0.0;

                std::getline (l, a.path);

                if (! a.path.empty() && a.path.front() == ' ')
                    a.path.erase (0, 1);

                if (! okPath (a.path))
                    return fail ("bad audio clip");

                a.muted = muted != 0;
                out.audio.push_back (std::move (a));
            }
            else if (tag == "K")
            {
                Marker m;

                if (! (l >> m.id >> m.beat) || m.id <= 0 || ! okBeat (m.beat))
                    return fail ("bad marker");

                std::getline (l, m.name);

                if (! m.name.empty() && m.name.front() == ' ')
                    m.name.erase (0, 1);

                m.name = cleanName (m.name);
                out.markerList.push_back (std::move (m));
            }
            else if (tag == "S")
            {
                SongStep s;

                if (! (l >> s.markerId >> s.repeats) || s.markerId <= 0
                    || s.repeats < 1 || s.repeats > 64 || out.songSteps.size() >= (size_t) kMaxClips)
                    return fail ("bad song step");

                out.songSteps.push_back (s);
            }
            else
            {
                return fail ("unknown line");
            }
        }

        if (remaining != 0)
            return fail ("truncated clip");

        int maxId = 0;

        for (const auto& c : out.midi)  maxId = std::max (maxId, c.id);
        for (const auto& c : out.drums) maxId = std::max (maxId, c.id);
        for (const auto& c : out.audio) maxId = std::max (maxId, c.id);
        for (const auto& c : out.markerList) maxId = std::max (maxId, c.id);
        out.nextId = std::max (std::max (1, next), maxId + 1);
        return true;
    }
}
