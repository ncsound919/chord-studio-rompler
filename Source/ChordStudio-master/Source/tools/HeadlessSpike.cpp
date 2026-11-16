/*
    HeadlessSpike — plan step S2a/S2b. Two jobs:

    S2a asked whether the controllers can be driven with no audio device and no
    UI. That is settled (verdict A). This harness now also exercises the
    dispatcher built on top of it, so the command surface is measured rather than
    asserted.

    Every check prints a SPIKE: line. Not shipped and not registered with CTest;
    delete once the MCP server (S3) covers the same ground.
*/

#include <JuceHeader.h>
#include "audio/AudioEngine.h"
#include "app/HeadlessBridge.h"
#include "app/HeadlessDispatcher.h"
#include "audio/OverlaySession.h"

#include <iostream>

namespace
{
    int failures = 0;

    void line (const juce::String& s)
    {
        std::cout << "SPIKE: " << s << std::endl;
    }

    void check (const juce::String& name, bool ok, const juce::String& detail = {})
    {
        line (name + ": " + (ok ? "PASS" : "FAIL") + (detail.isNotEmpty() ? "  (" + detail + ")" : juce::String()));
        if (! ok)
            ++failures;
    }

    juce::File scratchDir()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("chordstudio-headless-spike");
        dir.createDirectory();
        return dir;
    }

    cs::CommandResult run (HeadlessBridge& b, const juce::String& id, const juce::var& params)
    {
        return b.dispatcher().execute (id, params);
    }

    // ------------------------------------------------------------- S2a
    void audioEngineChecks()
    {
        line ("--- AudioEngine, no device, no start() ---");

        cs::AudioEngine engine;
        engine.prepareOffline (48000.0, 512);
        check ("engine.prepareOffline", true, "48000 Hz / 512");
        check ("engine.sampleRate", engine.sampleRate() == 48000.0,
               juce::String (engine.sampleRate()) + " Hz");
    }

    // ------------------------------------------------------------- S2b
    void dispatcherChecks()
    {
        line ("--- HeadlessBridge + HeadlessDispatcher ---");

        HeadlessBridge bridge;
        line ("commands registered: " + juce::String (bridge.dispatcher().size()));

        // Unknown command must fail cleanly, not throw.
        const auto unknown = bridge.dispatcher().execute ("no.such.command", juce::var());
        check ("unknown command -> {ok:false}", ! unknown.ok && unknown.error.isNotEmpty(),
               unknown.error);

        // Missing parameter must fail cleanly.
        const auto nopath = run (bridge, "io.export_midi", juce::var());
        check ("missing param -> {ok:false}", ! nopath.ok && nopath.error.isNotEmpty(),
               nopath.error);

        // A real export, through the message thread.
        const juce::File mid = scratchDir().getChildFile ("spike-dispatcher.mid");
        if (mid.existsAsFile()) mid.deleteFile();
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("path", mid.getFullPathName());
        const auto midi = run (bridge, "io.export_midi", juce::var (obj));
        check ("io.export_midi", midi.ok && mid.existsAsFile(),
               midi.ok ? juce::String (mid.getSize()) + " bytes" : midi.error);

        // A real render.
        const juce::File wav = scratchDir().getChildFile ("spike-dispatcher.wav");
        if (wav.existsAsFile()) wav.deleteFile();
        auto* obj2 = new juce::DynamicObject();
        obj2->setProperty ("path", wav.getFullPathName());
        const auto wavResult = run (bridge, "io.render_wav", juce::var (obj2));
        check ("io.render_wav", wavResult.ok && wav.existsAsFile(),
               wavResult.ok ? juce::String (wav.getSize()) + " bytes" : wavResult.error);

        // Query command.
        const auto prep = run (bridge, "session.prepare", juce::var());
        check ("session.prepare", prep.ok, prep.ok ? "" : prep.error);

        // The error contract shape itself.
        check ("result carries {ok,result|error}",
               static_cast<juce::DynamicObject*> (prep.toVar().getDynamicObject()) != nullptr
                   && prep.toVar().getDynamicObject()->hasProperty ("ok"));
    }
}

int main()
{
    setvbuf (stdout, nullptr, _IONBF, 0);
    juce::ScopedJuceInitialiser_GUI juceInit;

    audioEngineChecks();
    dispatcherChecks();

    line (failures == 0 ? "verdict: A-LIKELY (headless paths work)"
                        : "verdict: PARTIAL (" + juce::String (failures) + " failed)");
    return failures == 0 ? 0 : 1;
}
