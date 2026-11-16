#include "PluginHost.h"

namespace cs
{
    namespace
    {
        // Coordinator side of the out-of-process scan. The JUCE base owns the
        // connection and the heartbeat; we collect the worker's reply and expose
        // a waitable "finished" event plus a reply-vs-crash flag.
        class ScanCoordinator final : public juce::ChildProcessCoordinator
        {
        public:
            void handleMessageFromWorker (const juce::MemoryBlock& mb) override
            {
                auto parsed = scanner::parseScanReply (mb);

                const juce::ScopedLock sl (lock);

                for (auto* d : parsed)
                    types.add (d);

                parsed.clear (false); // ownership moved into `types`
                gotReply = true;
                finished.signal();
            }

            void handleConnectionLost() override { finished.signal(); }

            juce::OwnedArray<juce::PluginDescription> types;
            juce::CriticalSection lock;
            juce::WaitableEvent finished;
            bool gotReply = false;
        };
    }

    PluginHost::PluginHost (juce::AudioPluginFormatManager& formatsToUse,
                            juce::PropertiesFile* propertiesToUse)
        : formats (formatsToUse), properties (propertiesToUse)
    {
    }

    PluginHost::~PluginHost()
    {
        pool.removeAllJobs (true, 5000);
    }

    juce::AudioPluginFormat* PluginHost::findVst3Format() const
    {
        for (auto* f : formats.getFormats())
            if (f->getName().equalsIgnoreCase ("VST3"))
                return f;

        return nullptr;
    }

    juce::File PluginHost::deadMansPedalFile() const
    {
        if (properties != nullptr)
            return properties->getFile().getSiblingFile ("vst3DeadMansPedal.txt");

        return {};
    }

    void PluginHost::restore (const juce::String& propertyKey)
    {
        if (properties == nullptr)
            return;

        const auto xmlText = properties->getValue (propertyKey);

        if (xmlText.isEmpty())
            return;

        if (auto xml = juce::parseXML (xmlText))
        {
            const juce::ScopedLock sl (knownListLock);
            knownList.recreateFromXml (*xml);
        }
    }

    void PluginHost::persist (const juce::String& propertyKey) const
    {
        if (properties == nullptr)
            return;

        // Snapshot under the lock, then write outside it: saveIfNeeded() is file
        // I/O and must not block the message thread's catalogue reads.
        std::unique_ptr<juce::XmlElement> xml;

        {
            const juce::ScopedLock sl (knownListLock);
            xml = knownList.createXml();
        }

        if (xml != nullptr)
        {
            properties->setValue (propertyKey, xml->toString());
            properties->saveIfNeeded();
        }
    }

    juce::File PluginHost::scannerExecutable() const
    {
        const auto override = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_SCANNER", {});

        if (override.isNotEmpty())
        {
            const juce::File f (override);

            if (f.existsAsFile())
                return f;
        }

        // The scanner has no extension outside Windows. Hard-coding ".exe" meant
        // any non-Windows build silently fell back to the legacy in-process
        // scan -- losing the crash isolation the out-of-process scanner exists
        // for, and never writing ChordStudioScanResult.xml -- with no error
        // anywhere. Windows-only shipping does not make a silent fallback safe.
       #if JUCE_WINDOWS
        const juce::String scannerName ("ChordStudioScanner.exe");
       #else
        const juce::String scannerName ("ChordStudioScanner");
       #endif

        return juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                   .getSiblingFile (scannerName);
    }

    PluginHost::ScanBatchResult PluginHost::runScannerBatch (const juce::File& executable,
                                                             const juce::StringArray& files)
    {
        ScanBatchResult result;

        if (! executable.existsAsFile() || files.isEmpty())
            return result;

        // The coordinator's own wait budget must exceed the heartbeat budget, so
        // a dead worker is reported as Crashed (fast) rather than as a Timeout.
        // idleBudgetMs() honours the test override.
        const int kScannerWaitMs = scanner::idleBudgetMs() + 30000;

        ScanCoordinator coordinator;

        if (! coordinator.launchWorkerProcess (executable, scanner::kWorkerId,
                                               scanner::idleBudgetMs(), 0))
            return result; // Fail

        if (! coordinator.sendMessageToWorker (scanner::makeScanRequest (files)))
            return result; // Fail

        if (! coordinator.finished.wait (kScannerWaitMs))
        {
            coordinator.killWorkerProcess();
            result.state = scanner::ScanState::Timeout;
            return result;
        }

        {
            const juce::ScopedLock sl (coordinator.lock);

            if (! coordinator.gotReply)
            {
                // The worker disconnected before replying: a plugin crashed it.
                result.state = scanner::ScanState::Crashed;
                return result;
            }

            for (auto* d : coordinator.types)
                result.types.add (d);

            coordinator.types.clear (false);
        }

        result.state = scanner::ScanState::Ok;
        return result;
    }

    void PluginHost::scanVst3Async (ScanProgress onProgress)
    {
        if (scanning.exchange (true))
            return;

        pool.addJob ([this, onProgress] { scanVst3WithSubprocess (true, onProgress); scanning = false; });
    }

    void PluginHost::scanVst3Blocking (ScanProgress onProgress)
    {
        scanVst3WithSubprocess (false, onProgress);
    }

    void PluginHost::scanVst3WithSubprocess (bool postProgressToMessageThread, ScanProgress onProgress)
    {
        const auto report = [postProgressToMessageThread, onProgress] (const juce::String& name,
                                                                      float progress, bool finished)
        {
            if (! onProgress)
                return;

            if (postProgressToMessageThread)
                juce::MessageManager::callAsync ([onProgress, name, progress, finished]
                                                 { onProgress (name, progress, finished); });
            else
                onProgress (name, progress, finished);
        };

        auto* format = findVst3Format();

        if (format == nullptr)
        {
            report ("VST3 format unavailable", 1.0f, true);
            return;
        }

        const auto executable = scannerExecutable();
        const auto scanRoots = scanRootsOverride.getNumPaths() > 0
                                   ? scanRootsOverride
                                   : format->getDefaultLocationsToSearch();

        if (! executable.existsAsFile())
        {
            // In-process fallback (legacy). Uses the dead-man's-pedal file.
            // Say so: a fallback that happens silently is how a missing scanner
            // binary turns into "crash isolation quietly stopped working".
            DBG ("PluginHost: scanner not found at " << executable.getFullPathName()
                     << " -- falling back to the in-process scan (no crash isolation).");
            report ("Plugin scanner not found - scanning in-process (no crash isolation)", 0.0f, false);
            juce::PluginDirectoryScanner scanner (knownList, *format, scanRoots,
                                                  true, deadMansPedalFile(), true);
            juce::String scanned;

            // The scanner mutates knownList inside scanNextFile; hold the lock
            // per file so a concurrent catalogue read on the message thread
            // never overlaps a write.
            for (;;)
            {
                bool more = false;

                {
                    const juce::ScopedLock sl (knownListLock);
                    more = scanner.scanNextFile (true, scanned);
                }

                if (! more)
                    break;

                report (scanned, scanner.getProgress(), false);
            }

            persist ("pluginCatalog");
            report ({}, 1.0f, true);
            return;
        }

        auto identifiers = format->searchPathsForPlugins (scanRoots, true, true);

        juce::StringArray knownFiles;
        juce::StringArray blacklist;

        {
            const juce::ScopedLock sl (knownListLock);

            for (const auto& t : knownList.getTypes())
                knownFiles.add (t.fileOrIdentifier);

            blacklist = knownList.getBlacklistedFiles();
        }

        juce::StringArray pending;

        for (const auto& id : identifiers)
            if (! knownFiles.contains (id) && ! blacklist.contains (id))
                pending.add (id);

        const int total = pending.size();
        const int batchSize = 8;
        juce::StringArray failed;
        scanner::ScanState overall = scanner::ScanState::Ok;

        for (int i = 0; i < pending.size();)
        {
            const int n = juce::jmin (batchSize, pending.size() - i);
            juce::StringArray batch;

            for (int k = 0; k < n; ++k)
                batch.add (pending[i + k]);

            const auto result = runScannerBatch (executable, batch);

            if (result.ok())
            {
                const juce::ScopedLock sl (knownListLock);

                for (auto* d : result.types)
                    knownList.addType (*d);
            }
            else
            {
                // A plugin in this batch crashed or hung the scanner process.
                // Re-run one at a time to identify and blacklist the offender(s).
                overall = result.state;

                for (int k = 0; k < n; ++k)
                {
                    juce::StringArray one;
                    one.add (batch[k]);
                    const auto single = runScannerBatch (executable, one);

                    const juce::ScopedLock sl (knownListLock);

                    if (single.ok())
                        for (auto* d : single.types)
                            knownList.addType (*d);
                    else
                    {
                        knownList.addToBlacklist (batch[k]);
                        failed.add (batch[k]);
                    }
                }
            }

            i += n;
            const float progress = total > 0 ? (float) i / (float) total : 1.0f;
            report (batch[0], progress, false);
        }

        persist ("pluginCatalog");

        juce::Array<juce::PluginDescription> scannedTypes;

        {
            const juce::ScopedLock sl (knownListLock);
            scannedTypes = knownList.getTypes();
        }

        scanner::writeScanResultFile (scanner::scanResultFile (properties), overall,
                                      scannedTypes, failed);
        report ({}, 1.0f, true);
    }

    juce::Array<juce::PluginDescription> PluginHost::getTypesSnapshot() const
    {
        const juce::ScopedLock sl (knownListLock);
        return knownList.getTypes();
    }

    int PluginHost::getNumTypes() const
    {
        const juce::ScopedLock sl (knownListLock);
        return knownList.getNumTypes();
    }

    juce::StringArray PluginHost::getBlacklistedFiles() const
    {
        const juce::ScopedLock sl (knownListLock);
        return knownList.getBlacklistedFiles();
    }

    bool PluginHost::addTypeToCatalogue (const juce::PluginDescription& desc)
    {
        const juce::ScopedLock sl (knownListLock);
        return knownList.addType (desc);
    }

    void PluginHost::clearCatalogue()
    {
        const juce::ScopedLock sl (knownListLock);
        knownList.clear();
    }

    juce::var PluginHost::catalogToVar() const
    {
        const auto types = getTypesSnapshot();

        juce::Array<juce::var> arr;

        for (const auto& t : types)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", t.createIdentifierString());
            o->setProperty ("name", t.name);
            o->setProperty ("vendor", t.manufacturerName);
            o->setProperty ("category", t.category);
            o->setProperty ("isInstrument", t.isInstrument);
            o->setProperty ("format", t.pluginFormatName);
            o->setProperty ("file", t.fileOrIdentifier);
            arr.add (juce::var (o));
        }

        auto* root = new juce::DynamicObject();
        root->setProperty ("scanning", scanning.load());
        root->setProperty ("count", types.size());
        root->setProperty ("plugins", juce::var (arr));
        return juce::var (root);
    }

    void PluginHost::addTypesFromFile (const juce::File& file)
    {
        for (auto* format : formats.getFormats())
        {
            if (! format->fileMightContainThisPluginType (file.getFullPathName()))
                continue;

            juce::OwnedArray<juce::PluginDescription> types;
            format->findAllTypesForFile (types, file.getFullPathName());

            const juce::ScopedLock sl (knownListLock);

            for (auto* d : types)
                knownList.addType (*d);
        }
    }

    std::optional<juce::PluginDescription> PluginHost::findByID (const juce::String& identifier) const
    {
        // Snapshot under the lock, compare outside it: createIdentifierString
        // allocates per entry and must not keep the scan thread waiting.
        for (const auto& t : getTypesSnapshot())
            if (t.createIdentifierString() == identifier)
                return t;

        return std::nullopt;
    }

    void PluginHost::instantiateAsync (const juce::String& identifier, double sampleRate, int blockSize,
                                       InstantiateDone done)
    {
        const auto found = findByID (identifier);

        if (! found.has_value())
        {
            if (done)
                done (nullptr, {}, "Plugin not found in catalogue: " + identifier);

            return;
        }

        const auto desc = *found;

        try
        {
            formats.createPluginInstanceAsync (
                desc, sampleRate, blockSize,
                [desc, done] (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
                {
                    if (done)
                    {
                        try
                        {
                            done (std::shared_ptr<juce::AudioPluginInstance> (std::move (instance)), desc, error);
                        }
                        catch (...)
                        {
                            // A throwing continuation (e.g. restoring a state
                            // blob in third-party plugin code) must not unwind
                            // into JUCE's message loop.
                        }
                    }
                });
        }
        catch (const std::exception& e)
        {
            if (done)
                done (nullptr, desc, "Plugin instantiation failed: " + juce::String (e.what()));
        }
        catch (...)
        {
            if (done)
                done (nullptr, desc, "Plugin instantiation failed");
        }
    }
}
