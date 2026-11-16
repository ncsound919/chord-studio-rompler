// ProjectIoController: project save/load, exports and MPC import, extracted
// from MainComponent. Bounce/export completions keep the exact behaviour of
// the originals, guarded on owner liveness (the owner's destructor drains the
// pool before the controller is destroyed).
#include "app/ProjectIoController.h"
#include "app/MainComponentInternal.h"
#include "app/CompositionController.h"
#include "app/ProgressionLibraryController.h"
#include "app/DrumMachineController.h"

#include "chords/Scale.h"
#include "drums/XpmFile.h"
#include "music/MidiWriter.h"
#include "util/SafeParse.h"
#include "util/SafePath.h"

#include <map>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace csapp;

ProjectIoController::ProjectIoController (juce::Component* ownerComponent,
                                          cs::AudioEngine* engineToUse,
                                          CompositionController* compositionToUse,
                                          ProgressionLibraryController* progressionToUse,
                                          DrumMachineController* drumsToUse,
                                          juce::ApplicationProperties* appPropertiesToUse,
                                          Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      composition (compositionToUse),
      progression (progressionToUse),
      drums (drumsToUse),
      appProperties (appPropertiesToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);
    jassert (composition != nullptr);
    jassert (progression != nullptr);
    jassert (drums != nullptr);
    jassert (appProperties != nullptr);

    // A project whose plugins are missing (or fail to instantiate) still loads
    // but is incomplete. Report that instead of leaving the user to discover it
    // as a silently empty slot. Fires on the message thread, either during
    // applyProjectState (known-missing) or when the async restores settle.
    engine->onProjectLoadIssues = [this] (const juce::StringArray& issues)
    {
        if (owner.getComponent() == nullptr || issues.isEmpty())
            return;

        callbacks.notify (false, "Project loaded with "
                                     + juce::String (issues.size())
                                     + (issues.size() == 1 ? " plugin issue: " : " plugin issues: ")
                                     + issues.joinIntoString ("; "));
    };
}

ProjectIoController::~ProjectIoController()
{
    if (engine != nullptr)
        engine->onProjectLoadIssues = {};
}

void ProjectIoController::shutdown()
{
    exportPool.removeAllJobs (true, 120000);
}

void ProjectIoController::setExportBusy (bool busyNow)
{
    callbacks.emitEvent ("exportBusy", juce::var (busyNow));
}

bool ProjectIoController::runExportJob (const juce::String& startedMessage,
                                        std::function<ExportResult()> work)
{
    if (work == nullptr)
        return false;

    // One bounce at a time. Without this, two exports would serialise on the
    // engine's render lock anyway, but the second would look hung.
    if (busy.exchange (true))
    {
        callbacks.notify (false, "An export is already running.");
        return false;
    }

    setExportBusy (true);
    callbacks.notify (true, startedMessage);

    exportPool.addJob ([this, ownerCopy = owner, work]
    {
        ExportResult result;

        try
        {
            result = work();
        }
        catch (const std::exception& e)
        {
            result = { false, "Export failed: " + juce::String (e.what()) };
        }
        catch (...)
        {
            result = { false, "Export failed" };
        }

        juce::MessageManager::callAsync ([this, ownerCopy, result]() mutable
        {
            if (ownerCopy.getComponent() == nullptr)
                return;

            busy = false;
            setExportBusy (false);
            callbacks.notify (result.ok, result.message);
        });
    });

    return true;
}

juce::File ProjectIoController::projectDataDir (const juce::File& projectFile)
{
    return projectFile.getParentDirectory()
               .getChildFile (projectFile.getFileNameWithoutExtension() + "_[ProjectData]");
}

juce::File ProjectIoController::unsavedAssetRoot()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Chord Studio")
               .getChildFile ("Unsaved Project");
}

juce::File ProjectIoController::projectAssetRoot() const
{
    return lastProjectFile.existsAsFile() ? projectDataDir (lastProjectFile) : unsavedAssetRoot();
}

void ProjectIoController::syncRecordingsFolder()
{
    if (drums != nullptr)
        drums->recordingsFolder = projectAssetRoot().getChildFile ("Recordings");
}

void ProjectIoController::collectTimelineAudio (const juce::File& folder)
{
    std::map<std::string, std::string> copied;
    int failed = 0;

    for (const auto& a : composition->timeline().audioClips())
    {
        if (copied.count (a.path) != 0)
            continue;

        const juce::String path (juce::CharPointer_UTF8 (a.path.c_str()));

        if (path.startsWith ("\\\\") || path.startsWith ("//") || ! juce::File::isAbsolutePath (path))
            continue;

        const juce::File src (path);

        // Already part of the project (its Audio or Recordings folder).
        if (src.isAChildOf (folder.getParentDirectory()) || ! src.existsAsFile())
            continue;

        if (! folder.createDirectory())
        {
            ++failed;
            continue;
        }

        const auto dst = folder.getNonexistentChildFile (src.getFileNameWithoutExtension(), src.getFileExtension(), false);

        if (src.copyFileTo (dst))
            copied[a.path] = dst.getFullPathName().toStdString();
        else
            ++failed;
    }

    for (const auto& [from, to] : copied)
        composition->timeline().relinkAudio (from, to);

    if (! copied.empty())
    {
        composition->timelineChanged();
        engine->setLiveSequence (composition->sequence());
    }

    if (failed > 0)
        callbacks.notify (false, juce::String (failed) + " audio file(s) could not be copied into the project; they stay where they are");
}

bool ProjectIoController::writeProjectTo (const juce::File& file, juce::String& error)
{
    auto xml = engine->createProjectState();

    if (xml == nullptr)
    {
        error = "Could not capture the mixer state.";
        return false;
    }

    // v2: the song itself (settings, chords, arrangement, groove) and the drum
    // kit travel with the mixer. v1 saved only the mixer and plugins.
    xml->addChildElement (cs::songToXml (composition->songState()).release());

    const auto dataDir = projectDataDir (file);

    // User clips (recorded takes, drawn notes, placed drum patterns, audio).
    // Optional element: an older build ignores it and keeps the generated song.
    // A real save first copies every audio file into the project's Audio
    // folder and stores it relative to the project, so the project folder
    // travels whole; the autosave keeps absolute paths and copies nothing.
    if (! composition->timeline().empty())
    {
        const bool collect = file != autosaveFile();

        if (collect)
            collectTimelineAudio (dataDir.getChildFile ("Audio"));

        cs::Timeline saved = composition->timeline();
        const auto base = file.getParentDirectory();

        if (collect)
            saved.mapAudioPaths ([&base] (const std::string& p)
            {
                const juce::File f (juce::String (juce::CharPointer_UTF8 (p.c_str())));
                return f.isAChildOf (base) ? f.getRelativePathFrom (base).replaceCharacter ('\\', '/').toStdString() : p;
            });

        xml->createNewChildElement ("timeline")->addTextElement (juce::String (juce::CharPointer_UTF8 (saved.toText().c_str())));
    }
    const auto kitFile = dataDir.getChildFile ("Kit.csk");

    if (! dataDir.createDirectory())
    {
        error = "Could not create " + dataDir.getFullPathName();
        return false;
    }

    juce::String kitError;

    if (! drums->saveKitTo (kitFile, kitError))
    {
        error = "Could not save the drum kit: " + kitError;
        return false;
    }

    auto* kit = xml->createNewChildElement ("kit");
    kit->setAttribute ("file", kitFile.getRelativePathFrom (file.getParentDirectory()));

    // Automix IRs written before this save (the unsaved scratch folder, or the
    // previous project's folder on a Save As) are copied in, so the saved file
    // never points at a folder that is not part of the project. A failed copy
    // does not block the save: the reverb keeps its current, working path.
    int carriedIrs = 0;
    const auto irError = cs::automix::carryAutomixIrs (*xml, dataDir.getChildFile ("Automix").getChildFile ("IR"), carriedIrs);

    if (irError.isNotEmpty())
        callbacks.notify (false, "Saved, but " + irError);

    try
    {
        // XmlElement::writeTo goes through a temporary file, so a failed write
        // never truncates the previous project.
        if (! xml->writeTo (file))
        {
            error = "Could not write " + file.getFullPathName();
            return false;
        }
    }
    catch (const std::exception& e)
    {
        error = "Could not write project file: " + juce::String (e.what());
        return false;
    }

    return true;
}

bool ProjectIoController::readProjectFrom (const juce::File& file, juce::String& error)
{
    // Project files are untrusted input: cap the size and nesting depth before
    // JUCE's recursive parser runs.
    constexpr juce::int64 kMaxProjectBytes = 64 * 1024 * 1024;
    juce::String parseError;
    auto xml = cs::safe::parseXmlFile (file, kMaxProjectBytes, cs::safe::kMaxXmlDepth, parseError);

    if (xml == nullptr)
    {
        error = "Not a valid project file.";
        return false;
    }

    // A moved or copied project folder leaves automix IR paths pointing at the
    // old location; repoint them at the copies inside this project.
    cs::automix::repairAutomixIrs (*xml, projectDataDir (file).getChildFile ("Automix").getChildFile ("IR"));

    switch (engine->applyProjectState (*xml))
    {
        case cs::AudioEngine::ProjectLoadResult::ok:
            break;

        case cs::AudioEngine::ProjectLoadResult::tooNew:
            error = "This project was saved by a newer version of Chord Studio and can't be opened.";
            return false;

        case cs::AudioEngine::ProjectLoadResult::notAProject:
        default:
            error = "Not a valid project file.";
            return false;
    }

    juce::StringArray warnings;

    if (const auto* songXml = xml->getChildByName ("song"))
    {
        cs::SongState song;
        juce::String songError;

        if (cs::songFromXml (*songXml, song, songError))
            composition->restoreSong (song);
        else
            warnings.add ("song not restored (" + songError + ")");
    }

    // The timeline loads after the song (restoreSong keeps clips; this sets
    // them): a project without <timeline> has none.
    {
        cs::Timeline loaded;
        std::string timelineError;

        if (const auto* tl = xml->getChildByName ("timeline"))
        {
            if (! cs::Timeline::fromText (tl->getAllSubText().toStdString(), loaded, timelineError))
                warnings.add ("timeline not restored (" + juce::String (timelineError) + ")");
        }

        // Relative audio paths resolve inside the project's folder only (a
        // project cannot reach out with ../); anything else stays missing.
        const auto base = file.getParentDirectory();
        loaded.mapAudioPaths ([&base] (const std::string& p)
        {
            const juce::String s (juce::CharPointer_UTF8 (p.c_str()));

            if (juce::File::isAbsolutePath (s) || s.startsWith ("\\\\") || s.startsWith ("//") || s.contains (".."))
                return p;

            const auto f = base.getChildFile (s);
            return f.isAChildOf (base) ? f.getFullPathName().toStdString() : p;
        });

        // Audio clips reference files by absolute path; a moved or deleted
        // file leaves its clip silent rather than failing the load.
        int missingAudio = 0;

        for (const auto& a : loaded.audioClips())
        {
            const juce::String path (juce::CharPointer_UTF8 (a.path.c_str()));

            // Never touch a network path (see AudioEngine::openAudioClipFile).
            const bool network = path.startsWith ("\\\\") || path.startsWith ("//");

            if (network || ! juce::File::isAbsolutePath (path) || ! juce::File (path).existsAsFile())
                ++missingAudio;
        }

        if (missingAudio > 0)
            warnings.add (juce::String (missingAudio) + " timeline audio clip(s) point at missing files (silent until relinked)");

        composition->timeline() = std::move (loaded);
        composition->timelineChanged();
    }

    if (const auto* kitXml = xml->getChildByName ("kit"))
    {
        // Resolve the kit inside the project's folder only (path-guarded like
        // every other file reference in a project).
        const auto base = file.getParentDirectory();
        const auto kitFile = base.getChildFile (kitXml->getStringAttribute ("file").substring (0, 1024));
        juce::String kitError;
        int loaded = 0;

        if (! cs::isContainedPath (base, kitFile) || ! kitFile.existsAsFile())
            warnings.add ("drum kit missing");
        else if (! drums->loadKitFrom (kitFile, kitError, loaded))
            warnings.add ("drum kit not loaded (" + kitError + ")");
    }

    // A v1 project carries no <song> and no <kit>: it saved the mixer and the
    // plugins only. Both are reset to their defaults rather than left as they
    // were, so what is on screen is this project and not the previous one with
    // its mixer quietly replaced. The caller has already confirmed that
    // discarding the open song is what they asked for.
    if (xml->getChildByName ("song") == nullptr)
    {
        composition->resetSong();
        warnings.add ("this project has no saved song (v1); the song was reset to the default");
    }

    if (xml->getChildByName ("kit") == nullptr)
    {
        drums->resetKit();
        warnings.add ("this project has no saved drum kit (v1); the kit was reset to the default");
    }

    if (! warnings.isEmpty())
        error = warnings.joinIntoString ("; ");

    return true;
}

void ProjectIoController::saveProject()
{
    saveProjectThen (nullptr);
}

void ProjectIoController::saveProjectThen (std::function<void (bool)> after)
{
    // A bounce owns the engine's render lock for its whole length; capturing
    // plugin state now would block the UI until the export finished.
    if (busy.load())
    {
        callbacks.notify (false, "Wait for the export to finish before saving.");

        if (after) after (false);
        return;
    }

    auto start = lastProjectFile.existsAsFile()
                     ? lastProjectFile
                     : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                           .getChildFile ("ChordStudio.cstudio");

    chooser = std::make_unique<juce::FileChooser> ("Save Chord Studio project", start, "*.cstudio");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner, after] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                              {
                                  if (after) after (false);
                                  return;
                              }

                              if (file.getFileExtension().isEmpty())
                                  file = file.withFileExtension ("cstudio");

                              juce::String error;
                              const bool ok = writeProjectTo (file, error);

                              if (ok)
                              {
                                  lastProjectFile = file;
                                  dirty = false;
                                  syncRecordingsFolder();

                                  if (auto* props = appProperties->getUserSettings())
                                  {
                                      props->setValue ("lastProject", file.getFullPathName());
                                      props->saveIfNeeded();
                                  }

                                  callbacks.notify (true, "Saved " + file.getFileName());
                                  callbacks.pushState();
                              }
                              else
                              {
                                  callbacks.notify (false, error);
                              }

                              if (after) after (ok);
                          });
}

void ProjectIoController::loadProject()
{
    if (busy.load())
    {
        callbacks.notify (false, "Wait for the export to finish before opening a project.");
        return;
    }

    auto start = lastProjectFile.existsAsFile()
                     ? lastProjectFile
                     : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);

    chooser = std::make_unique<juce::FileChooser> ("Open Chord Studio project", start, "*.cstudio");

    // Opening a project replaces the song, the kit and the mixer. If the open
    // project has unsaved changes those are about to be lost, so ask first --
    // a silent discard is worse than an extra click. This is also what makes
    // the v1 reset in readProjectFrom safe: it can throw away the open song
    // because the user has agreed to throw it away. Same dialog, same three
    // answers as the quit prompt.
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File() || ! file.existsAsFile())
                                  return;

                              loadChosenProject (file);
                          });
}

void ProjectIoController::loadChosenProject (const juce::File& file)
{
    if (! dirty)
    {
        loadProjectFileNow (file);
        return;
    }

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::QuestionIcon)
                       .withTitle ("Save changes?")
                       .withMessage ("This project has unsaved changes. Save them before opening another?")
                       .withButton ("Save")
                       .withButton ("Don't Save")
                       .withButton ("Cancel");

    if (auto* ownerComponent = owner.getComponent())
        options = options.withAssociatedComponent (ownerComponent);

    // Not a Component, so no SafePointer to itself: guard on the owner, which
    // outlives this controller (see `owner` in the header).
    juce::AlertWindow::showAsync (options, [this, ownerCopy = owner, file] (int result)
    {
        if (ownerCopy.getComponent() == nullptr)
            return;

        if (result == 1)             // Save, then open
            saveProjectThen ([this, ownerCopy, file] (bool saved)
            {
                if (saved && ownerCopy.getComponent() != nullptr)
                    loadProjectFileNow (file);
            });
        else if (result == 2)        // Don't Save
            loadProjectFileNow (file);
        // 0: Cancel, or the dialog went away
    });
}

void ProjectIoController::loadProjectFileNow (const juce::File& file)
{
    juce::String error;

    if (! readProjectFrom (file, error))
    {
        callbacks.notify (false, error);
        return;
    }

    lastProjectFile = file;
    dirty = false;
    syncRecordingsFolder();
    callbacks.pushTracks();
    callbacks.pushState();
    callbacks.notify (true, error.isEmpty() ? "Loaded " + file.getFileName()
                                            : "Loaded " + file.getFileName() + " -- " + error);
}

namespace
{
    juce::File& sessionDataOverride()
    {
        static juce::File dir;
        return dir;
    }

    juce::File sessionDataDir()
    {
        if (sessionDataOverride() != juce::File())
            return sessionDataOverride();

        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Chord Studio");
    }
}

void ProjectIoController::setSessionDataDirectoryForTesting (const juce::File& directory)
{
    sessionDataOverride() = directory;
}

juce::File ProjectIoController::autosaveFile()
{
    return sessionDataDir().getChildFile ("autosave").getChildFile ("Autosave.cstudio");
}

juce::File ProjectIoController::sessionLockFile()
{
    return sessionDataDir().getChildFile ("session.lock");
}

bool ProjectIoController::autosaveIfDirty()
{
    if (! dirty || busy.load())
        return true;

    // Never autosave over playback: createProjectState holds renderLock while
    // every hosted plugin serialises, and the audio callback outputs silence
    // for that whole time. Wait for a pause instead.
    if (engine != nullptr && engine->msSinceAudibleOutput() < 3000)
        return false;

    auto file = autosaveFile();
    file.getParentDirectory().createDirectory();
    juce::String error;

    if (writeProjectTo (file, error))
        autosavedSinceDirty = true;

    return true;
}

bool ProjectIoController::recoveryAvailable() const
{
    return recoverable;
}

void ProjectIoController::beginSession()
{
    const auto lock = sessionLockFile();

    // A lock left behind means the last session did not shut down cleanly.
    recoverable = lock.existsAsFile() && autosaveFile().existsAsFile();
    lock.getParentDirectory().createDirectory();
    lock.replaceWithText (juce::String (juce::Time::currentTimeMillis()));
}

void ProjectIoController::endSession()
{
    sessionLockFile().deleteFile();
}

void ProjectIoController::restoreAutosave()
{
    recoverable = false;
    juce::String error;

    if (! autosaveFile().existsAsFile())
    {
        callbacks.notify (false, "No autosaved session found.");
        return;
    }

    if (readProjectFrom (autosaveFile(), error))
    {
        dirty = true;   // recovered work has not been saved anywhere yet
        callbacks.pushTracks();
        callbacks.pushState();
        callbacks.notify (true, error.isEmpty() ? "Recovered the autosaved session"
                                                : "Recovered the autosaved session -- " + error);
    }
    else
    {
        callbacks.notify (false, "Could not recover: " + error);
    }
}

void ProjectIoController::dismissRecovery()
{
    recoverable = false;
    callbacks.pushState();
}

void ProjectIoController::exportMidiFile()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("ChordStudio.mid");
    chooser = std::make_unique<juce::FileChooser> ("Export MIDI", start, "*.mid");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("mid"))
                                  file = file.withFileExtension ("mid");

                              const bool ok = exportMidiTo (file);

                              callbacks.notify (ok, ok ? "MIDI exported: " + file.getFileName()
                                                       : juce::String ("MIDI export failed."));
                          });
}

bool ProjectIoController::exportMidiTo (const juce::File& file)
{
    composition->rebuildSequence();
    return cs::writeMidiFile (composition->sequence(), file.getFullPathName().toStdString());
}

ProjectIoController::ExportResult ProjectIoController::renderWavTo (const juce::File& file,
                                                                    const cs::Sequence& seq)
{
    const bool ok = engine->renderSequenceToWav (seq, file);
    return { ok, ok ? "WAV rendered: " + file.getFileName() : juce::String ("WAV render failed.") };
}

void ProjectIoController::renderWavFile()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("ChordStudio.wav");
    chooser = std::make_unique<juce::FileChooser> ("Render WAV", start, "*.wav");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("wav"))
                                  file = file.withFileExtension ("wav");

                              composition->rebuildSequence();
                              const auto seq = composition->sequence();

                              runExportJob ("Rendering " + file.getFileName() + "...",
                                            [this, file, seq]() -> ExportResult
                              {
                                  return renderWavTo (file, seq);
                              });
                          });
}

void ProjectIoController::measureMixLufs (std::function<void (bool, double, const juce::String&)> done)
{
    composition->rebuildSequence();
    const auto seq = composition->sequence();

    const bool started = runExportJob ("Measuring the mix...", [this, seq, done]() -> ExportResult
    {
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("chordstudio_automix_measure.wav");
        file.deleteFile();

        cs::AudioEngine::RenderOptions options;   // no export normalization
        const auto result = engine->renderSequenceToWavMeasured (seq, file, options);
        file.deleteFile();

        if (done)
            done (result.ok, result.measuredLufs, result.ok ? juce::String ("measured")
                                                           : juce::String ("render failed"));

        return { result.ok, result.ok ? juce::String ("measured") : juce::String ("render failed") };
    });

    // A job refused because another export is running must still answer,
    // or the UI waits for automixMeasured forever.
    if (! started && done)
        done (false, 0.0, "another export is already running");
}

void ProjectIoController::captureAutomixStems (double maxSeconds, double targetRate,
                                               AutomixCaptureCallbacks captureCallbacks)
{
    const auto fail = [&captureCallbacks] (const juce::String& why)
    {
        AutomixCapture c;
        c.message = why;

        if (captureCallbacks.done)
            captureCallbacks.done (std::move (c));
    };

    composition->rebuildSequence();
    const auto seq = composition->sequence();

    // Everything the worker needs is read here, on the message thread.
    AutomixCapture meta;
    meta.bpm = seq.tempo;
    meta.hostSampleRate = engine->sampleRate() > 0.0 ? engine->sampleRate() : 44100.0;
    meta.masterGain = 1.0;                              // stems skip the master
    meta.userMasterGain = engine->masterGain.load();

    const int beatsPerBar = seq.beatsPerBar > 0 ? seq.beatsPerBar : 4;
    const double secondsPerBeat = 60.0 / juce::jmax (20.0, (double) seq.tempo);
    // The whole song is analysed (capped at 10 minutes of render).
    const double songBeats = juce::jmin ((double) seq.totalBars * beatsPerBar, 600.0 / secondsPerBeat);
    meta.songSeconds = songBeats * secondsPerBeat;

    std::vector<AutomixStem> planned;

    // Host tracks that play notes (disabled roles emit none).
    std::array<bool, (size_t) cs::AudioEngine::kNumTracks> hasNotes {};

    for (const auto& e : seq.events)
        if (juce::isPositiveAndBelow (e.track, cs::AudioEngine::kNumTracks))
            hasNotes[(size_t) e.track] = true;

    for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
    {
        if (! hasNotes[(size_t) t])
            continue;

        AutomixStem stem;
        stem.hostTrack = t;
        stem.name = channelDisplayName (t);
        stem.roleHint = cs::automix::automixRoleHintForChannel (t);
        stem.gain = engine->tracks[(size_t) t].gain.load();
        planned.push_back (std::move (stem));
    }

    // The drum machine, one stem per output channel that has a sample on it:
    // that is the level automix can set (DrumChannel volume/pan) and the key a
    // ducker can listen to. Named after its pads, so "Kick" classifies as a kick.
    if (engine->drums().hasPatternContent())
    {
        const auto program = engine->drums().programCopy();
        std::array<juce::StringArray, (size_t) cs::kDrumChannelCount> names;

        for (int pad = 0; pad < cs::kDrumPadCount; ++pad)
        {
            const auto sample = engine->drums().sampleFor (pad, 0);

            if (sample == nullptr)
                continue;

            const int ch = juce::jlimit (0, cs::kDrumChannelCount - 1, program.pads[pad].outputChannel);
            names[(size_t) ch].addIfNotAlreadyThere (sample->name.isNotEmpty() ? sample->name
                                                                                : "Pad " + juce::String (pad + 1));
        }

        for (int ch = 0; ch < cs::kDrumChannelCount; ++ch)
        {
            if (names[(size_t) ch].isEmpty())
                continue;

            AutomixStem stem;
            stem.hostTrack = cs::AudioEngine::drumChannelStem (ch);
            stem.drumChannel = ch;
            auto shown = names[(size_t) ch];
            shown.removeRange (3, shown.size());
            stem.name = shown.joinIntoString (" + ");
            stem.gain = program.channels[ch].volume;
            planned.push_back (std::move (stem));
        }
    }

    if (planned.empty())
    {
        fail ("No audible tracks to automix.");
        return;
    }

    const auto hostRate = meta.hostSampleRate;
    const double budgetSeconds = juce::jlimit (10.0, 180.0, maxSeconds);
    automixCancel = false;

    const bool started = runExportJob ("Automix: listening to " + juce::String ((int) planned.size())
                                           + " stems (playback pauses)...",
        [this, seq, planned, meta, songBeats, targetRate, hostRate, budgetSeconds, captureCallbacks]() mutable -> ExportResult
    {
        AutomixCapture capture = meta;
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto wavScratch = tmp.getChildFile ("chordstudio_automix_stem.wav");
        const int count = (int) planned.size();

        // Every temp file this job creates goes on this list and is deleted
        // on every exit path, including cancel and throw.
        std::vector<juce::File> lanes;
        const juce::ScopeGuard cleanup { [&lanes, wavScratch]
        {
            wavScratch.deleteFile();

            for (auto& f : lanes)
                f.deleteFile();
        } };

        const auto finish = [&] (bool ok, const juce::String& message) -> ExportResult
        {
            capture.ok = ok;
            capture.message = message;

            if (captureCallbacks.done)
                captureCallbacks.done (capture);

            return { ok, message };
        };

        const auto cancelled = [this] { return automixCancel.load(); };

        // Pass 1: render the whole song per stem (no master chain), stream it
        // into a mono 16-bit file at the analysis rate, and note where it is
        // audible in 0.5 s blocks.
        constexpr double kBlockSeconds = 0.5;
        const int blockFrames = juce::jmax (1, (int) std::lround (kBlockSeconds * targetRate));
        const double activeRms = std::pow (10.0, -45.0 / 20.0);
        std::vector<std::vector<bool>> activity;
        std::vector<AutomixStem> kept;
        std::vector<juce::int64> laneFrames;
        std::vector<juce::File> keptLanes;

        for (int i = 0; i < count; ++i)
        {
            if (cancelled())
            {
                capture.cancelled = true;
                return finish (false, "Automix cancelled.");
            }

            auto& stem = planned[(size_t) i];

            if (captureCallbacks.progress)
                captureCallbacks.progress (i, count, stem.name);

            cs::AudioEngine::RenderOptions options;
            options.onlyTrack = stem.hostTrack;
            options.lengthBeats = songBeats;
            options.tailSeconds = 0.0;
            options.applyMaster = false;
            options.cancel = &automixCancel;
            wavScratch.deleteFile();

            if (! engine->renderSequenceToWav (seq, wavScratch, options))
            {
                if (cancelled())
                {
                    capture.cancelled = true;
                    return finish (false, "Automix cancelled.");
                }

                continue;
            }

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (wavScratch.createInputStream().release(), true));

            if (reader == nullptr || reader->lengthInSamples < 1)
                continue;

            const auto laneFile = tmp.getNonexistentChildFile ("chordstudio_automix_lane", ".raw", false);
            lanes.push_back (laneFile);
            std::unique_ptr<juce::FileOutputStream> laneOut (laneFile.createOutputStream());

            if (laneOut == nullptr)
                continue;

            cs::automix::MonoStreamResampler resampler (reader->sampleRate > 0.0 ? reader->sampleRate : hostRate, targetRate);
            constexpr int kChunk = 65536;
            juce::AudioBuffer<float> chunk ((int) reader->numChannels, kChunk);
            std::vector<float> mono;
            std::vector<bool> act;
            double blockSum = 0.0;
            int blockFill = 0;
            juce::int64 frames = 0;
            bool any = false;

            const auto consume = [&] (bool flushBlock)
            {
                for (float v : mono)
                {
                    const float c = juce::jlimit (-1.0f, 1.0f, std::isfinite (v) ? v : 0.0f);
                    laneOut->writeShort ((short) juce::roundToInt (c * 32767.0f));   // little-endian
                    blockSum += (double) c * c;

                    if (++blockFill == blockFrames)
                    {
                        const bool on = std::sqrt (blockSum / blockFill) > activeRms;
                        act.push_back (on);
                        any = any || on;
                        blockSum = 0.0;
                        blockFill = 0;
                    }
                }

                frames += (juce::int64) mono.size();
                mono.clear();

                if (flushBlock && blockFill > 0)
                {
                    const bool on = std::sqrt (blockSum / blockFill) > activeRms;
                    act.push_back (on);
                    any = any || on;
                    blockSum = 0.0;
                    blockFill = 0;
                }
            };

            for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += kChunk)
            {
                const int n = (int) std::min<juce::int64> (kChunk, reader->lengthInSamples - pos);
                reader->read (&chunk, 0, n, pos, true, true);
                resampler.push (chunk, n, mono);
                consume (false);
            }

            resampler.finish (mono);
            consume (true);
            laneOut->flush();
            laneOut.reset();
            reader.reset();

            // A silent stem (a muted or empty track) tells the engine nothing.
            if (! any || frames <= 0)
                continue;

            activity.push_back (std::move (act));
            laneFrames.push_back (frames);
            keptLanes.push_back (laneFile);
            kept.push_back (std::move (stem));
        }

        wavScratch.deleteFile();

        if (kept.empty())
            return finish (false, "No audible stems to automix.");

        // Pass 2: the same representative windows from every stem.
        const int windowBlocks = (int) std::lround (6.0 / kBlockSeconds);
        const int budgetBlocks = (int) std::lround (budgetSeconds / kBlockSeconds);
        size_t totalBlocks = 0;

        for (const auto& a : activity)
            totalBlocks = std::max (totalBlocks, a.size());

        std::vector<std::pair<juce::int64, juce::int64>> spans;   // [startFrame, endFrame) at targetRate

        if ((int) totalBlocks <= budgetBlocks)
        {
            juce::int64 longest = 0;

            for (auto f : laneFrames)
                longest = std::max (longest, f);

            spans.push_back ({ 0, longest });
        }
        else
        {
            for (int start : cs::automix::chooseAnalysisWindows (activity, windowBlocks, budgetBlocks))
                spans.push_back ({ (juce::int64) start * blockFrames, (juce::int64) (start + windowBlocks) * blockFrames });
        }

        const int fade = juce::jmax (1, (int) std::lround (0.01 * targetRate));   // 10 ms at each join
        juce::int64 analysedFrames = 0;

        for (const auto& [from, to] : spans)
            analysedFrames += to - from;

        for (size_t s = 0; s < kept.size(); ++s)
        {
            if (cancelled())
            {
                capture.cancelled = true;
                return finish (false, "Automix cancelled.");
            }

            // One stem's excerpt in memory at a time (budget-sized, not song-sized).
            std::vector<float> joined;
            joined.reserve ((size_t) analysedFrames);
            juce::FileInputStream in (keptLanes[s]);

            for (const auto& [from, to] : spans)
            {
                const juce::int64 len = to - from;
                const juce::int64 have = juce::jlimit<juce::int64> (0, len, laneFrames[s] - from);
                std::vector<juce::int16> raw ((size_t) std::max<juce::int64> (0, have));

                if (have > 0 && in.openedOk() && in.setPosition (from * 2))
                    in.read (raw.data(), (int) (have * 2));

                for (juce::int64 i = 0; i < len; ++i)
                {
                    // Short lanes (a stem that ended early) pad with silence so
                    // every stem shares one timeline.
                    float v = 0.0f;

                    if (i < have)
                        v = (float) (juce::int16) juce::ByteOrder::swapIfBigEndian ((juce::uint16) raw[(size_t) i]) / 32767.0f;

                    if (spans.size() > 1)
                    {
                        if (i < fade) v *= (float) i / (float) fade;
                        else if (len - 1 - i < fade) v *= (float) (len - 1 - i) / (float) fade;
                    }

                    joined.push_back (v);
                }
            }

            keptLanes[s].deleteFile();
            auto stem = std::move (kept[s]);
            stem.pcm = cs::automix::encodeMonoPcm16 (joined.data(), (int) joined.size(), targetRate);

            if (captureCallbacks.stem)
                captureCallbacks.stem (std::move (stem), (int) s, (int) kept.size());
        }

        capture.seconds = (double) analysedFrames / targetRate;
        capture.windows = (int) spans.size();
        capture.stemCount = (int) kept.size();
        return finish (true, "Captured " + juce::String ((int) kept.size()) + " stems ("
                                 + juce::String (capture.seconds, 0) + " s of " + juce::String (capture.songSeconds, 0) + " s)");
    });

    if (! started)
        fail ("another export is already running");
}

void ProjectIoController::exportMp3File()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("ChordStudio.mp3");
    chooser = std::make_unique<juce::FileChooser> ("Export MP3", start, "*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("mp3"))
                                  file = file.withFileExtension ("mp3");

                              const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                   .getChildFile ("chordstudio_bounce.wav");

                              composition->rebuildSequence();
                              const auto seq = composition->sequence();

                              runExportJob ("Exporting " + file.getFileName() + "...",
                                            [this, file, wav, seq]() -> ExportResult
                              {
                                  const bool rendered = engine->renderSequenceToWav (seq, wav);
                                  const bool converted = rendered && engine->convertWavToMp3 (wav, file);
                                  return { converted,
                                           converted ? "MP3 exported: " + file.getFileName()
                                                     : juce::String ("MP3 export failed (ffmpeg not found?).") };
                              });
                          });
}

void ProjectIoController::exportAacFile()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("ChordStudio.m4a");
    chooser = std::make_unique<juce::FileChooser> ("Export AAC", start, "*.m4a");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("m4a"))
                                  file = file.withFileExtension ("m4a");

                              const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                   .getChildFile ("chordstudio_bounce.wav");

                              composition->rebuildSequence();
                              const auto seq = composition->sequence();

                              runExportJob ("Exporting " + file.getFileName() + "...",
                                            [this, file, wav, seq]() -> ExportResult
                              {
                                  const bool rendered = engine->renderSequenceToWav (seq, wav);
                                  const bool converted = rendered && engine->convertWavToAac (wav, file);
                                  return { converted,
                                           converted ? "AAC exported: " + file.getFileName()
                                                     : juce::String ("AAC export failed (ffmpeg not found?).") };
                              });
                          });
}

void ProjectIoController::importMpcProject()
{
    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Import MPC project", start, "*.xpj");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // The size/depth caps and the try/catch cover the
                              // whole import: parsing a hostile .xpj used to run
                              // outside the only guard and could throw bad_alloc
                              // (or overflow the stack) into the message loop.
                              int imported = 0;
                              juce::StringArray sampleFolders;
                              juce::String importError;

                              try
                              {
                                  constexpr juce::int64 kMaxXpjBytes = 64 * 1024 * 1024;

                                  juce::String parseError;
                                  auto doc = cs::safe::parseXmlFile (file, kMaxXpjBytes,
                                                                     cs::safe::kMaxXmlDepth,
                                                                     parseError);

                                  if (doc == nullptr)
                                  {
                                      callbacks.notify (false, "Not a valid .xpj file");
                                      return;
                                  }

                                  auto* fileList = doc->getChildByName ("FileList");

                                  if (fileList == nullptr)
                                  {
                                      callbacks.notify (false, "Project has no <FileList>");
                                      return;
                                  }

                                  const auto parent = file.getParentDirectory();
                                  juce::StringArray programFiles;

                                  for (auto* entry : fileList->getChildIterator())
                                  {
                                      if (entry == nullptr || ! entry->hasTagName ("File"))
                                          continue;

                                      const auto relative = entry->getAllSubText().trim();

                                      if (relative.isEmpty())
                                          continue;

                                      // Host-independent safety first: an
                                      // absolute, UNC or "../.." entry is
                                      // rejected in either platform's syntax, so
                                      // the check cannot be bypassed by reading
                                      // a Windows path on Linux (where
                                      // File::isAbsolutePath says false). Then
                                      // resolve and keep containment as
                                      // belt-and-braces: an entry must not read
                                      // files outside the project or register
                                      // foreign folders with the sample library
                                      // (which would then be scanned
                                      // recursively, and UNC entries would leak
                                      // SMB credentials).
                                      if (! cs::isSafeRelativePath (relative))
                                          continue;

                                      const auto resolvedFile =
                                          parent.getChildFile (relative.replaceCharacter ('\\', '/'));

                                      // Containment is symlink-aware: a link
                                      // inside the project folder must not
                                      // resolve to a file elsewhere.
                                      if (! cs::isContainedPath (parent, resolvedFile))
                                          continue;

                                      if (resolvedFile.hasFileExtension ("xpm"))
                                          programFiles.add (resolvedFile.getFullPathName());
                                      else if (resolvedFile.hasFileExtension ("wav")
                                               || resolvedFile.hasFileExtension ("aif")
                                               || resolvedFile.hasFileExtension ("aiff"))
                                      {
                                          const auto folder = resolvedFile.getParentDirectory().getFullPathName();
                                          sampleFolders.addIfNotAlreadyThere (folder);
                                          progression->samples().addFolder (juce::File (folder));
                                      }
                                  }

                                  for (const auto& programPath : programFiles)
                                  {
                                      auto programDoc = cs::safe::parseXmlFile (juce::File (programPath),
                                                                                kMaxXpjBytes,
                                                                                cs::safe::kMaxXmlDepth,
                                                                                parseError);
                                      auto* prog = programDoc != nullptr
                                                       ? programDoc->getChildByName ("Program")
                                                       : nullptr;

                                      if (prog == nullptr || prog->getStringAttribute ("type") != "Drum")
                                          continue;

                                      cs::DrumProgramSettings program;
                                      juce::String error;

                                      if (cs::importXpm (juce::File (programPath), program, error))
                                      {
                                          engine->drums().setProgram (program);
                                          ++imported;
                                          break;
                                      }
                                  }

                                  drums->resolveKitSamples();
                              }
                              catch (const std::exception& e)
                              {
                                  importError = e.what();
                              }
                              catch (...)
                              {
                                  importError = "unknown error";
                              }

                              if (importError.isNotEmpty())
                              {
                                  callbacks.notify (false, "MPC import failed: " + importError);
                                  return;
                              }

                              callbacks.notify (imported > 0,
                                                imported > 0
                                                    ? "Imported MPC project: " + juce::String (imported)
                                                          + " program(s), " + juce::String (sampleFolders.size())
                                                          + " sample folder(s)"
                                                    : juce::String ("No importable drum program found in the project"));
                              drums->push();
                              callbacks.pushState();
                          });
}

void ProjectIoController::exportStems()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the stem set", start);

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto chosen = fc.getResult();

                              if (chosen == juce::File() || ! chosen.isDirectory())
                                  return;

                              composition->rebuildSequence();

                              const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
                              const auto folder = chosen.getChildFile ("Chord Studio Stems " + stamp);

                              if (! folder.createDirectory())
                              {
                                  callbacks.notify (false, "Could not create " + folder.getFullPathName());
                                  return;
                              }

                              StemJob job;
                              juce::String error;

                              if (! planStems (folder, job, error))
                              {
                                  callbacks.notify (false, error);
                                  return;
                              }

                              runExportJob ("Rendering " + juce::String ((int) job.plan.size()) + " stems...",
                                            [this, job]() -> ExportResult { return renderStems (job); });
                          });
}

bool ProjectIoController::planStems (const juce::File& folder, StemJob& job, juce::String& error)
{
    // Everything the bounce needs is read here, on the message thread, and
    // copied into the job. The worker never touches live UI or settings state.
    composition->rebuildSequence();

    const auto seq = composition->sequence();
    const auto* scale = cs::findScale (composition->settings().scale);
    const auto keyLine = juce::String (cs::pitchClassName (composition->settings().keyPc))
                         + " " + juce::String (scale != nullptr ? scale->name
                                                                : composition->settings().scale);
    const auto sampleRateHz = engine->sampleRate();

    // Disabled roles emit no notes, so they are skipped.
    std::array<bool, (size_t) cs::AudioEngine::kNumTracks> hasNotes {};

    for (const auto& e : seq.events)
        if (juce::isPositiveAndBelow (e.track, cs::AudioEngine::kNumTracks))
            hasNotes[(size_t) e.track] = true;

    std::vector<std::pair<int, juce::String>> plan;

    for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
        if (hasNotes[(size_t) t])
            plan.emplace_back (t, juce::String (t + 1).paddedLeft ('0', 2)
                                      + " " + channelDisplayName (t));

    // The drum machine gets its own stem when it has a pattern.
    if (engine->drums().hasPatternContent())
        plan.emplace_back (cs::AudioEngine::kDrumStem, juce::String ("Drums"));

    if (plan.empty())
    {
        error = "No audible tracks to export.";
        return false;
    }

    job.folder = folder;
    job.seq = seq;
    job.plan = plan;
    job.keyLine = keyLine;
    job.sampleRateHz = sampleRateHz;
    return true;
}

ProjectIoController::ExportResult ProjectIoController::renderStems (const StemJob& job)
{
    const auto& folder = job.folder;
    const auto& seq = job.seq;
    const auto& plan = job.plan;
    const auto& keyLine = job.keyLine;
    const auto sampleRateHz = job.sampleRateHz;

    int rendered = 0;
    juce::StringArray renderedNames;

    for (const auto& entry : plan)
    {
        cs::AudioEngine::RenderOptions stemOptions;
        stemOptions.onlyTrack = entry.first;

        if (engine->renderSequenceToWav (seq,
                                         folder.getChildFile (entry.second + ".wav"),
                                         stemOptions))
        {
            ++rendered;
            renderedNames.add (entry.second);
        }
    }

    if (rendered == 0)
        return { false, "No stems could be rendered." };

    const bool midiOk = cs::writeMidiFile (
        seq, folder.getChildFile ("Chord Studio Stems.mid")
                 .getFullPathName().toStdString());

    juce::StringArray lines;
    lines.add ("Chord Studio stem set");
    lines.add ("Rendered " + juce::Time::getCurrentTime().toString (true, true));
    lines.add ({});
    lines.add ("Tempo:       " + juce::String (seq.tempo, 2) + " BPM");
    lines.add ("Time sig:    " + juce::String (seq.beatsPerBar) + "/4");
    lines.add ("Bars:        " + juce::String (seq.totalBars));
    lines.add ("Key:         " + keyLine);
    lines.add ("Format:      24-bit PCM WAV, "
               + juce::String (sampleRateHz, 0) + " Hz, stereo");
    lines.add ({});
    lines.add ("Each stem is rendered post-fader, keeps its sidechain ducking, and");
    lines.add ("has the master chain applied. With a linear master the stems sum to the");
    lines.add ("full-mix export; a nonlinear master insert (a limiter) acts once per");
    lines.add ("stem, so then they do not. The .mid file matches the rendered");
    lines.add ("performance (swing and humanization included).");
    lines.add ({});
    lines.add ("Stems:");

    for (const auto& n : renderedNames)
        lines.add ("  " + n + ".wav");

    folder.getChildFile ("README.txt")
        .replaceWithText (lines.joinIntoString ("\r\n"));

    return { true, "Exported " + juce::String (rendered) + " stems"
                       + (midiOk ? " + MIDI" : "")
                       + " to " + folder.getFullPathName() };
}

void ProjectIoController::exportSamples (const juce::var& options)
{
    int sectionIndex = -1;
    int oneShotTrack = callbacks.currentTrack();
    auto normalizeMode = cs::AudioEngine::NormalizeMode::Peak;
    double targetLufs = -14.0;
    double oneShotBeats = 2.0;

    if (auto* obj = options.getDynamicObject())
    {
        if (obj->hasProperty ("sectionIndex"))
            sectionIndex = (int) obj->getProperty ("sectionIndex");

        if (obj->hasProperty ("oneShotTrack"))
            oneShotTrack = (int) obj->getProperty ("oneShotTrack");

        if (obj->hasProperty ("normalize"))
        {
            const auto mode = obj->getProperty ("normalize").toString();

            if (mode == "off")        normalizeMode = cs::AudioEngine::NormalizeMode::Off;
            else if (mode == "lufs")  normalizeMode = cs::AudioEngine::NormalizeMode::Lufs;
            else                      normalizeMode = cs::AudioEngine::NormalizeMode::Peak;
        }

        if (obj->hasProperty ("targetLufs"))
            targetLufs = (double) obj->getProperty ("targetLufs");

        if (obj->hasProperty ("oneShotBeats"))
            oneShotBeats = (double) obj->getProperty ("oneShotBeats");
    }

    oneShotTrack = juce::jlimit (0, cs::AudioEngine::kNumTracks - 1, oneShotTrack);
    targetLufs = juce::jlimit (-30.0, 0.0, targetLufs);
    oneShotBeats = juce::jlimit (0.25, 8.0, oneShotBeats);

    const auto nameForMode = [normalizeMode]
    {
        switch (normalizeMode)
        {
            case cs::AudioEngine::NormalizeMode::Lufs: return juce::String ("lufs");
            case cs::AudioEngine::NormalizeMode::Peak: return juce::String ("peak");
            case cs::AudioEngine::NormalizeMode::Off:
            default:                                   return juce::String ("off");
        }
    };

    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the sample kit", start);

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this, ownerCopy = owner, sectionIndex, oneShotTrack, normalizeMode, targetLufs, oneShotBeats, nameForMode]
                          (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto chosen = fc.getResult();

                              if (chosen == juce::File() || ! chosen.isDirectory())
                                  return;

                              composition->rebuildSequence();

                              // Scope: the whole progression, or one section's bars.
                              const bool hasScope = juce::isPositiveAndBelow (sectionIndex,
                                                                              (int) composition->composition().sections.size());
                              cs::Sequence scoped = composition->sequence();
                              int scopeStartBar = 1;
                              int scopeBars = composition->sequence().totalBars;

                              if (hasScope)
                              {
                                  scopeStartBar = 1;

                                  for (int i = 0; i < sectionIndex; ++i)
                                      scopeStartBar += composition->composition().sections[(size_t) i].def.lengthBars;

                                  scopeBars = composition->composition().sections[(size_t) sectionIndex].def.lengthBars;

                                  scoped.events.clear();

                                  for (const auto& e : composition->sequence().events)
                                      if (e.bar >= scopeStartBar && e.bar < scopeStartBar + scopeBars)
                                      {
                                          auto c = e;
                                          c.bar -= (scopeStartBar - 1);
                                          scoped.events.push_back (c);
                                      }

                                  scoped.totalBars = scopeBars;
                              }

                              const auto scopeName = hasScope
                                                         ? juce::String (composition->composition().sections[(size_t) sectionIndex].def.name)
                                                         : juce::String ("Full progression");

                              const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
                              const auto folder = chosen.getChildFile ("Chord Studio Kit " + stamp);
                              const auto loopsDir = folder.getChildFile ("Loops");
                              const auto shotsDir = folder.getChildFile ("OneShots");

                              if (! loopsDir.createDirectory() || ! shotsDir.createDirectory())
                              {
                                  callbacks.notify (false, "Could not create kit folders.");
                                  return;
                              }

                              // Snapshot everything the bounce needs while we
                              // are still on the message thread. In particular
                              // the chords are copied by value: the previous
                              // code held pointers into `composition`, which a
                              // regenerate() during the export would invalidate.
                              std::array<bool, (size_t) cs::AudioEngine::kNumTracks> hasNotes {};

                              for (const auto& e : scoped.events)
                                  if (juce::isPositiveAndBelow (e.track, cs::AudioEngine::kNumTracks))
                                      hasNotes[(size_t) e.track] = true;

                              std::vector<std::pair<int, juce::String>> loopPlan;

                              for (int t = 0; t < cs::AudioEngine::kNumTracks; ++t)
                                  if (hasNotes[(size_t) t])
                                      loopPlan.emplace_back (t, juce::String (t + 1).paddedLeft ('0', 2)
                                                                    + " " + channelDisplayName (t));

                              std::vector<cs::GeneratedChord> shotChords;

                              if (hasScope)
                                  shotChords = composition->composition().sections[(size_t) sectionIndex].chords;
                              else
                                  shotChords = composition->composition().flat;

                              if ((int) shotChords.size() > 16)
                                  shotChords.resize (16);

                              const auto* scale = cs::findScale (composition->settings().scale);
                              const auto scaleName = juce::String (scale != nullptr ? scale->name : composition->settings().scale);
                              const auto keyName = juce::String (cs::pitchClassName (composition->settings().keyPc));
                              const auto oneShotTrackName = channelDisplayName (oneShotTrack);
                              const double tempo = composition->settings().tempo;

                              runExportJob ("Rendering sample kit (" + scopeName + ")...",
                                            [this, folder, loopsDir, shotsDir, chosen, scoped, scopeName,
                                             loopPlan, shotChords, scaleName, keyName, oneShotTrackName,
                                             tempo, oneShotTrack, normalizeMode, targetLufs, oneShotBeats,
                                             nameForMode]() -> ExportResult
                              {
                                  // Bar-exact loops: no tail, so they tile cleanly.
                                  int loopCount = 0;

                                  for (const auto& entry : loopPlan)
                                      if (engine->renderSequenceToWav (scoped,
                                                                       loopsDir.getChildFile (entry.second + ".wav"),
                                                                       { entry.first, 0.0, normalizeMode, targetLufs }))
                                          ++loopCount;

                                  if (engine->renderSequenceToWav (scoped, loopsDir.getChildFile ("Full Mix.wav"),
                                                                   { -1, 0.0, normalizeMode, targetLufs }))
                                      ++loopCount;

                                  // Chord one-shots played on the chosen track's instrument.
                                  int shotCount = 0;
                                  juce::Array<juce::var> shots;

                                  for (int i = 0; i < (int) shotChords.size(); ++i)
                                  {
                                      const auto& gc = shotChords[(size_t) i];

                                      cs::Sequence oneShot;
                                      oneShot.tempo = tempo;
                                      oneShot.beatsPerBar = 4;
                                      oneShot.totalBars = 1;
                                      oneShot.trackNames.clear();
                                      oneShot.trackNames.push_back (oneShotTrackName.toStdString());

                                      for (int n : gc.voicing.notes)
                                      {
                                          cs::NoteEvent e;
                                          e.track = oneShotTrack;
                                          e.bar = 1;
                                          e.beat = 1.0;
                                          e.midi = n;
                                          e.velocity = 105;
                                          e.durationBeats = oneShotBeats;
                                          oneShot.events.push_back (e);
                                      }

                                      if (oneShot.events.empty())
                                          continue;

                                      const auto rootName = juce::String (cs::pitchClassName (gc.chord.rootPc));
                                      const auto symbol = juce::File::createLegalFileName (juce::String (gc.chord.symbol()));
                                      const auto name = juce::String (i + 1).paddedLeft ('0', 2) + " "
                                                        + symbol + " " + rootName;

                                      if (! engine->renderSequenceToWav (oneShot, shotsDir.getChildFile (name + ".wav"),
                                                                         { oneShotTrack, 1.2, normalizeMode,
                                                                           targetLufs, oneShotBeats }))
                                          continue;

                                      ++shotCount;

                                      auto* s = new juce::DynamicObject();
                                      s->setProperty ("index", i);
                                      s->setProperty ("symbol", juce::String (gc.chord.symbol()));
                                      s->setProperty ("roman", juce::String (gc.roman));
                                      s->setProperty ("rootPc", gc.chord.rootPc);
                                      s->setProperty ("rootName", rootName);
                                      s->setProperty ("bassMidi", gc.bass.midi);
                                      s->setProperty ("file", "OneShots/" + name + ".wav");
                                      shots.add (juce::var (s));
                                  }

                                  auto* manifest = new juce::DynamicObject();
                                  manifest->setProperty ("app", "Chord Studio");
                                  manifest->setProperty ("generated", juce::Time::getCurrentTime().toString (true, true));
                                  manifest->setProperty ("scope", scopeName);
                                  manifest->setProperty ("tempo", tempo);
                                  manifest->setProperty ("beatsPerBar", scoped.beatsPerBar);
                                  manifest->setProperty ("bars", scoped.totalBars);
                                  manifest->setProperty ("key", keyName);
                                  manifest->setProperty ("scale", scaleName);
                                  manifest->setProperty ("normalize", nameForMode());
                                  manifest->setProperty ("targetLufs", normalizeMode == cs::AudioEngine::NormalizeMode::Lufs
                                                                           ? targetLufs : 0.0);
                                  manifest->setProperty ("oneShotBeats", oneShotBeats);
                                  manifest->setProperty ("oneShotTrack", oneShotTrackName);
                                  manifest->setProperty ("oneShots", shots);
                                  folder.getChildFile ("manifest.json")
                                      .replaceWithText (juce::JSON::toString (juce::var (manifest), true));

                                  // Zip the kit for handing to a sampler or a collaborator.
                                  const auto zip = chosen.getChildFile (folder.getFileName() + ".zip");
                                  zip.deleteFile();

                                  juce::ZipFile::Builder builder;

                                  for (const auto& f : folder.findChildFiles (juce::File::findFiles, true))
                                      builder.addFile (f, 6, f.getRelativePathFrom (folder));

                                  bool zipped = false;

                                  if (auto out = std::unique_ptr<juce::FileOutputStream> (zip.createOutputStream()))
                                      zipped = builder.writeToStream (*out, nullptr);

                                  return { true, "Sample kit (" + scopeName + "): " + juce::String (loopCount)
                                                     + " loops, " + juce::String (shotCount) + " one-shots"
                                                     + (zipped ? " + zip" : "")
                                                     + " in " + folder.getFullPathName() };
                              });
                          });
}
