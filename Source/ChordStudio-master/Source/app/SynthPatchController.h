#pragma once

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "audio/fm/PatchLibrary.h"

#include <functional>

// Internal FM synth (CS-6) patch controller: factory/user patch library,
// patch file dialogs, audition-with-restore, and the synthChanged push.
// Third controller extracted out of MainComponent (ROADMAP Phase 1a, step 3a).
// It owns the whole synth-patch member cluster -- patchLibrary,
// patchRootPath, auditionGeneration, plus its own file chooser (previously
// shared with every other dialog on MainComponent). Track audio is reached
// through the AudioEngine supplied at construction; everything UI-ish
// (toasts, mixer pushes, the synthChanged event) comes back through
// Callbacks, so this class never touches MainComponent state directly.
class SynthPatchController
{
public:
    struct Callbacks
    {
        std::function<void (bool, const juce::String&)> notify;
        std::function<void()> pushTracks;
        std::function<void (int)> emitSynth;
    };

    SynthPatchController (juce::Component* owner, cs::AudioEngine* engine, Callbacks callbacks);

    void loadPatch (int trackIndex);
    void savePatch (int trackIndex);
    void push (int trackIndex);
    void audition (int trackIndex, int index);

    juce::var libraryState() const;
    juce::var rescanLibrary();
    juce::var loadLibrary (int trackIndex, int index);

    // A live edit supersedes a pending audition restore. Called by the
    // synth-param bridge entries, which edit tracks directly.
    void markEdited() { ++auditionGeneration; }

private:
    // Guards the async dialog/timer hops: completions are skipped once the
    // owner is gone. Owner-alive also implies this controller and the engine
    // are alive (both are MainComponent members).
    juce::Component::SafePointer<juce::Component> owner;
    cs::AudioEngine* engine;
    Callbacks callbacks;

    cs::fm::PatchLibrary patchLibrary;
    juce::String patchRootPath;
    int auditionGeneration = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};
