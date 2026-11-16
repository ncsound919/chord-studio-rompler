#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "audio/AutomixAssets.h"

#include <atomic>
#include <functional>

class CompositionController;
class ProgressionLibraryController;
class DrumMachineController;

// Project + file I/O controller: the .cstudio project save/load, the single
// -file exports (MIDI / WAV / MP3 / AAC), the multi-file exports (stem sets
// and sample kits) and MPC project import. Ninth and last controller extracted
// out of MainComponent (ROADMAP Phase 1a, step 6b).
//
// It also owns the export worker pool and its busy flag -- the infrastructure
// behind `runExportJob` -- since every bounce in here runs on it. The remaining
// MainComponent keeps only `previewChord`/`exportSketch`, which have their own
// chooser.
class ProjectIoController
{
public:
    struct ExportResult
    {
        bool ok = false;
        juce::String message;
    };

    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushState;
        std::function<void()> pushTracks;
        std::function<void (const juce::String&, const juce::var&)> emitEvent;
        std::function<int()> currentTrack;
    };

    ProjectIoController (juce::Component* owner,
                         cs::AudioEngine* engine,
                         CompositionController* composition,
                         ProgressionLibraryController* progression,
                         DrumMachineController* drums,
                         juce::ApplicationProperties* appProperties,
                         Callbacks callbacks);

    ~ProjectIoController();

    // Drains the export pool. Called from the owner's destructor at the same
    // spot the old inline removeAllJobs() ran.
    void shutdown();

    bool exportBusy() const { return busy.load(); }

    void saveProject();
    // Save through the chooser, then report whether it saved (quit prompt).
    void saveProjectThen (std::function<void (bool)> after);
    void loadProject();

    // Chooser-free project I/O (autosave, recovery, tests).
    bool writeProjectTo (const juce::File& file, juce::String& error);
    bool readProjectFrom (const juce::File& file, juce::String& error);
    static juce::File projectDataDir (const juce::File& projectFile);

    // The folder generated assets for the open project belong in: the
    // project's own "<name>_[ProjectData]" folder (beside Kit.csk), so two
    // projects saved in one directory never share -- and overwrite -- each
    // other's automix IRs. Before the first save it is an app-data scratch
    // folder; saving carries those files into the project (writeProjectTo).
    juce::File projectAssetRoot() const;
    // Copies timeline audio that lives outside `folder` into it and relinks
    // the clips (project save).
    void collectTimelineAudio (const juce::File& folder);
    static juce::File unsavedAssetRoot();

    // Once a project is saved or opened, point the drum controller's takes at
    // that project's own folder so recorded samples live (and travel) with it
    // instead of piling up in a global scratch folder. Before the first save
    // the controller keeps its default Music/ChordStudio/Recordings folder.
    void syncRecordingsFolder();

    // Automix stem capture: what the TypeScript engine analyses.
    struct AutomixStem
    {
        int hostTrack = -1;          // 0..kNumTracks-1, or AudioEngine::drumChannelStem (k)
        int drumChannel = -1;        // drum-machine output channel, or -1 for a host track
        juce::String name;
        juce::String roleHint;       // automix TrackRole id, or empty
        double gain = 1.0;           // the fader when captured (drum channel volume for drums)
        cs::automix::StemPcm pcm;
    };

    struct AutomixCapture
    {
        bool ok = false;
        bool cancelled = false;
        juce::String message;
        double bpm = 0.0;
        double hostSampleRate = 0.0;
        double masterGain = 1.0;     // baked into every stem: 1, stems skip the master
        double userMasterGain = 1.0; // the master fader when captured
        double seconds = 0.0;        // analysed (the representative windows, joined)
        double songSeconds = 0.0;    // the whole song
        int windows = 0;
        int stemCount = 0;
    };

    // Called on the export worker (or inline when the request is refused):
    // callers marshal to the message thread themselves. `stem` is called once
    // per finished stem so no more than one encoded stem is held at a time;
    // `done` exactly once, last.
    struct AutomixCaptureCallbacks
    {
        std::function<void (int index, int count, const juce::String& name)> progress;
        std::function<void (AutomixStem stem, int index, int count)> stem;
        std::function<void (AutomixCapture summary)> done;
    };

    // Renders the whole song (capped at 10 minutes) for every audible host
    // track and every drum output channel with a sample, WITHOUT the master
    // chain, streaming each to a mono 16-bit temp file at `targetRate` while
    // measuring where it is active. Then keeps up to `maxSeconds` of
    // representative windows (the same ones for every stem; see
    // chooseAnalysisWindows). Memory stays at one stem's excerpt, not the song.
    // Live playback is silent while each stem renders (the bounce owns the
    // graph); cancelAutomixCapture() stops it within one audio block.
    void captureAutomixStems (double maxSeconds, double targetRate, AutomixCaptureCallbacks captureCallbacks);
    void cancelAutomixCapture() noexcept { automixCancel = true; }

    // The open project, or an invalid File when nothing has been saved.
    juce::File currentProjectFile() const { return lastProjectFile; }

    // Unsaved changes: set by every mutating bridge call, cleared by a save
    // or a load.
    void markDirty() { dirty = true; }
    bool isDirty() const { return dirty; }

    // Autosave + crash recovery. beginSession() drops a lock file that a clean
    // shutdown (endSession) removes; finding it at startup means the last run
    // crashed or was killed, and the autosave can be offered back.
    static juce::File autosaveFile();
    // Tests redirect the autosave/lock folder so they never touch (or delete)
    // the user's real crash-recovery files. Empty = the app data folder.
    static void setSessionDataDirectoryForTesting (const juce::File& directory);
    static juce::File sessionLockFile();
    // Returns false when the save was deferred because audio is playing
    // (serialising plugin state holds renderLock and would mute playback);
    // the caller retries shortly. True otherwise (saved, or nothing to save).
    bool autosaveIfDirty();
    void beginSession();
    void endSession();
    bool recoveryAvailable() const;
    void restoreAutosave();
    void dismissRecovery();
    void exportMidiFile();
    void renderWavFile();

    // Renders the current sequence (no export normalization) and reports its
    // integrated LUFS — the automix drive loop's feedback reading. Runs on the
    // export worker; `done` is called from that thread, so callers must marshal
    // back to the message thread before touching the UI.
    void measureMixLufs (std::function<void (bool ok, double lufs, const juce::String& message)> done);

    // Chooser-free export paths (the chooser versions call these; tests and
    // journeys drive them directly). renderWavTo and renderStems are safe on
    // the export worker; exportMidiTo and planStems read composition state
    // and belong on the message thread.
    struct StemJob
    {
        juce::File folder;
        cs::Sequence seq;
        std::vector<std::pair<int, juce::String>> plan;
        juce::String keyLine;
        double sampleRateHz = 0.0;
    };
    bool exportMidiTo (const juce::File& file);
    ExportResult renderWavTo (const juce::File& file, const cs::Sequence& seq);
    bool planStems (const juce::File& folder, StemJob& job, juce::String& error);
    ExportResult renderStems (const StemJob& job);
    void exportMp3File();
    void exportAacFile();
    void importMpcProject();
    void exportStems();
    void exportSamples (const juce::var& options);

private:
    void setExportBusy (bool busyNow);
    // Post-chooser half of loadProject: asks about unsaved changes, then loads.
    void loadChosenProject (const juce::File& file);
    // The load itself, once discarding the open song is agreed. No dialog.
    void loadProjectFileNow (const juce::File& file);
    // Returns false (and runs nothing) when another export is already running.
    bool runExportJob (const juce::String& startedMessage,
                       std::function<ExportResult()> work);

    // Guards the async dialog/export hops: completions are skipped once the
    // owner is gone. Owner-alive also implies this controller, the engine and
    // the other controllers are alive.
    juce::Component::SafePointer<juce::Component> owner;
    std::atomic<bool> automixCancel { false };
    cs::AudioEngine* engine;
    CompositionController* composition;
    ProgressionLibraryController* progression;
    DrumMachineController* drums;
    juce::ApplicationProperties* appProperties;
    Callbacks callbacks;

    // Bounces and format conversions run here, never on the message thread: a
    // full offline render plus ffmpeg's waitForProcessToFinish is minutes of
    // frozen UI otherwise. Single-threaded on purpose -- AudioEngine's render
    // lock serialises bounces anyway, so a second worker would only queue.
    juce::ThreadPool exportPool { 1 };
    std::atomic<bool> busy { false };

    std::unique_ptr<juce::FileChooser> chooser;
    juce::File lastProjectFile;
    bool dirty = false;
    bool autosavedSinceDirty = false;
    bool recoverable = false;
};
