// MainComponent: pad playback. Generation and the settings patch live on
// CompositionController (app/CompositionController.h).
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

void MainComponent::playPad (int index)
{
    const auto& chords = comp.composition().flat;

    if (chords.empty())
        return;

    const auto& gc = chords[(size_t) (index % (int) chords.size())];
    const int durationMs = (int) (2.0 * 60000.0 / juce::jmax (40.0, comp.settings().tempo));

    audio.playChordOnTrack (hw.selectedTrack(), gc.voicing.notes, gc.bass.midi, 0.85f, durationMs);
}
