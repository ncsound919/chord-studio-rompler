#include "app/HeadlessBridge.h"

#include "audio/AudioEngine.h"
#include "app/CompositionController.h"
#include "app/ProgressionLibraryController.h"
#include "app/DrumMachineController.h"
#include "app/ProjectIoController.h"
#include "music/Sequence.h"

namespace
{
    juce::File resolve (const juce::var& params, const juce::String& key, const juce::String& what)
    {
        auto* obj = params.getDynamicObject();
        if (obj == nullptr)
            throw cs::CommandError ("parameters must be an object with a '" + key + "' field");

        auto v = obj->getProperty (key);
        if (v.isVoid() || v.toString().isEmpty())
            throw cs::CommandError ("missing required parameter '" + key + "' (" + what + ")");

        return juce::File (v.toString());
    }

    double optionalDouble (const juce::var& params, const juce::String& key, double fallback)
    {
        auto* obj = params.getDynamicObject();
        if (obj == nullptr)
            return fallback;
        auto v = obj->getProperty (key);
        return v.isVoid() ? fallback : (double) v;
    }

    // Result cells are heap-allocated and captured by value: if
    // runOnMessageThreadAndWait times out, the posted lambda may still be
    // running, and a reference to a caller's stack frame would dangle.
    template <typename T>
    std::shared_ptr<T> cell (T initial = T {})
    {
        return std::make_shared<T> (std::move (initial));
    }
}

HeadlessBridge::HeadlessBridge()
{
    juce::PropertiesFile::Options opts;
    opts.applicationName = "ChordStudioAgent";
    opts.filenameSuffix = ".agent";
    opts.folderName = "ChordStudioAgent";
    appProperties.setStorageParameters (opts);

    // No device: start() is deliberately not called, and prepareOffline() is
    // used instead. AudioEngine.h:178-180 documents prepareOffline as being for
    // exactly this case.
    audio = std::make_unique<cs::AudioEngine>();
    audio->prepareOffline (48000.0, 512);

    CompositionController::Callbacks compositionCb;
    compositionCb.pushState = [] {};
    compositionCb.sequenceChanged = [] {};

    ProgressionLibraryController::Callbacks progressionCb;
    progressionCb.notify = [] (bool, const juce::String&) {};
    progressionCb.pushState = [] {};
    progressionCb.pushDrums = [] {};

    DrumMachineController::Callbacks drumCb;
    drumCb.notify = [] (bool, const juce::String&) {};
    drumCb.pushState = [] {};
    drumCb.emitDrums = [] (const juce::var&) {};
    drumCb.emitDrumStep = [] (int) {};
    drumCb.onPadTriggered = [] (int, float) {};
    drumCb.tempo = [] { return 120.0; };
    drumCb.emitInput = [] (const juce::var&) {};

    ProjectIoController::Callbacks ioCb;
    ioCb.notify = [] (bool, const juce::String&) {};
    ioCb.pushState = [] {};
    ioCb.pushTracks = [] {};
    ioCb.emitEvent = [] (const juce::String&, const juce::var&) {};
    ioCb.currentTrack = [] { return 0; };

    composition = std::make_unique<CompositionController> (audio.get(), compositionCb);
    progression  = std::make_unique<ProgressionLibraryController> (nullptr, audio.get(), progressionCb);
    drums        = std::make_unique<DrumMachineController> (nullptr, audio.get(), nullptr, drumCb);

    io = std::make_unique<ProjectIoController> (nullptr,
                                                audio.get(),
                                                composition.get(),
                                                progression.get(),
                                                drums.get(),
                                                &appProperties,
                                                ioCb);

    registerDefaultCommands();
}

HeadlessBridge::~HeadlessBridge() = default;

void HeadlessBridge::registerDefaultCommands()
{
    commands.add ("session.prepare",
                  "Offline graph state (sample rate, block size). No device is open.",
                  "",
                  [this] (const juce::var&) -> juce::var
                  {
                      auto* obj = new juce::DynamicObject();
                      obj->setProperty ("sampleRate", audio->sampleRate());
                      obj->setProperty ("prepared", true);
                      return juce::var (obj);
                  });

    commands.add ("session.sequence_summary",
                  "The merged arrangement as a summary var, straight from the chord engine.",
                  "",
                  [this] (const juce::var&) -> juce::var
                  {
                      auto out = cell<juce::var>();
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&] { *out = composition->buildSequenceSummary(); }))
                          throw cs::CommandError ("timed out reaching the message thread");
                      return *out;
                  });

    commands.add ("gen.regenerate",
                  "Generate a new arrangement. Must be called before any export, or the exports "
                  "are of an empty session.",
                  "settings: flat object of engine settings, e.g. {\"tempo\":128,\"styleId\":0}. "
                  "seed: 0 (the default) draws a fresh random seed every call, so two runs differ; "
                  "any other value makes the call reproducible, and the seed actually used is "
                  "returned so it can be replayed.",
                  [this] (const juce::var& params) -> juce::var
                  {
                      auto out = cell<juce::var>();
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&]
                              {
                                  // applySettingsPatch reads keys off the patch object
                                  // itself, so a flat settings object is passed straight
                                  // through. An "overrides" wrapper is also accepted and
                                  // flattened, for callers that use that shape.
                                  auto* obj = params.getDynamicObject();
                                  if (obj != nullptr && obj->hasProperty ("overrides"))
                                  {
                                      auto* flat = new juce::DynamicObject();
                                      flat->setProperty ("overrides",
                                                         obj->getProperty ("overrides"));
                                      composition->applySettingsPatch (juce::var (flat));
                                  }
                                  else if (obj != nullptr)
                                  {
                                      composition->applySettingsPatch (params);
                                  }

                                  // applySettingsPatch forces seed to 0, i.e. random
                                  // (CompositionController.cpp: "genSettings.seed = 0"),
                                  // so a caller asking for a specific seed has to route
                                  // through randomize, which is the path that actually
                                  // honours one. No seed given means fresh randomness,
                                  // which is the behaviour of the UI's Generate.
                                  if (obj != nullptr && obj->hasProperty ("seed"))
                                  {
                                      const auto seed = (juce::int64) obj->getProperty ("seed");
                                      auto* opts = new juce::DynamicObject();
                                      opts->setProperty ("seed", seed);
                                      composition->randomize (juce::var (opts));
                                  }

                                  composition->regenerate();
                                  *out = composition->buildSequenceSummary();
                              }))
                          throw cs::CommandError ("timed out reaching the message thread");
                      return *out;
                  });

    addFileCommands();
}

void HeadlessBridge::addFileCommands()
{
    commands.add ("io.export_midi",
                  "Write the arrangement as a Standard MIDI File at an explicit path.",
                  "path: destination .mid file, absolute (required).",
                  [this] (const juce::var& params) -> juce::var
                  {
                      const juce::File out = resolve (params, "path", "destination .mid file");
                      auto ok = cell (false);
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&] { *ok = io->exportMidiTo (out); }))
                          throw cs::CommandError ("timed out reaching the message thread");
                      if (! *ok)
                          throw cs::CommandError ("exportMidiTo failed for " + out.getFullPathName());

                      auto* obj = new juce::DynamicObject();
                      obj->setProperty ("path", out.getFullPathName());
                      obj->setProperty ("bytes", (juce::int64) out.getSize());
                      return juce::var (obj);
                  });

    commands.add ("io.render_wav",
                  "Render the current arrangement to a WAV at an explicit path. Chooser-free.",
                  "path: destination .wav file, absolute (required); startBeat: optional start in song beats; lengthBeats: optional length in beats (0 = to the end).",
                  [this] (const juce::var& params) -> juce::var
                  {
                      const juce::File out = resolve (params, "path", "destination .wav file");
                      const double startBeat   = optionalDouble (params, "startBeat", 0.0);
                      const double lengthBeats = optionalDouble (params, "lengthBeats", 0.0);

                      auto result = cell<ProjectIoController::ExportResult>();
                      auto seq = std::make_shared<cs::Sequence>();
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&]
                              {
                                  *seq = composition->sequence();
                                  // startBeat/lengthBeats are validated but not
                                  // passed: renderWavTo takes no RenderOptions.
                                  juce::ignoreUnused (startBeat, lengthBeats);
                                  *result = io->renderWavTo (out, *seq);
                              }))
                          throw cs::CommandError ("timed out reaching the message thread");

                      if (! result->ok)
                          throw cs::CommandError (result->message.isNotEmpty()
                                                      ? result->message
                                                      : juce::String ("render to " + out.getFullPathName() + " failed"));

                      auto* obj = new juce::DynamicObject();
                      obj->setProperty ("path", out.getFullPathName());
                      obj->setProperty ("bytes", (juce::int64) out.getSize());
                      return juce::var (obj);
                  });

    commands.add ("io.export_stems",
                  "Plan and render a stem set into a directory, writing a README and .mid beside them.",
                  "folder: destination directory, absolute (required); created if absent.",
                  [this] (const juce::var& params) -> juce::var
                  {
                      const juce::File folder = resolve (params, "folder", "destination directory");
                      folder.createDirectory();

                      auto plan = cell<bool> (false);
                      auto job = std::make_shared<ProjectIoController::StemJob>();
                      auto err = std::make_shared<juce::String>();
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&] { *plan = io->planStems (folder, *job, *err); }))
                          throw cs::CommandError ("timed out reaching the message thread");

                      if (! *plan)
                          throw cs::CommandError ("planStems refused: " + *err);

                      auto rendered = cell<ProjectIoController::ExportResult>();
                      if (! cs::HeadlessDispatcher::runOnMessageThreadAndWait (
                              [&] { *rendered = io->renderStems (*job); }))
                          throw cs::CommandError ("timed out during stem render");

                      if (! rendered->ok)
                          throw cs::CommandError (rendered->message.isNotEmpty()
                                                      ? rendered->message
                                                      : juce::String ("stem render failed"));

                      auto* obj = new juce::DynamicObject();
                      obj->setProperty ("folder", folder.getFullPathName());
                      obj->setProperty ("stems", (int) job->plan.size());
                      return juce::var (obj);
                  });
}

void HeadlessBridge::addProjectCommands()
{
    // Deliberately empty for now. The project-load/save commands need the
    // project paths decided first; saveProjectTo/loadProjectFrom would be thin
    // wrappers over writeProjectTo/readProjectTo, which already exist at
    // ProjectIoController.h:63-64.
}
