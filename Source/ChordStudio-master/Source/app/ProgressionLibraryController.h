#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "audio/SampleLibrary.h"
#include "music/PadPerform.h"
#include "music/Progression.h"

#include <functional>
#include <vector>

// Progression library + sample library + pad-perform mode controller.
// Fifth controller extracted out of MainComponent (ROADMAP Phase 1a, step 4a;
// step 4 was split into 4a library and 4b composition so each lands as its own
// reviewable, compiler-verified change).
//
// Owns the sample-library roots, the imported progressions, the current
// progression index and the pad-perform settings cluster, plus its own file
// chooser (used by the folder/progression dialogs). Drum sample loading goes
// through the AudioEngine supplied at construction (same settled pattern as
// SynthPatchController/PluginChainController); toasts and state pushes come
// back through Callbacks. The pad-perform getters exist so the hardware-input
// code (not yet extracted) can read the mode without owning it.
class ProgressionLibraryController
{
public:
    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushState;
        std::function<void()> pushDrums;
    };

    ProgressionLibraryController (juce::Component* owner, cs::AudioEngine* engine, Callbacks callbacks);

    // Sample library.
    void addSampleFolder();
    void removeSampleFolder (int index);
    void loadLibrarySample (int pad, const juce::String& path, int layer = 0);
    juce::var libraryState() const;
    cs::SampleLibrary& samples() { return sampleLibrary; }
    const cs::SampleLibrary& samples() const { return sampleLibrary; }

    // Progressions.
    void importProgression();
    void importProgressionFromMidi();
    void exportProgression();
    void setProgression (int index);
    juce::var progressionsState() const;
    // Populate the library with a few progressions generated through the real
    // engine, so Pad Perform's Progression mode is never empty on a fresh
    // machine. No-op once the library already has content.
    void seedGeneratedProgressions();
    // Generate one customised random progression from the given params (see
    // cs::RandomProgressionParams: -1 / empty / 0 fields are rolled), append it
    // to the library and select it. Returns the new library state.
    juce::var generateRandomProgression (const juce::var& params);

    // Pad perform.
    void setPadPerform (bool enabled);
    void setPadPerformMode (int mode);        // -> PadPerformType
    void setPadPerformChordType (int type);   // -> scale-based chord size (0..2)
    void setPadPerformOctave (int octave);    // -> start octave (-2..2)
    void setPadPerformScale (const juce::String& scaleId);
    void setPadPerformBaseNote (const juce::String& noteName);
    void setPadPerformChromaticChord (const juce::String& qualityName);
    void setPadPerformConstrainToScale (bool on);
    void setPadPerformBankBehaviour (int mode);
    void setPadPerformVelocity (int velocity);
    void setPadPerformProgressionName (const juce::String& name);

    // MPC-style "Pad Perform Settings.xml" persistence. The file is supplied by
    // MainComponent once the app properties path is known.
    void setPadPerformSettingsFile (juce::File file);
    void savePadPerformSettings();
    void loadPadPerformSettings();

    // Read accessors for the hardware pad handler.
    bool isPadPerformEnabled() const { return padPerformEnabled; }
    const cs::PadPerformSettings& padPerformSettings() const { return padSettings; }
    int padPerformModeIndex() const { return (int) padSettings.type; }
    int padPerformChordTypeIndex() const { return padSettings.scaleBasedChord; }
    int padPerformOctaveShift() const { return padSettings.startOctave; }
    int currentProgressionIndex() const { return currentProgression; }
    const std::vector<cs::Progression>& progressionList() const { return progressions; }

private:
    // Guards the async dialog hops: completions are skipped once the owner is
    // gone. Owner-alive also implies this controller and the engine are alive.
    juce::Component::SafePointer<juce::Component> owner;
    cs::AudioEngine* engine;
    Callbacks callbacks;

    cs::SampleLibrary sampleLibrary;
    std::vector<cs::Progression> progressions;
    // How many of the leading progressions are engine-generated presets (the
    // starter bank). Indexes below this are shown as presets; later ones are
    // user/random additions.
    int starterPresetCount = 0;
    int currentProgression = 0;
    bool padPerformEnabled = false;
    cs::PadPerformSettings padSettings;
    juce::File padPerformFile;
    std::unique_ptr<juce::FileChooser> chooser;

    void persistPadPerform();
};
