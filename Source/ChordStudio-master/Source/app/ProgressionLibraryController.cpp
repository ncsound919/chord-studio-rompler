// ProgressionLibraryController: sample library, progression interchange and
// pad-perform settings, extracted from MainComponent. Async dialog completions
// keep the exact behaviour of the originals, guarded on owner liveness.
#include "app/ProgressionLibraryController.h"

#include "audio/SampleEdit.h"
#include "chords/Scale.h"
#include "music/MidiChordImport.h"
#include "music/PadPerformIo.h"
#include "music/ProgressionFactory.h"
#include "music/ProgressionIo.h"
#include "util/SafeParse.h"

ProgressionLibraryController::ProgressionLibraryController (juce::Component* ownerComponent,
                                                            cs::AudioEngine* engineToUse,
                                                            Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      callbacks (std::move (callbacksToUse))
{
    jassert (engine != nullptr);

    sampleLibrary.load();
}

void ProgressionLibraryController::seedGeneratedProgressions()
{
    if (! progressions.empty())
        return;

    progressions = cs::generateStarterProgressions();
    starterPresetCount = (int) progressions.size();
    currentProgression = 0;
    callbacks.pushState();
}

juce::var ProgressionLibraryController::generateRandomProgression (const juce::var& params)
{
    cs::RandomProgressionParams p;

    if (auto* o = params.getDynamicObject())
    {
        if (o->hasProperty ("keyPc"))
            p.keyPc = juce::jlimit (-1, 11, (int) o->getProperty ("keyPc"));

        if (o->hasProperty ("scale"))
            p.scale = o->getProperty ("scale").toString().toStdString();

        if (o->hasProperty ("styleId"))
            p.styleId = o->getProperty ("styleId").toString().toStdString();

        if (o->hasProperty ("writerId"))
            p.writerId = o->getProperty ("writerId").toString().toStdString();

        if (o->hasProperty ("complexity"))
            p.complexity = juce::jlimit (0, 3, (int) o->getProperty ("complexity"));

        if (o->hasProperty ("seed"))
            p.seed = (unsigned) (juce::int64) o->getProperty ("seed");
    }

    const auto prog = cs::generateRandomProgression (p);

    if (prog.chords.empty())
    {
        callbacks.notify (false, "Random generation produced no chords");
        return progressionsState();
    }

    progressions.push_back (prog);
    currentProgression = (int) progressions.size() - 1;
    callbacks.notify (true, "Generated " + juce::String (prog.name));
    callbacks.pushState();
    return progressionsState();
}

void ProgressionLibraryController::addSampleFolder()
{
    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Add a sample folder", start);

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto folder = fc.getResult();

                              if (folder == juce::File())
                                  return;

                              sampleLibrary.addFolder (folder);
                              callbacks.notify (true, "Added sample folder: " + folder.getFileName());
                              callbacks.pushState();
                          });
}

void ProgressionLibraryController::removeSampleFolder (int index)
{
    sampleLibrary.removeFolder (index);
    callbacks.pushState();
}

void ProgressionLibraryController::loadLibrarySample (int pad, const juce::String& path, int layer)
{
    juce::String error;
    const int li = juce::jlimit (0, cs::kDrumLayerCount - 1, layer);

    engine->drums().beginUndoGroup();
    const bool ok = engine->drums().loadSample (pad, li, juce::File (path), error);
    if (ok) engine->drums().resetLayerRegion (pad, li);
    engine->drums().endUndoGroup();

    if (! ok)
    {
        callbacks.notify (false, "Load failed: " + error);
        return;
    }

    callbacks.notify (true, "Pad " + juce::String (pad + 1) + " layer " + juce::String (li + 1)
                                + ": " + juce::File (path).getFileName());
    callbacks.pushDrums();
    callbacks.pushState();
}

juce::var ProgressionLibraryController::libraryState() const
{
    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> folders;
    juce::Array<juce::var> files;
    int count = 0;

    for (int f = 0; f < sampleLibrary.numFolders(); ++f)
    {
        folders.add (sampleLibrary.folderPath (f));

        for (const auto& file : sampleLibrary.listAudioFiles (f))
        {
            if (count++ >= 500)
                break;

            auto* fo = new juce::DynamicObject();
            fo->setProperty ("folder", f);
            fo->setProperty ("name", file.getFileName());
            fo->setProperty ("path", file.getFullPathName());
            files.add (juce::var (fo));
        }
    }

    o->setProperty ("folders", folders);
    o->setProperty ("files", files);
    return juce::var (o);
}

void ProgressionLibraryController::importProgression()
{
    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Import MPC progression", start, "*.progression");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              // .progression is untrusted input: cap the bytes
                              // and reject over-deep JSON before the recursive
                              // parser (whose stack overflow is not catchable).
                              constexpr juce::int64 kMaxProgressionBytes = 16 * 1024 * 1024;

                              if (file.getSize() > kMaxProgressionBytes)
                              {
                                  callbacks.notify (false, "Progression file too large");
                                  return;
                              }

                              const auto text = file.loadFileAsString();

                              if (cs::safe::jsonDepthExceeds (text, cs::safe::kMaxJsonDepth))
                              {
                                  callbacks.notify (false, "Not a valid .progression file");
                                  return;
                              }

                              auto parsed = juce::JSON::parse (text);
                              cs::Progression p;
                              juce::String parseError;

                              if (! cs::parseProgression (parsed, p, parseError))
                              {
                                  callbacks.notify (false, parseError);
                                  return;
                              }

                              progressions.push_back (p);
                              currentProgression = (int) progressions.size() - 1;
                              callbacks.notify (true, "Imported progression: " + juce::String (p.name));
                              callbacks.pushState();
                          });
}

void ProgressionLibraryController::importProgressionFromMidi()
{
    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Import MIDI and detect chords", start,
                                                   "*.mid;*.midi");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              cs::Progression p;
                              juce::String parseError;

                              try
                              {
                                  if (! cs::importProgressionFromMidi (file, p, parseError))
                                  {
                                      callbacks.notify (false, parseError);
                                      return;
                                  }
                              }
                              catch (const std::exception& e)
                              {
                                  callbacks.notify (false, "Chord detection failed: "
                                                               + juce::String (e.what()));
                                  return;
                              }
                              catch (...)
                              {
                                  callbacks.notify (false, "Chord detection failed");
                                  return;
                              }

                              progressions.push_back (p);
                              currentProgression = (int) progressions.size() - 1;
                              callbacks.notify (true, "Detected " + juce::String ((int) p.chords.size())
                                                         + " chords in " + file.getFileName()
                                                         + " (" + juce::String (p.rootNote) + " "
                                                         + juce::String (p.scale) + ")");
                              callbacks.pushState();
                          });
}

void ProgressionLibraryController::exportProgression()
{
    if (progressions.empty())
    {
        callbacks.notify (false, "No progression to export");
        return;
    }

    auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                     .getChildFile ("Progression.progression");

    chooser = std::make_unique<juce::FileChooser> ("Export progression", start, "*.progression");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, ownerCopy = owner] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("progression"))
                                  file = file.withFileExtension ("progression");

                              const auto& p = progressions[(size_t) juce::jlimit (0, (int) progressions.size() - 1,
                                                                                  currentProgression)];

                              auto* prog = new juce::DynamicObject();
                              prog->setProperty ("name", juce::String (p.name));
                              prog->setProperty ("rootNote", juce::String (p.rootNote));
                              prog->setProperty ("scale", juce::String (p.scale));
                              prog->setProperty ("recordingOctave", p.recordingOctave);

                              // Critic score (0..100) when this progression was
                              // engine-scored. External consumers (Recourse's
                              // chordStudioSource) read this as a training target.
                              // Omitted when -1 (an imported MIDI progression).
                              if (p.score >= 0)
                                  prog->setProperty ("score", p.score);

                              // Generation context so an external consumer can
                              // reason about style fidelity, not just the chords.
                              if (! p.styleId.empty())
                                  prog->setProperty ("styleId", juce::String (p.styleId));
                              if (! p.writerId.empty())
                                  prog->setProperty ("writerId", juce::String (p.writerId));

                              juce::Array<juce::var> chords;

                              for (const auto& c : p.chords)
                              {
                                  auto* co = new juce::DynamicObject();
                                  co->setProperty ("name", juce::String (c.name));
                                  co->setProperty ("role", juce::String (c.role));

                                  juce::Array<juce::var> notes;

                                  for (int n : c.notes)
                                      notes.add (n);

                                  co->setProperty ("notes", notes);

                                  // Bass line: the Critic's register_collision
                                  // finding needs it and the comp voicing alone
                                  // cannot substitute. Omitted when unknown.
                                  if (c.bassMidi >= 0)
                                      co->setProperty ("bass", c.bassMidi);

                                  chords.add (juce::var (co));
                              }

                              prog->setProperty ("chords", chords);

                              auto* root = new juce::DynamicObject();
                              root->setProperty ("progression", juce::var (prog));

                              const bool ok = file.replaceWithText (juce::JSON::toString (juce::var (root), false));
                              callbacks.notify (ok, ok ? "Progression exported: " + file.getFileName()
                                                       : juce::String ("Progression export failed."));
                          });
}

void ProgressionLibraryController::setProgression (int index)
{
    currentProgression = juce::jlimit (0, juce::jmax (0, (int) progressions.size() - 1), index);
    callbacks.pushState();
}

juce::var ProgressionLibraryController::progressionsState() const
{
    juce::Array<juce::var> arr;

    for (size_t i = 0; i < progressions.size(); ++i)
    {
        const auto& p = progressions[i];

        auto* o = new juce::DynamicObject();
        o->setProperty ("name", juce::String (p.name));
        o->setProperty ("rootNote", juce::String (p.rootNote));
        o->setProperty ("scale", juce::String (p.scale));
        o->setProperty ("scaleId", juce::String (p.scaleId));
        o->setProperty ("rootPc", p.rootPc);
        o->setProperty ("preset", (juce::int64) i < (juce::int64) starterPresetCount);

        juce::Array<juce::var> chords;

        for (const auto& c : p.chords)
        {
            auto* co = new juce::DynamicObject();
            co->setProperty ("name", juce::String (c.name));
            co->setProperty ("role", juce::String (c.role));

            juce::Array<juce::var> notes;

            for (int n : c.notes)
                notes.add (n);

            co->setProperty ("notes", notes);
            chords.add (juce::var (co));
        }

        o->setProperty ("chords", chords);
        arr.add (juce::var (o));
    }

    return juce::var (arr);
}

void ProgressionLibraryController::setPadPerform (bool enabled)
{
    padPerformEnabled = enabled;
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformMode (int mode)
{
    padSettings.type = (cs::PadPerformType) juce::jlimit (0, 5, mode);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformChordType (int type)
{
    padSettings.scaleBasedChord = juce::jlimit (0, 2, type);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformOctave (int octave)
{
    padSettings.startOctave = juce::jlimit (-2, 2, octave);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformScale (const juce::String& scaleId)
{
    padSettings.scaleId = scaleId.toStdString();
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformBaseNote (const juce::String& noteName)
{
    padSettings.baseNotePc = noteName.isEmpty()
                                 ? -1
                                 : cs::noteNameToPitchClass (noteName.toStdString());
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformChromaticChord (const juce::String& qualityName)
{
    padSettings.chromaticChord = cs::padChordQualityFromName (qualityName.toStdString(),
                                                              padSettings.chromaticChord);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformConstrainToScale (bool on)
{
    padSettings.constrainToScale = on;
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformBankBehaviour (int mode)
{
    padSettings.bankBehaviour = juce::jlimit (0, 1, mode);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformVelocity (int velocity)
{
    padSettings.velocity = juce::jlimit (1, 127, velocity);
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformProgressionName (const juce::String& name)
{
    padSettings.progressionName = name.toStdString();
    persistPadPerform();
    callbacks.pushState();
}

void ProgressionLibraryController::setPadPerformSettingsFile (juce::File file)
{
    padPerformFile = std::move (file);
}

void ProgressionLibraryController::persistPadPerform()
{
    if (padPerformFile == juce::File())
        return;

    juce::String error;

    if (! cs::savePadPerformSettings (padSettings, padPerformFile, error))
        callbacks.notify (false, "Could not save Pad Perform settings: " + error);
}

void ProgressionLibraryController::savePadPerformSettings()
{
    if (padPerformFile == juce::File())
    {
        callbacks.notify (false, "No Pad Perform settings path is set");
        return;
    }

    juce::String error;

    if (cs::savePadPerformSettings (padSettings, padPerformFile, error))
        callbacks.notify (true, "Saved Pad Perform settings");
    else
        callbacks.notify (false, "Could not save Pad Perform settings: " + error);
}

void ProgressionLibraryController::loadPadPerformSettings()
{
    // Nothing saved yet (or no path): keep the built-in defaults.
    if (padPerformFile == juce::File() || ! padPerformFile.existsAsFile())
        return;

    juce::String error;
    cs::PadPerformSettings loaded = padSettings;

    if (cs::loadPadPerformSettings (padPerformFile, loaded, error))
    {
        padSettings = loaded;
        callbacks.pushState();
    }
    else
    {
        callbacks.notify (false, "Could not read Pad Perform settings: " + error);
    }
}
