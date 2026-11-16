#pragma once

#include <JuceHeader.h>
#include "tools/ScannerProtocol.h"
#include <atomic>
#include <functional>
#include <optional>

namespace cs
{
    // Owns the scanned plugin catalogue (KnownPluginList), runs background VST3
    // scans, and instantiates plugins asynchronously off the message thread.
    //
    // Crash isolation: scanning uses JUCE's dead-man's-pedal file, so a plugin
    // that hard-crashes the process during scanning is blacklisted on the next
    // launch instead of being retried forever. Plugins are HOSTED in-process
    // (true out-of-process hosting is not implemented).
    class PluginHost
    {
    public:
        PluginHost (juce::AudioPluginFormatManager& formatsToUse,
                    juce::PropertiesFile* propertiesToUse);
        ~PluginHost();

        // Locked catalogue access. KnownPluginList is not thread-safe and the
        // scan mutates it on a worker thread, so every access goes through
        // knownListLock. The list itself is deliberately not exposed: a raw
        // reference would let a reader bypass the lock and race the scan.
        juce::Array<juce::PluginDescription> getTypesSnapshot() const;
        int getNumTypes() const;
        juce::StringArray getBlacklistedFiles() const;
        bool addTypeToCatalogue (const juce::PluginDescription& desc);
        void clearCatalogue();

        void restore (const juce::String& propertyKey);
        void persist (const juce::String& propertyKey) const;

        using ScanProgress = std::function<void (const juce::String& currentFile,
                                                 float progress, bool finished)>;
        void scanVst3Async (ScanProgress onProgress);
        // Blocking variant for headless tools/tests. Returns when the scan ends.
        void scanVst3Blocking (ScanProgress onProgress = {});
        bool isScanning() const { return scanning.load(); }

        juce::var catalogToVar() const;
        // Returns a copy: KnownPluginList::getTypes() hands back a temporary
        // array, so a pointer into it would dangle at the call site.
        std::optional<juce::PluginDescription> findByID (const juce::String& identifier) const;

        // Tooling/test helper: add every plugin type contained in one file to
        // the catalogue without a full directory scan.
        void addTypesFromFile (const juce::File& file);

        // Test/tooling seam: run scans against these roots instead of the
        // format's default locations. Empty (the default) uses the real paths.
        void setScanRootsOverride (juce::FileSearchPath roots)
        {
            scanRootsOverride = std::move (roots);
        }

        using InstantiateDone = std::function<void (std::shared_ptr<juce::AudioPluginInstance>,
                                                    juce::PluginDescription, juce::String)>;
        void instantiateAsync (const juce::String& identifier, double sampleRate, int blockSize,
                               InstantiateDone done);

    private:
        juce::AudioPluginFormat* findVst3Format() const;
        juce::File deadMansPedalFile() const;

        // Out-of-process scan (the recommended mode). Falls back to an in-process
        // scan if the scanner executable is not present.
        struct ScanBatchResult
        {
            scanner::ScanState state = scanner::ScanState::Fail;
            juce::OwnedArray<juce::PluginDescription> types;

            bool ok() const { return state == scanner::ScanState::Ok; }
        };

        juce::File scannerExecutable() const;
        ScanBatchResult runScannerBatch (const juce::File& executable,
                                         const juce::StringArray& files);
        void scanVst3WithSubprocess (bool postProgressToMessageThread, ScanProgress onProgress);

        juce::AudioPluginFormatManager& formats;
        juce::PropertiesFile* properties;
        juce::KnownPluginList knownList;
        // The scan runs on the ThreadPool thread and mutates knownList while the
        // message thread reads it (catalogToVar / findByID) and builds its JSON
        // catalogue. KnownPluginList is not thread-safe, so every access goes
        // through this lock.
        mutable juce::CriticalSection knownListLock;
        juce::FileSearchPath scanRootsOverride;
        std::atomic<bool> scanning { false };
        juce::ThreadPool pool { 1 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginHost)
    };
}
