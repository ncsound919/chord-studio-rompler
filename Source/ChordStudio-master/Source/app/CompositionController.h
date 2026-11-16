#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "chords/ChordEngine.h"
#include "chords/Critic.h"
#include "music/Sequence.h"
#include "music/Timeline.h"
#include "music/TrackRole.h"
#include "music/SongFile.h"

#include <functional>

// Composition controller: the generation core and its state. Sixth controller
// extracted out of MainComponent (ROADMAP Phase 1a, step 4b, the second half
// of step 4).
//
// Owns the whole generator cluster -- ChordEngine, EngineSettings, the
// generated composition, the critique, the sequence, the arrangement and the
// groove macro -- and the methods that produce or reshape it. The remaining
// MainComponent translation units read/write that state through the
// accessors below (the settled pattern: this is the one place the composition
// lives, but the not-yet-extracted drums/hardware/export/file code still
// needs to touch it).
//
// `previewChord`, `exportSketch` and `playPad` stay on MainComponent: they are
// playback/export routines tied to the WebView, the file chooser and the
// audio engine's live-chord transport, not composition state. They read the
// state through these accessors.
//
// UI feedback (the state push after regenerating) comes back through
// Callbacks; the audio engine is reached through the pointer supplied at
// construction (drums tempo, mixer gain/pan mirrors).
class CompositionController
{
public:
    struct Callbacks
    {
        std::function<void()> pushState;
        // Called whenever the merged song changes (regenerate, clip edit), so
        // the owner can republish it to a playing transport. Optional.
        std::function<void()> sequenceChanged;
    };

    CompositionController (cs::AudioEngine* engine, Callbacks callbacks);

    void regenerate();
    void rebuildSequence();
    void applySettingsPatch (const juce::var& patch);
    // options: { locks: RandomizeLocks, overrides: { keyPc, scale, styleId,
    // writerId, complexity, reharm, tempo }, seed }. The legacy shape (a bare
    // locks object) is also accepted. Locked fields keep their (possibly
    // overridden) value; unlocked fields are re-rolled.
    void randomize (const juce::var& options);
    // Keep the current chord sequence, but re-voice and re-arrange it in a new
    // genre: { styleId, writerId }. "Same notes, different genre."
    void changeGenre (const juce::var& params);

    juce::var buildComposition() const;
    juce::var buildSequenceSummary() const;
    juce::var buildCritique() const;
    juce::var buildRoleControls() const;

    // The whole song for the project file, and restoring it note-for-note.
    cs::SongState songState() const;
    void restoreSong (const cs::SongState& song);

    // Back to the default song: settings, composition, arrangement and groove
    // all as constructed, with the sequence and critique rebuilt from them. A
    // v1 project saved no <song>, so loading one needs this -- otherwise the
    // song that happened to be open stays loaded and silently becomes part of
    // the project that was just opened.
    void resetSong();

    void applyRoleParam (int trackIndex, const juce::String& id, const juce::var& value);
    // Mixer strip: { mute, solo, gain, pan } for any channel. Role channels
    // keep gain/pan in the arrangement (so they save with the song); extra
    // channels set the engine directly. Mute/solo are engine state (saved in
    // the project's <track> elements).
    void setTrackMix (int trackIndex, const juce::var& patch);
    // Master fader, 0..1.5 (saved in the project's <master gain>).
    void setMasterLevel (double gain);
    // Pitch scopes: global / track / instrument (transpose st, pitch cents, A4 Hz).
    void setGlobalPitch (const juce::var& patch);
    void setTrackPitch (int trackIndex, const juce::var& patch);
    void setInstrumentPitch (int trackIndex, const juce::var& patch);
    void syncArrangementToMixer();

    // Assign the produced default patch (Source/music/RoleSounds) to each role's
    // track, flavoured by the style's genre family. Called on generate and genre
    // change; a track with a user-loaded instrument is left untouched.
    void applyRoleSounds();

    // State access for the surviving MainComponent subsystems.
    cs::EngineSettings& settings() { return genSettings; }
    const cs::EngineSettings& settings() const { return genSettings; }
    cs::GeneratedComposition& composition() { return genComposition; }
    const cs::GeneratedComposition& composition() const { return genComposition; }
    cs::Critique& critique() { return genCritique; }
    const cs::Critique& critique() const { return genCritique; }
    // What the transport, exports and bounce play: the generated arrangement
    // plus the user's timeline clips (see Timeline.h).
    const cs::Sequence& sequence() const { return merged; }
    // The chord engine's own output, without user clips.
    const cs::Sequence& generatedSequence() const { return genSequence; }
    // User clips. Call timelineChanged() after editing so the merged sequence
    // is rebuilt.
    cs::Timeline& timeline() { return userTimeline; }
    const cs::Timeline& timeline() const { return userTimeline; }
    void timelineChanged() { refreshMerged(); }
    // Undo/redo for timeline edits: call timelineSnapshot() before a change.
    void timelineSnapshot();
    // Drops the snapshot just taken when the edit it guarded was refused.
    void timelineDiscardSnapshot() { if (! timelineUndoStack.empty()) timelineUndoStack.pop_back(); }
    bool timelineUndo();
    bool timelineRedo();
    // Everything the Timeline view draws: clips with notes, the generated
    // notes (read-only), song length and undo state.
    juce::var timelineState() const;
    // Appends live-recorded notes to the arrangement, converting song beats
    // (0-based) to the Sequence's bar/beat form. Returns how many were added.
    int addRecordedNotes (const std::vector<cs::RecordedNote>& notes);
    cs::ArrangementSettings& arrangement() { return genArrangement; }
    const cs::ArrangementSettings& arrangement() const { return genArrangement; }
    cs::GrooveSettings& groove() { return genGroove; }
    const cs::GrooveSettings& groove() const { return genGroove; }

private:
    cs::AudioEngine* engine = nullptr;
    Callbacks callbacks;

    cs::ChordEngine chordEngine;
    cs::EngineSettings genSettings;
    cs::GeneratedComposition genComposition;
    cs::Critique genCritique;
    cs::Sequence genSequence;
    cs::Timeline userTimeline;
    std::vector<cs::Timeline> timelineUndoStack, timelineRedoStack;
    cs::Sequence merged;   // genSequence + compiled userTimeline
    void refreshMerged();
    cs::ArrangementSettings genArrangement;
    cs::GrooveSettings genGroove;
};
