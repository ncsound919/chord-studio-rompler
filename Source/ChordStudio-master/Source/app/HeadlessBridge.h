#pragma once

// HeadlessBridge — owns the controllers and publishes a command set over the
// chooser-free paths, for a console binary that must never open a dialog.
//
// Why a separate vocabulary exists at all (measured 2026-10-10): 155 of the 188
// routes in MainComponent_Bridge.cpp are a bare zero-arg delegation to a
// controller method, and those controller methods are the *chooser* versions --
// importMpcProject(), loadProject(), saveProject(), importProgressionFromMidi(),
// importDrumMidi(), importDrumProgram(), addSampleFolder() all take no argument
// and open a FileChooser. Only five chooser-free variants exist, all in
// ProjectIoController: writeProjectTo, exportMidiTo, renderWavTo, planStems,
// renderStems.
//
// So an agent cannot be pointed at routes[]. It is pointed here, at the
// parameterised methods. Where a needed operation exists only behind a chooser,
// the fix is to add a parameterised variant to the controller and register it
// here -- never to let the dispatcher reach the chooser.

#include <JuceHeader.h>
#include "app/HeadlessDispatcher.h"

#include <memory>

namespace cs
{
class AudioEngine;
}

class CompositionController;
class ProgressionLibraryController;
class DrumMachineController;
class ProjectIoController;

class HeadlessBridge
{
public:
    // Constructs the whole controller graph headlessly. Never opens an audio
    // device: AudioEngine::start() is deliberately not called, and
    // prepareOffline() is used instead (AudioEngine.h:178-180 documents it as
    // being for exactly this).
    //
    // Any binary linking this needs /STACK:16777216 -- a whole cs::AudioEngine on
    // the frame overflows MSVC's 1 MB default before the first statement runs
    // (see ChordStudioProbe's comment in CMakeLists.txt).
    HeadlessBridge();
    ~HeadlessBridge();

    cs::HeadlessDispatcher& dispatcher() { return commands; }
    cs::AudioEngine& engine() { return *audio; }

    // Registers every command. Idempotent per id (later wins).
    void registerDefaultCommands();

private:
    juce::ApplicationProperties appProperties;
    std::unique_ptr<cs::AudioEngine> audio;
    std::unique_ptr<CompositionController> composition;
    std::unique_ptr<ProgressionLibraryController> progression;
    std::unique_ptr<DrumMachineController> drums;
    std::unique_ptr<ProjectIoController> io;
    cs::HeadlessDispatcher commands;

    void addFileCommands();
    void addProjectCommands();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HeadlessBridge)
};
