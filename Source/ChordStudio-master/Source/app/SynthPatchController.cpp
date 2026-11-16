// SynthPatchController: the internal FM synth panel, extracted from
// MainComponent. Dialog and audition-restore completions keep the exact
// behaviour of the originals, guarded on owner liveness.
#include "app/SynthPatchController.h"

#include "ui/SynthBridge.h"

SynthPatchController::SynthPatchController (juce::Component* ownerComponent,
                                            cs::AudioEngine* engineToUse,
                                            Callbacks callbacksToUse)
    : owner (ownerComponent),
      engine (engineToUse),
      callbacks (std::move (callbacksToUse))
{
    patchLibrary.loadFactory();

    const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                            .getParentDirectory();
    const auto fromExe = exeDir.getChildFile ("data").getChildFile ("patches");
    const auto fromCwd = juce::File::getCurrentWorkingDirectory().getChildFile ("data").getChildFile ("patches");

    const auto root = fromExe.isDirectory() ? fromExe : fromCwd;
    patchRootPath = root.getFullPathName();
    patchLibrary.scanDirectory (patchRootPath.toStdString());
}

void SynthPatchController::loadPatch (int trackIndex)
{
    if (engine == nullptr || ! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;

    chooser = std::make_unique<juce::FileChooser> (
        "Load a CS-6 patch (.cspatch) into track " + juce::String (trackIndex + 1),
        juce::File::getSpecialLocation (juce::File::userHomeDirectory),
        "*.cspatch");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner, trackIndex] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              const auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              const auto result = cs::synthbridge::loadPatchFromFile (*engine, trackIndex, file);

                              if (auto* o = result.getDynamicObject())
                              {
                                  if (o->hasProperty ("error"))
                                  {
                                      callbacks.notify (false, o->getProperty ("error").toString());
                                      return;
                                  }
                              }

                              push (trackIndex);
                              callbacks.pushTracks();
                              callbacks.notify (true, "Loaded " + file.getFileName() + " on track " + juce::String (trackIndex + 1));
                          });
}

void SynthPatchController::savePatch (int trackIndex)
{
    if (engine == nullptr || ! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;

    const auto patchName = juce::String (engine->tracks[(size_t) trackIndex].synthPatch().getName());
    const auto start = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                           .getChildFile (patchName + ".cspatch");

    chooser = std::make_unique<juce::FileChooser> ("Save CS-6 patch", start, "*.cspatch");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this, ownerCopy = owner, trackIndex] (const juce::FileChooser& fc)
                          {
                              if (ownerCopy.getComponent() == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("cspatch"))
                                  file = file.withFileExtension ("cspatch");

                              const bool ok = cs::synthbridge::savePatchToFile (*engine, trackIndex, file);
                              callbacks.notify (ok, ok ? "Saved " + file.getFileName() : "Could not save patch");
                          });
}

void SynthPatchController::push (int trackIndex)
{
    // Any explicit synth change supersedes a pending audition restore.
    ++auditionGeneration;

    callbacks.emitSynth (trackIndex);
}

void SynthPatchController::audition (int trackIndex, int index)
{
    if (engine == nullptr || ! juce::isPositiveAndBelow (trackIndex, cs::AudioEngine::kNumTracks))
        return;

    const auto* entry = patchLibrary.at (index);

    if (entry == nullptr)
        return;

    auto& track = engine->tracks[(size_t) trackIndex];
    const auto previous = track.synthPatch();

    track.setSynthPatch (entry->patch);
    engine->playChordOnTrack (trackIndex, { 60, 64, 67 }, -1, 0.8f, 900);

    const int generation = ++auditionGeneration;
    juce::Timer::callAfterDelay (1150, [this, ownerCopy = owner, trackIndex, previous, generation]
    {
        if (ownerCopy.getComponent() == nullptr || generation != auditionGeneration)
            return;

        engine->tracks[(size_t) trackIndex].setSynthPatch (previous);
        push (trackIndex);
    });
}

juce::var SynthPatchController::libraryState() const
{
    return cs::synthbridge::libraryToVar (patchLibrary);
}

juce::var SynthPatchController::rescanLibrary()
{
    if (patchRootPath.isNotEmpty())
        patchLibrary.scanDirectory (patchRootPath.toStdString());

    return libraryState();
}

juce::var SynthPatchController::loadLibrary (int trackIndex, int index)
{
    if (engine == nullptr)
        return juce::var();

    const auto state = cs::synthbridge::loadLibraryPatch (*engine, patchLibrary, trackIndex, index);
    push (trackIndex);
    return state;
}
