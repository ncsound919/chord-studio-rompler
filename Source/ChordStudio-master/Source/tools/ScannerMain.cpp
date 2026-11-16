/*
    ChordStudioScanner — out-of-process VST3 scanner (the MPC PluginScanner64.exe
    pattern). The host launches this as a child process; each plugin file is
    loaded and queried here, on THIS process's main thread, which satisfies the
    VST3 spec and isolates the host from a crashing plugin.

    IPC is juce::ChildProcessCoordinator (host) / juce::ChildProcessWorker (this
    process): a two-way message connection with an automatic heartbeat, so a
    crashed or hung worker is detected by the host without a bespoke watchdog.

      coordinator -> worker : newline-separated absolute plugin file paths
      worker -> coordinator : a LIST element of PluginDescription XML

    The host writes a durable ChordStudioScanResult.xml (see ScannerProtocol.h).

    If this exe is run by hand (no coordinator command line), it falls back to a
    one-shot CLI: each path is scanned and one "DESC\t<xml>" line per discovered
    type is printed, followed by "END".
*/

#include "ScannerProtocol.h"

#include <JuceHeader.h>

#include <iostream>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <stdlib.h>
#endif

namespace
{
    class ScannerWorker final : public juce::ChildProcessWorker
    {
    public:
        void handleMessageFromCoordinator (const juce::MemoryBlock& mb) override
        {
            const auto files = cs::scanner::parseScanRequest (mb);

            juce::AudioPluginFormatManager formats;
            juce::addDefaultFormatsToManager (formats);

            juce::OwnedArray<juce::PluginDescription> results;

            for (const auto& path : files)
                for (auto* format : formats.getFormats())
                    if (format->fileMightContainThisPluginType (path))
                        format->findAllTypesForFile (results, path);

            sendMessageToCoordinator (cs::scanner::makeScanReply (results));
        }

        void handleConnectionLost() override { shouldExit.signal(); }

        juce::WaitableEvent shouldExit;
    };
}

int main (int argc, char** argv)
{
#if JUCE_WINDOWS
    // A plugin that crashes the scanner is EXPECTED: the host sees the dropped
    // connection, blacklists that file, and keeps running. Suppress the Windows
    // Error Reporting "stopped working" dialog (and the VC++ abort dialog) so a
    // bad plugin does not throw a modal popup at the user on every scan.
    ::SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

    if (HMODULE wer = ::LoadLibraryW (L"wer.dll"))
    {
        using WerSetFlagsFn = HRESULT (WINAPI*) (DWORD);
        if (auto setFlags = reinterpret_cast<WerSetFlagsFn> (::GetProcAddress (wer, "WerSetFlags")))
            setFlags (0x20 /* WER_FAULT_REPORTING_NO_UI */);
        ::FreeLibrary (wer);
    }
#endif

    juce::ScopedJuceInitialiser_GUI init;

    // Deliberate hang fixture for the watchdog test. A worker that never joins
    // the coordinator models a plugin that hangs the scan: the host must detect
    // it via the idle watchdog rather than waiting forever. Bounded so the
    // fixture process cannot outlive the test as an orphan. Never set in
    // production.
    if (juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_SCANNER_TEST_HANG", {}).isNotEmpty())
    {
        juce::Thread::sleep (10000);
        return 0;
    }

    // ChildProcessWorker::initialiseFromCommandLine expects the command line
    // WITHOUT the program name and *starting with* its pipe token. Skip argv[0]
    // and join the remaining args verbatim (the token contains no spaces; adding
    // quotes would break the required startsWith()).
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));

    const auto commandLine = args.joinIntoString (" ");

    ScannerWorker worker;

    // Launched by the coordinator? Then stay alive until the connection drops.
    if (worker.initialiseFromCommandLine (commandLine, cs::scanner::kWorkerId,
                                          cs::scanner::idleBudgetMs()))
    {
        worker.shouldExit.wait (-1);
        return 0;
    }

    // Legacy one-shot CLI for debugging.
    juce::AudioPluginFormatManager formats;
    juce::addDefaultFormatsToManager (formats);

    for (int i = 1; i < argc; ++i)
    {
        const juce::String path (juce::String::fromUTF8 (argv[i]));

        for (auto* format : formats.getFormats())
        {
            if (! format->fileMightContainThisPluginType (path))
                continue;

            juce::OwnedArray<juce::PluginDescription> types;
            format->findAllTypesForFile (types, path);

            for (auto* d : types)
            {
                if (auto xml = d->createXml())
                {
                    auto text = xml->toString();
                    text = text.replace ("\n", " ").replace ("\r", " ");
                    std::cout << "DESC\t" << text.toRawUTF8() << "\n";
                }
            }
        }
    }

    std::cout << "END" << std::endl;
    return 0;
}
