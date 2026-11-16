#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "audio/fm/PatchLibrary.h"

namespace cs::synthbridge
{
    // Serializes a CS-6 patch into a JSON-friendly object.
    juce::var patchToVar (const fm::FMPatch& patch);

    // Patch + track context for the synth design panel. Adds "trackIndex" and
    // "hasInstrument" (a loaded VST instrument overrides the internal synth).
    juce::var buildState (const AudioEngine& audio, int trackIndex);

    // Applies one edit. `path` is dot-notation: "algorithm",
    // "op2.outputLevel", "lfo.speed", "pitchEnv.rate3", "name".
    bool applyParam (AudioEngine& audio, int trackIndex,
                     const juce::String& path, const juce::var& value);

    // Loads a .cspatch patch file onto the track. Returns the new state, or an
    // object with an "error" string.
    juce::var loadPatchFromFile (AudioEngine& audio, int trackIndex, const juce::File& file);

    // Writes the track's patch as a .cspatch text file.
    bool savePatchToFile (const AudioEngine& audio, int trackIndex, const juce::File& file);

    // Resets the track's patch to a fresh default for `engine` (0 = CS-6,
    // 1 = Analog). Returns the new state.
    juce::var initPatch (AudioEngine& audio, int trackIndex, int engine);

    // Steps the track's synth edit history. Returns the new state.
    juce::var undoSynth (AudioEngine& audio, int trackIndex);
    juce::var redoSynth (AudioEngine& audio, int trackIndex);

    // Browsable patch library: categories plus a flat patch list.
    juce::var libraryToVar (const fm::PatchLibrary& library);

    // Loads library patch `index` onto the track. Returns the new synth state.
    juce::var loadLibraryPatch (AudioEngine& audio, const fm::PatchLibrary& library,
                                int trackIndex, int index);

    // Modulation matrix config (serialized ModConfig text). Applied live and
    // included in buildState() as "mod".
    bool applyModConfig (AudioEngine& audio, int trackIndex, const juce::String& serialized);

    // Structured modulation config for the UI. buildState() includes this as
    // "modConfig"; sources/dests are the ModEngine enums.
    juce::var modConfigToVar (const fm::ModConfig& config);
    bool applyModConfigVar (AudioEngine& audio, int trackIndex, const juce::var& config);
}
