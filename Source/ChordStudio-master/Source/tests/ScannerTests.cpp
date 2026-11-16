// Out-of-process scanner tests.
//
// Exercises the real coordinator/worker IPC (juce::ChildProcessCoordinator /
// Worker) against a controlled scan root, plus the durable scan-result file.
// A garbage .vst3 bundle must be attempted, report no types, and still produce
// an "Ok" reply - proving the worker ran and did not crash or time out.
#include <JuceHeader.h>

#include "audio/PluginHost.h"

#include <cstdio>
#include <cstdlib>

namespace
{
    int checks = 0;
    int failures = 0;

    void check (bool condition, const char* label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("FAIL: %s\n", label);
        }
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("chordstudio_scanner_test");
    root.deleteRecursively();
    root.createDirectory();

    juce::PropertiesFile::Options options;
    options.applicationName = "ChordStudioScannerTest";
    options.filenameSuffix = "settings";
    options.folderName = "ChordStudioScannerTest";

    const auto settingsFile = root.getChildFile ("test.settings");
    juce::PropertiesFile properties (settingsFile, options);

    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);

    cs::PluginHost host (formats, &properties);
    host.setScanRootsOverride (juce::FileSearchPath (root.getFullPathName()));

    // The scanner has no extension on Linux/macOS; hard-coding ".exe" made this
    // whole suite a silent no-op everywhere but Windows -- it reported "0 checks,
    // 0 failures" and exit 0, which reads as a pass.
   #if JUCE_WINDOWS
    const juce::String scannerName ("ChordStudioScanner.exe");
   #else
    const juce::String scannerName ("ChordStudioScanner");
   #endif

    // The scan request is now XML, not newline-separated text. Paths are not
    // guaranteed newline-free on every platform, so first prove the codec
    // round-trips a path that contains one (and a tab) intact. This runs even
    // when the scanner executable is absent, so the wire format stays covered.
    {
        const juce::StringArray files { "C:\\Plugin Folder\\A.vst3",
                                        "C:/weird\nnewline.vst3",
                                        "with\ttab/and\"quote.vst3" };
        const auto roundTripped = cs::scanner::parseScanRequest (cs::scanner::makeScanRequest (files));
        check (roundTripped == files, "scan request round-trips paths with newlines/tabs/quotes");
    }

    const auto executable = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                .getSiblingFile (scannerName);

    if (! executable.existsAsFile())
    {
        std::printf ("SKIP: %s not found next to the test; the scanner IPC was NOT exercised.\n",
                     scannerName.toRawUTF8());
        std::printf ("\n%d checks, %d failures\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }

    // A minimal VST3 bundle (directory ending .vst3) containing a non-loadable
    // module. The scanner must try to load it and report no types.
    // The architecture folder inside the bundle is platform-specific; a
    // x86_64-win folder is invisible to a Linux scan, which is why this fixture
    // produced no scan at all once the suite started running off Windows.
   #if JUCE_WINDOWS
    const juce::String archFolder ("x86_64-win");
    const juce::String moduleName ("Dummy.vst3");
   #elif JUCE_MAC
    const juce::String archFolder ("MacOS");
    const juce::String moduleName ("Dummy");
   #else
    const juce::String archFolder ("x86_64-linux");
    const juce::String moduleName ("Dummy.so");
   #endif

    const auto bundle = root.getChildFile ("Dummy.vst3");
    bundle.getChildFile ("Contents").getChildFile (archFolder).createDirectory();
    bundle.getChildFile ("Contents").getChildFile (archFolder)
          .getChildFile (moduleName).replaceWithText ("not a real plugin");

    bool finished = false;
    host.scanVst3Blocking ([&finished] (const juce::String&, float, bool done)
                           { if (done) finished = true; });

    check (finished, "blocking scan finished");
    check (host.getNumTypes() == 0, "no types from an invalid plugin");

    const auto resultFile = juce::File (settingsFile.getSiblingFile ("ChordStudioScanResult.xml"));
    check (resultFile.existsAsFile(), "scan result file written");

    if (auto xml = juce::parseXML (resultFile))
    {
        check (xml->hasTagName ("ScanResult"), "scan result root element");
        check (xml->getStringAttribute ("state") == "Ok",
               "scan result state is Ok for a non-crashing worker");
        check (xml->getStringAttribute ("failed").getIntValue() == 0,
               "no blacklisted files for a non-crashing worker");
    }
    else
    {
        check (false, "scan result file parses");
    }

    // Watchdog: a worker that hangs (models a plugin hanging the scan) must be
    // detected and the file blacklisted, and the scan must return instead of
    // waiting forever. Shrink the idle budget so this does not take 150 s.
#if JUCE_WINDOWS
    _putenv_s ("CHORDSTUDIO_SCANNER_IDLE_MS", "1000");
    _putenv_s ("CHORDSTUDIO_SCANNER_TEST_HANG", "1");
#else
    setenv ("CHORDSTUDIO_SCANNER_IDLE_MS", "1000", 1);
    setenv ("CHORDSTUDIO_SCANNER_TEST_HANG", "1", 1);
#endif

    const auto hangStart = juce::Time::getMillisecondCounter();
    host.scanVst3Blocking ([] (const juce::String&, float, bool) {});
    const auto hangElapsed = juce::Time::getMillisecondCounter() - hangStart;

#if JUCE_WINDOWS
    _putenv_s ("CHORDSTUDIO_SCANNER_TEST_HANG", "");
    _putenv_s ("CHORDSTUDIO_SCANNER_IDLE_MS", "");
#else
    unsetenv ("CHORDSTUDIO_SCANNER_TEST_HANG");
    unsetenv ("CHORDSTUDIO_SCANNER_IDLE_MS");
#endif

    check (hangElapsed < 60000, "a hanging worker is detected rather than waited on forever");
    check (host.getBlacklistedFiles().size() > 0, "a hanging plugin file is blacklisted");

    if (auto xml = juce::parseXML (resultFile))
        check (xml->getStringAttribute ("state") != "Ok", "the hang scan reports a non-Ok state");
    else
        check (false, "a hang scan still writes a parseable result file");

    root.deleteRecursively();

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
