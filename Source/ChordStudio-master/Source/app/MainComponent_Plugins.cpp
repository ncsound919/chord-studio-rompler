// MainComponent: the audio/MIDI device setup dialog.
//
// Track selection + the hardware surface live in HardwareInputController; the
// plugin browser + chain in PluginChainController; the FM synth panel in
// SynthPatchController; project save/load and the exports in
// ProjectIoController.
#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include "chords/Scale.h"
#include "audio/SampleEdit.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "chords/Randomizer.h"
#include "music/Melody.h"
#include "music/MidiWriter.h"
#include "ui/SynthBridge.h"

#include <ChordStudioWeb.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

using namespace csapp;

void MainComponent::showAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (audio.deviceManager,
                                                                          0, 0, 1, 2,
                                                                          true, false, true, false);
    selector->setSize (520, 420);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Audio / MIDI Setup";
    options.dialogBackgroundColour = juce::Colour (0xff121217);
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}
