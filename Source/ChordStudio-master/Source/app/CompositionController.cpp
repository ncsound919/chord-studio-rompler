// CompositionController: generation, the settings patch and the composition
// state snapshots, extracted from MainComponent. Behaviour is unchanged from
// the original methods; the only rewiring is that the state lives here and
// audio/UI reach it through the engine pointer and the pushState callback.
#include "app/CompositionController.h"
#include "app/MainComponentInternal.h"

#include "chords/Harmony.h"
#include "chords/Randomizer.h"
#include "chords/SongForm.h"
#include "music/Melody.h"
#include "music/RoleSounds.h"

#include <cmath>

using namespace csapp;

CompositionController::CompositionController (cs::AudioEngine* engineToUse,
                                              Callbacks callbacksToUse)
    : engine (engineToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);
}

void CompositionController::regenerate()
{
    genComposition = chordEngine.generate (genSettings);
    genCritique = cs::applyStyleLens (cs::critiqueComposition (genComposition),
                                      genSettings.writerId, genSettings.styleId);
    applyRoleSounds();
    syncArrangementToMixer();
    rebuildSequence();
    engine->drums().setSequencerTempo (genSettings.tempo);
    callbacks.pushState();
}

cs::SongState CompositionController::songState() const
{
    cs::SongState song;
    song.settings = genSettings;
    song.composition = genComposition;
    song.arrangement = genArrangement;
    song.groove = genGroove;
    return song;
}

void CompositionController::restoreSong (const cs::SongState& song)
{
    genSettings = song.settings;
    genComposition = song.composition;
    genArrangement = song.arrangement;
    genGroove = song.groove;
    genCritique = cs::applyStyleLens (cs::critiqueComposition (genComposition),
                                      genSettings.writerId, genSettings.styleId);
    syncArrangementToMixer();
    rebuildSequence();
    engine->drums().setSequencerTempo (genSettings.tempo);
    callbacks.pushState();
}

void CompositionController::resetSong()
{
    // A default-constructed SongState is the app's own starting point, so this
    // is "new song" rather than an approximation of one.
    userTimeline.clear();
    restoreSong (cs::SongState {});
}

void CompositionController::rebuildSequence()
{
    // Swing comes from the (possibly blended) harmonic sensibility so a
    // steely/gospel mix swings differently than either alone. The groove macro
    // then scales the per-role subdivision, gate and roll. A keys persona with
    // its own swing overrides the style, matching the engine's voicing parity.
    const auto style = cs::resolveStyle (genSettings.styleId, genSettings.styleBlend);
    const auto grooved = cs::applyGroove (genArrangement, genGroove);
    double swing = genGroove.swing >= 0.0f ? (double) genGroove.swing : style.swing;

    if (genGroove.swing < 0.0f)
        if (const auto* persona = cs::findPersona (genSettings.keysPersonaId))
            if (persona->instrument == "keys" && persona->swing > 0.0)
                swing = persona->swing;

    genSequence = cs::buildSequence (genComposition, genSettings.keyPc, 12345u, grooved, swing,
                                     genGroove.humanize >= 0.5f);
    refreshMerged();
}

void CompositionController::timelineSnapshot()
{
    timelineUndoStack.push_back (userTimeline);

    if (timelineUndoStack.size() > 100)
        timelineUndoStack.erase (timelineUndoStack.begin());

    timelineRedoStack.clear();
}

bool CompositionController::timelineUndo()
{
    if (timelineUndoStack.empty())
        return false;

    timelineRedoStack.push_back (userTimeline);
    userTimeline = std::move (timelineUndoStack.back());
    timelineUndoStack.pop_back();
    refreshMerged();
    return true;
}

bool CompositionController::timelineRedo()
{
    if (timelineRedoStack.empty())
        return false;

    timelineUndoStack.push_back (userTimeline);
    userTimeline = std::move (timelineRedoStack.back());
    timelineRedoStack.pop_back();
    refreshMerged();
    return true;
}

juce::var CompositionController::timelineState() const
{
    auto* o = new juce::DynamicObject();
    const int bpb = merged.beatsPerBar > 0 ? merged.beatsPerBar : 4;
    o->setProperty ("beatsPerBar", bpb);
    o->setProperty ("totalBars", merged.totalBars);
    o->setProperty ("tempo", merged.tempo);
    o->setProperty ("canUndo", ! timelineUndoStack.empty());
    o->setProperty ("canRedo", ! timelineRedoStack.empty());

    juce::Array<juce::var> names;

    for (const auto& n : merged.trackNames)
        names.add (juce::String (n));

    o->setProperty ("trackNames", names);

    juce::Array<juce::var> clips;

    for (const auto& c : userTimeline.midiClips())
    {
        auto* co = new juce::DynamicObject();
        co->setProperty ("id", c.id);
        co->setProperty ("channel", c.channel);
        co->setProperty ("start", c.startBeat);
        co->setProperty ("length", c.lengthBeats);
        co->setProperty ("muted", c.muted);
        co->setProperty ("name", juce::String (c.name));
        juce::Array<juce::var> notes;

        for (const auto& n : c.notes)
            notes.add (juce::Array<juce::var> { n.startBeat, n.durationBeats, n.midi, n.velocity });

        co->setProperty ("notes", notes);
        clips.add (juce::var (co));
    }

    o->setProperty ("clips", clips);

    juce::Array<juce::var> drumClips;

    for (const auto& d : userTimeline.drumClips())
        drumClips.add (juce::Array<juce::var> { d.id, d.pattern, d.startBeat, d.lengthBeats, d.muted });

    o->setProperty ("drumClips", drumClips);

    // Audio clips: [id, channel, start, length, muted, path, offsetSeconds,
    // gainDb, fadeIn, fadeOut, missing, warp, sourceBpm]. `missing` = the
    // engine could not open the file at the last publish.
    const auto missing = engine != nullptr ? engine->missingAudioClipFiles() : juce::StringArray();
    juce::Array<juce::var> audioClips;

    for (const auto& a : userTimeline.audioClips())
    {
        const juce::String path (juce::CharPointer_UTF8 (a.path.c_str()));
        audioClips.add (juce::Array<juce::var> { a.id, a.channel, a.startBeat, a.lengthBeats, a.muted, path,
                                                 a.offsetSeconds, a.gainDb, a.fadeInBeats, a.fadeOutBeats,
                                                 missing.contains (path), a.warp, a.sourceBpm });
    }

    o->setProperty ("audioClips", audioClips);

    if (engine != nullptr)
    {
        o->setProperty ("audioArmed", engine->timelineAudioArmed());
        o->setProperty ("audioInput", engine->timelineAudioInput());
        o->setProperty ("audioStereo", engine->timelineAudioStereo());
        o->setProperty ("stretchPending", engine->stretchRendersPending());
    }

    // The chord engine's own notes, [channel, start, duration, midi]: shown
    // read-only so the timeline reflects what the transport actually plays.
    juce::Array<juce::var> generated;

    for (const auto& e : genSequence.events)
        generated.add (juce::Array<juce::var> { e.track, (e.bar - 1) * bpb + (e.beat - 1.0),
                                                e.durationBeats, e.midi });

    o->setProperty ("generated", generated);

    // Markers (locators) and the single-timeline song order.
    juce::Array<juce::var> markers;

    for (const auto& m : userTimeline.markers())
        markers.add (juce::Array<juce::var> { m.id, m.beat, juce::String (juce::CharPointer_UTF8 (m.name.c_str())) });

    o->setProperty ("markers", markers);

    juce::Array<juce::var> song;

    for (const auto& s : userTimeline.song())
        song.add (juce::Array<juce::var> { s.markerId, s.repeats });

    o->setProperty ("song", song);
    o->setProperty ("songMode", engine != nullptr && engine->songMode());
    return juce::var (o);
}

void CompositionController::refreshMerged()
{
    merged = genSequence;
    userTimeline.compileInto (merged);

    if (callbacks.sequenceChanged)
        callbacks.sequenceChanged();
}

int CompositionController::addRecordedNotes (const std::vector<cs::RecordedNote>& notes)
{
    if (notes.empty())
        return 0;

    // A take becomes clips on the timeline, one per channel, not events in the
    // generated sequence: those are rebuilt on every regenerate and never
    // saved, so a recorded take used to vanish on the next settings change.
    const int bpb = genSequence.beatsPerBar > 0 ? genSequence.beatsPerBar : 4;
    const int stored = userTimeline.addRecordedTake (notes, bpb);
    refreshMerged();
    return stored;
}

void CompositionController::applySettingsPatch (const juce::var& patch)
{
    if (! patch.isObject())
        return;

    auto* obj = patch.getDynamicObject();

    if (obj == nullptr)
        return;

    auto readInt = [obj] (const juce::Identifier& key, int fallback)
    {
        return obj->hasProperty (key) ? (int) obj->getProperty (key) : fallback;
    };

    auto readString = [obj] (const juce::Identifier& key, const std::string& fallback)
    {
        return obj->hasProperty (key) ? obj->getProperty (key).toString().toStdString() : fallback;
    };

    // String arrays (excludePatterns) arrive as a JSON array of strings.
    auto readStringList = [obj] (const juce::Identifier& key,
                                 const std::vector<std::string>& fallback)
        -> std::vector<std::string>
    {
        if (! obj->hasProperty (key))
            return fallback;

        const auto value = obj->getProperty (key);

        if (auto* arr = value.getArray())
        {
            std::vector<std::string> out;

            for (const auto& entry : *arr)
            {
                const auto text = entry.toString().trim().toStdString();

                if (! text.empty())
                    out.push_back (text);
            }

            return out;
        }

        return fallback;
    };

    // Blend weights arrive either as { id: weight } objects or as
    // [{ id, weight }] arrays. Only strictly positive weights are kept.
    auto readWeights = [obj] (const juce::Identifier& key)
        -> std::vector<std::pair<std::string, double>>
    {
        std::vector<std::pair<std::string, double>> out;

        if (! obj->hasProperty (key))
            return out;

        const auto value = obj->getProperty (key);

        if (auto* map = value.getDynamicObject())
        {
            for (const auto& prop : map->getProperties())
            {
                const double weight = (double) prop.value;

                if (weight > 0.0)
                    out.emplace_back (prop.name.toString().toStdString(), weight);
            }
        }
        else if (auto* arr = value.getArray())
        {
            for (const auto& entry : *arr)
            {
                if (auto* item = entry.getDynamicObject())
                {
                    const auto id = item->getProperty ("id").toString().toStdString();
                    const double weight = (double) item->getProperty ("weight");

                    if (! id.empty() && weight > 0.0)
                        out.emplace_back (id, weight);
                }
            }
        }

        return out;
    };

    genSettings.keyPc         = juce::jlimit (0, 11, readInt ("keyPc", genSettings.keyPc));
    genSettings.scale         = readString ("scale", genSettings.scale);
    genSettings.styleId       = readString ("styleId", genSettings.styleId);
    genSettings.writerId      = readString ("writerId", genSettings.writerId);
    genSettings.archetypeId   = readString ("archetypeId", genSettings.archetypeId);
    genSettings.keysPersonaId = readString ("keysPersonaId", genSettings.keysPersonaId);
    genSettings.bassPersonaId = readString ("bassPersonaId", genSettings.bassPersonaId);
    genSettings.guitarPersonaId = readString ("guitarPersonaId", genSettings.guitarPersonaId);
    genSettings.excludePatterns = readStringList ("excludePatterns", genSettings.excludePatterns);
    genSettings.styleBlend    = readWeights ("styleWeights");
    genSettings.writerBlend   = readWeights ("writerWeights");
    genSettings.voicingBlend  = readWeights ("voicingWeights");
    genSettings.complexity    = juce::jlimit (1, 3, readInt ("complexity", genSettings.complexity));
    genSettings.reharmStrategy = juce::jlimit (0, 11, readInt ("reharm", genSettings.reharmStrategy));
    genSettings.sections      = juce::jlimit (0, 12, readInt ("sections", genSettings.sections));
    genSettings.barsPerSection = juce::jlimit (0, 64, readInt ("barsPerSection", genSettings.barsPerSection));
    // Tempo is fractional: a sampled loop at 87.35 BPM drifted ~0.35 s over
    // 32 bars when the song was forced to 87.
    genSettings.tempo         = juce::jlimit (30.0, 300.0,
                                              obj->hasProperty ("tempo") ? (double) obj->getProperty ("tempo")
                                                                        : genSettings.tempo);
    genSettings.seed          = 0;

    if (obj->hasProperty ("groove"))
    {
        if (auto* g = obj->getProperty ("groove").getDynamicObject())
        {
            auto readFloat = [g] (const juce::Identifier& key, float fallback)
            {
                return g->hasProperty (key) ? (float) (double) g->getProperty (key) : fallback;
            };

            genGroove.density  = juce::jlimit (0.0f, 1.0f, readFloat ("density", genGroove.density));
            genGroove.sustain  = juce::jlimit (0.0f, 1.0f, readFloat ("sustain", genGroove.sustain));
            genGroove.strum    = juce::jlimit (0.0f, 1.0f, readFloat ("strum", genGroove.strum));
            genGroove.swing    = juce::jlimit (-1.0f, 1.0f, readFloat ("swing", genGroove.swing));
            genGroove.humanize = juce::jlimit (0.0f, 1.0f, readFloat ("humanize", genGroove.humanize));
        }
    }
}

void CompositionController::randomize (const juce::var& options)
{
    cs::RandomizeLocks l;
    unsigned seed = 0;

    auto readLocks = [&l] (const juce::DynamicObject& obj)
    {
        auto flag = [&obj] (const char* id) { return (bool) obj.getProperty (id); };

        l.key        = flag ("key");
        l.scale      = flag ("scale");
        l.style      = flag ("style");
        l.writer     = flag ("writer");
        l.complexity = flag ("complexity");
        l.reharm     = flag ("reharm");
        l.tempo      = flag ("tempo");
        l.form       = flag ("form");
        l.facets     = flag ("facets");
    };

    if (auto* obj = options.getDynamicObject())
    {
        // New shape carries locks + overrides; the legacy shape is a bare locks
        // object, so treat the whole thing as locks when there is no `locks`.
        if (auto* locksObj = obj->getProperty ("locks").getDynamicObject())
            readLocks (*locksObj);
        else
            readLocks (*obj);

        if (auto* ov = obj->getProperty ("overrides").getDynamicObject())
        {
            auto has = [ov] (const char* key) { return ov->hasProperty (key); };

            if (has ("keyPc"))
            {
                genSettings.keyPc = juce::jlimit (0, 11, (int) ov->getProperty ("keyPc"));
                l.key = true;
            }

            if (has ("scale"))
            {
                genSettings.scale = ov->getProperty ("scale").toString().toStdString();
                l.scale = true;
            }

            if (has ("styleId"))
            {
                genSettings.styleId = ov->getProperty ("styleId").toString().toStdString();
                genSettings.styleBlend.clear();
                l.style = true;
            }

            if (has ("writerId"))
            {
                genSettings.writerId = ov->getProperty ("writerId").toString().toStdString();
                genSettings.writerBlend.clear();
                l.writer = true;
            }

            if (has ("complexity"))
            {
                genSettings.complexity = juce::jlimit (1, 3, (int) ov->getProperty ("complexity"));
                l.complexity = true;
            }

            if (has ("reharm"))
            {
                genSettings.reharmStrategy = juce::jlimit (0, 11, (int) ov->getProperty ("reharm"));
                l.reharm = true;
            }

            if (has ("tempo"))
            {
                genSettings.tempo = juce::jlimit (30.0, 300.0, (double) ov->getProperty ("tempo"));
                l.tempo = true;
            }
        }

        if (obj->hasProperty ("seed"))
            seed = (unsigned) (juce::int64) obj->getProperty ("seed");
    }

    genSettings = cs::randomizeSettings (genSettings, l, seed);

    // A re-rolled style/writer should take effect, so drop the blend that would
    // otherwise shadow the single selection (an override already cleared its own).
    if (l.style)
        genSettings.styleBlend.clear();

    if (l.writer)
        genSettings.writerBlend.clear();

    regenerate();
}

void CompositionController::changeGenre (const juce::var& params)
{
    if (genComposition.sections.empty())
        return;

    auto* o = params.getDynamicObject();
    bool styleSet = false;
    bool writerSet = false;

    if (o != nullptr)
    {
        if (o->hasProperty ("styleId"))
        {
            genSettings.styleId = o->getProperty ("styleId").toString().toStdString();
            genSettings.styleBlend.clear();
            styleSet = true;
        }

        if (o->hasProperty ("writerId"))
        {
            genSettings.writerId = o->getProperty ("writerId").toString().toStdString();
            genSettings.writerBlend.clear();
            writerSet = true;
        }
    }

    // A genre named by writer alone adopts that writer's default harmonic style,
    // so "switch to gospel" changes the voicing too, not just the form lens.
    if (writerSet && ! styleSet)
    {
        if (const auto* writer = cs::findWriter (genSettings.writerId))
        {
            genSettings.styleId = writer->styleId;
            genSettings.styleBlend.clear();
        }
    }

    // Adopt the genre's default tempo unless the caller pinned one. A genre is
    // as much a tempo as a voicing, so a ballad re-voice should land at ballad
    // speed rather than keep the previous feel.
    if (o != nullptr && o->hasProperty ("tempo"))
    {
        genSettings.tempo = juce::jlimit (30.0, 300.0, (double) o->getProperty ("tempo"));
    }
    else
    {
        const auto style = cs::resolveStyle (genSettings.styleId, genSettings.styleBlend);

        if (style.defaultTempo > 0)
            genSettings.tempo = juce::jlimit (30.0, 300.0, (double) style.defaultTempo);
    }

    // Same notes: re-voice the existing chord sequence in the new genre.
    genComposition = chordEngine.revoice (genComposition, genSettings);

    // And let the arrangement follow the genre.
    genArrangement = cs::arrangementForGenre (genSettings.styleId);
    engine->drums().setSequencerTempo (genSettings.tempo);

    genCritique = cs::applyStyleLens (cs::critiqueComposition (genComposition),
                                      genSettings.writerId, genSettings.styleId);
    applyRoleSounds();
    syncArrangementToMixer();
    rebuildSequence();
    callbacks.pushState();
}

juce::var CompositionController::buildComposition() const
{
    auto* o = new juce::DynamicObject();

    juce::Array<juce::var> sectionsArr;
    juce::Array<juce::var> flatArr;

    int sectionIndex = 0;

    for (const auto& sec : genComposition.sections)
    {
        const juce::String sectionName (sec.def.name);
        const juce::String roleLabel (cs::roleName (sec.def.role));

        auto* s = new juce::DynamicObject();
        s->setProperty ("id", juce::String (sec.def.id));
        s->setProperty ("name", sectionName);
        s->setProperty ("role", roleLabel);
        s->setProperty ("roleLabel", roleLabel);
        s->setProperty ("lengthBars", sec.def.lengthBars);
        s->setProperty ("beatsPerBar", sec.def.beatsPerBar);
        s->setProperty ("chordsPerBar", sec.def.chordsPerBar);
        s->setProperty ("keyShift", sec.def.keyShift);

        juce::Array<juce::var> chordsArr;

        for (const auto& gc : sec.chords)
        {
            auto v = chordToVar (gc, sectionIndex, sectionName, roleLabel);
            chordsArr.add (v);
            flatArr.add (v);
        }

        s->setProperty ("chords", chordsArr);
        sectionsArr.add (juce::var (s));
        ++sectionIndex;
    }

    o->setProperty ("sections", sectionsArr);
    o->setProperty ("flat", flatArr);

    auto* summary = new juce::DynamicObject();
    summary->setProperty ("sectionCount", (int) genComposition.sections.size());
    summary->setProperty ("chordCount", flatArr.size());
    summary->setProperty ("tempo", genSettings.tempo);
    summary->setProperty ("keyName", juce::String (cs::pitchClassName (genSettings.keyPc)));

    const auto* scale = cs::findScale (genSettings.scale);
    summary->setProperty ("scaleName", scale != nullptr ? juce::String (scale->name)
                                                        : juce::String (genSettings.scale));

    o->setProperty ("summary", juce::var (summary));

    return juce::var (o);
}

juce::var CompositionController::buildSequenceSummary() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("name", juce::String (genSequence.name));
    o->setProperty ("tempo", genSequence.tempo);
    o->setProperty ("beatsPerBar", genSequence.beatsPerBar);
    o->setProperty ("totalBars", merged.totalBars);
    o->setProperty ("eventCount", (int) merged.events.size());
    o->setProperty ("audioClipCount", (int) merged.audioClips.size());

    juce::Array<juce::var> names;

    for (const auto& n : merged.trackNames)
        names.add (juce::String (n));

    o->setProperty ("trackNames", names);

    return juce::var (o);
}

juce::var CompositionController::buildCritique() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("score", genCritique.score);
    o->setProperty ("summary", juce::String (genCritique.summary));
    o->setProperty ("scoreDelta", genCritique.scoreDelta);
    o->setProperty ("contradictions", genCritique.contradictionsFound);

    juce::Array<juce::var> arr;

    for (const auto& f : genCritique.findings)
    {
        auto* fo = new juce::DynamicObject();
        fo->setProperty ("id", juce::String (f.id));
        fo->setProperty ("severity", juce::String (cs::severityName (f.severity)));
        fo->setProperty ("adjustedSeverity", juce::String (cs::severityName (f.adjustedSeverity)));
        fo->setProperty ("category", juce::String (f.category));
        fo->setProperty ("sectionIndex", f.sectionIndex);
        fo->setProperty ("bar", f.bar);
        fo->setProperty ("message", juce::String (f.message));
        fo->setProperty ("suggestion", juce::String (f.suggestion));
        fo->setProperty ("fixType", juce::String (f.fixType));
        fo->setProperty ("styleExcused", f.styleExcused);
        fo->setProperty ("styleNote", juce::String (f.styleNote));
        arr.add (juce::var (fo));
    }

    o->setProperty ("findings", arr);
    return juce::var (o);
}

juce::var CompositionController::buildRoleControls() const
{
    juce::Array<juce::var> tracks;

    for (int i = 0; i < cs::kRoleCount; ++i)
    {
        const auto role = (cs::TrackRole) i;
        const auto& rs = genArrangement.roles[(size_t) i];

        auto* t = new juce::DynamicObject();
        t->setProperty ("index", i);
        t->setProperty ("roleId", juce::String (cs::roleId (role)));
        t->setProperty ("roleName", juce::String (cs::roleName (role)));
        t->setProperty ("blurb", juce::String (cs::roleBlurb (role)));
        t->setProperty ("soundName", juce::String (engine->tracks[(size_t) i].synthPatch().name));

        juce::Array<juce::var> controls;

        auto addRange = [&controls] (const char* id, const char* label,
                                     double value, double mn, double mx, double step)
        {
            auto* c = new juce::DynamicObject();
            c->setProperty ("id", id);
            c->setProperty ("label", label);
            c->setProperty ("type", "range");
            c->setProperty ("value", value);
            c->setProperty ("min", mn);
            c->setProperty ("max", mx);
            c->setProperty ("step", step);
            controls.add (juce::var (c));
        };

        {
            auto* c = new juce::DynamicObject();
            c->setProperty ("id", "mode");
            c->setProperty ("label", "Mode");
            c->setProperty ("type", "select");
            c->setProperty ("value", rs.mode);

            juce::Array<juce::var> options;

            for (int m = 0; m < cs::modeCount (role); ++m)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("value", m);
                o->setProperty ("label", juce::String (cs::modeLabel (role, m)));
                options.add (juce::var (o));
            }

            c->setProperty ("options", options);
            controls.add (juce::var (c));
        }

        addRange ("octave", "Octave", rs.octave, -2, 2, 1);

        if (role == cs::TrackRole::Synth || role == cs::TrackRole::Lead)
            addRange ("rate", "Rate", rs.rate, 1, 4, 1);

        if (role == cs::TrackRole::Guitar || role == cs::TrackRole::Rhythm)
            addRange ("strumMs", "Strum", rs.strumMs, 0, 80, 2);

        addRange ("gatePct", "Gate", rs.gatePct, 10, 150, 5);
        addRange ("gain", "Level", rs.gain, 0, 1.5, 0.01);
        addRange ("pan", "Pan", rs.pan, 0, 1, 0.01);

        t->setProperty ("controls", controls);
        tracks.add (juce::var (t));
    }

    return juce::var (tracks);
}

void CompositionController::applyRoleParam (int trackIndex, const juce::String& id, const juce::var& value)
{
    if (! juce::isPositiveAndBelow (trackIndex, cs::kRoleCount))
        return;

    auto& rs = genArrangement.roles[(size_t) trackIndex];
    const double v = (double) value;

    if (id == "mode")            rs.mode = (int) v;
    else if (id == "octave")     rs.octave = juce::jlimit (-2, 2, (int) v);
    else if (id == "rate")       rs.rate = juce::jlimit (1, 4, (int) v);
    else if (id == "strumMs")    rs.strumMs = (float) v;
    else if (id == "gatePct")    rs.gatePct = (float) v;
    else if (id == "gain")     { rs.gain = (float) v; engine->tracks[(size_t) trackIndex].gain = rs.gain; }
    else if (id == "pan")      { rs.pan = (float) v;  engine->tracks[(size_t) trackIndex].pan = rs.pan; }
    else if (id == "enabled")    rs.enabled = (bool) value;

    rebuildSequence();
    callbacks.pushState();
}

void CompositionController::setTrackMix (int trackIndex, const juce::var& patch)
{
    if (! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;

    auto* o = patch.getDynamicObject();

    if (o == nullptr)
        return;

    auto& track = engine->tracks[(size_t) trackIndex];

    if (o->hasProperty ("mute"))
        track.mute = (bool) o->getProperty ("mute");

    if (o->hasProperty ("solo"))
        track.solo = (bool) o->getProperty ("solo");

    auto finite = [] (const juce::var& v, double fallback)
    {
        const double d = (double) v;
        return std::isfinite (d) ? d : fallback;
    };

    if (o->hasProperty ("gain"))
    {
        const auto gain = (float) juce::jlimit (0.0, 1.5, finite (o->getProperty ("gain"), track.gain.load()));

        if (trackIndex < cs::kRoleCount)
            genArrangement.roles[(size_t) trackIndex].gain = gain;

        track.gain = gain;
    }

    if (o->hasProperty ("pan"))
    {
        const auto pan = (float) juce::jlimit (0.0, 1.0, finite (o->getProperty ("pan"), track.pan.load()));

        if (trackIndex < cs::kRoleCount)
            genArrangement.roles[(size_t) trackIndex].pan = pan;

        track.pan = pan;
    }

    // Sidechain ducking is engine state like mute/solo (saved with the
    // project), not arrangement state: no role sync. Partial patches are
    // honoured; Track::setDuck clamps every field and drops bad keys.
    if (auto* d = o->getProperty ("duck").getDynamicObject())
    {
        auto s = track.duckSettings();

        // Clamp before the narrowing cast: a hostile 1e300 would otherwise
        // be undefined behaviour, and setDuck only sees the int.
        if (d->hasProperty ("keyDrumChannel"))
            s.keyChannel = (int) juce::jlimit (-1.0, 1024.0, finite (d->getProperty ("keyDrumChannel"), s.keyChannel));

        if (d->hasProperty ("keyTrack"))
            s.keyTrack = (int) juce::jlimit (-1.0, 1024.0, finite (d->getProperty ("keyTrack"), s.keyTrack));

        if (d->hasProperty ("depthDb"))
            s.depthDb = (float) finite (d->getProperty ("depthDb"), s.depthDb);

        if (d->hasProperty ("thresholdDb"))
            s.thresholdDb = (float) finite (d->getProperty ("thresholdDb"), s.thresholdDb);

        if (d->hasProperty ("attackMs"))
            s.attackMs = (float) finite (d->getProperty ("attackMs"), s.attackMs);

        if (d->hasProperty ("releaseMs"))
            s.releaseMs = (float) finite (d->getProperty ("releaseMs"), s.releaseMs);

        track.setDuck (s);
    }

    callbacks.pushState();
}

void CompositionController::setMasterLevel (double gain)
{
    if (std::isfinite (gain))
        engine->masterGain = (float) juce::jlimit (0.0, 1.5, gain);

    callbacks.pushState();
}

static cs::PitchStack pitchFromVar (const juce::var& patch, const cs::PitchStack& fallback)
{
    auto* o = patch.getDynamicObject();
    cs::PitchStack p = fallback;
    if (o == nullptr)
        return p;
    auto finite = [] (const juce::var& v, double fb) { const double d = (double) v; return std::isfinite (d) ? d : fb; };
    if (o->hasProperty ("transpose"))
        p.transpose = (int) finite (o->getProperty ("transpose"), p.transpose);
    if (o->hasProperty ("pitchCents"))
        p.pitchCents = (float) finite (o->getProperty ("pitchCents"), p.pitchCents);
    if (o->hasProperty ("tuningHz"))
        p.tuningHz = (float) finite (o->getProperty ("tuningHz"), p.tuningHz);
    p.clamp();
    return p;
}

void CompositionController::setGlobalPitch (const juce::var& patch)
{
    auto p = pitchFromVar (patch, engine->globalPitchStack());
    engine->setGlobalPitch (p.transpose, p.pitchCents, p.tuningHz);
    callbacks.pushState();
}

void CompositionController::setTrackPitch (int trackIndex, const juce::var& patch)
{
    if (! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;
    auto& track = engine->tracks[(size_t) trackIndex];
    auto p = pitchFromVar (patch, track.trackPitchStack());
    track.setPitch (p.transpose, p.pitchCents, p.tuningHz);
    callbacks.pushState();
}

void CompositionController::setInstrumentPitch (int trackIndex, const juce::var& patch)
{
    if (! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;
    auto& track = engine->tracks[(size_t) trackIndex];
    if (track.instrumentSlot() == nullptr)
        return;
    auto p = pitchFromVar (patch, track.instrumentPitchStack());
    track.setInstrumentPitch (p.transpose, p.pitchCents, p.tuningHz);
    callbacks.pushState();
}

void CompositionController::syncArrangementToMixer()
{
    for (int i = 0; i < cs::kRoleCount; ++i)
    {
        engine->tracks[(size_t) i].gain = genArrangement.roles[(size_t) i].gain;
        engine->tracks[(size_t) i].pan = genArrangement.roles[(size_t) i].pan;
    }
}

void CompositionController::applyRoleSounds()
{
    // The generator used to leave every role on the default single-sine patch,
    // so an eight-role progression played as eight identical sine waves. Give
    // each role its produced default (Source/music/RoleSounds), flavoured by the
    // style's genre family. A user-loaded instrument plays instead of the synth,
    // so leave that track (and its patch) untouched.
    for (int i = 0; i < cs::kRoleCount; ++i)
    {
        auto& t = engine->tracks[(size_t) i];

        if (! t.hasInstrument())
            t.setSynthPatch (cs::rolePatch ((cs::TrackRole) i, genSettings.styleId));
    }
}
