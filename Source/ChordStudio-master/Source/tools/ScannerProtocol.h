#pragma once

#include <JuceHeader.h>

// Coordinator/worker protocol shared by PluginHost (coordinator) and
// ChordStudioScanner (worker).
//
// The IPC itself is juce::ChildProcessCoordinator / juce::ChildProcessWorker,
// which ping each other on a dedicated thread: a crashed or hung worker is
// detected without a bespoke watchdog, and only that worker process is lost.
// This header defines the message payloads and the durable scan-result file.
namespace cs::scanner
{
    // Short, alphanumeric, no spaces. Identifies this coordinator/worker pair on
    // the command line so the scanner knows it was launched as a worker.
    inline constexpr const char* kWorkerId = "chordstudiopluginscan";

    // How long the worker may go without a ping before the coordinator treats it
    // as dead. Kept below the coordinator's own wait budget so the state is
    // reported as Crashed rather than a bare timeout.
    inline constexpr int kIdleBudgetMs = 150000;

    // Runtime override for tests: the hang fixture cannot wait 150 s for the
    // watchdog. Never set in production.
    inline int idleBudgetMs()
    {
        const auto override = juce::SystemStats::getEnvironmentVariable ("CHORDSTUDIO_SCANNER_IDLE_MS", {});
        const int ms = override.getIntValue();
        return ms > 0 ? ms : kIdleBudgetMs;
    }

    enum class ScanState { Ok, Crashed, Timeout, Fail };

    inline const char* scanStateName (ScanState state)
    {
        switch (state)
        {
            case ScanState::Ok:      return "Ok";
            case ScanState::Crashed: return "Crashed";
            case ScanState::Timeout: return "Timeout";
            case ScanState::Fail:    return "Fail";
        }

        return "Fail";
    }

    // --- messages -----------------------------------------------------------

    // Coordinator -> worker: absolute plugin file paths.
    //
    // Encoded as XML rather than newline-separated text: a plugin path is not
    // guaranteed to be newline-free on every platform, and a file whose name
    // contained a newline would otherwise be split into two bogus entries (or
    // drop the tail of the list). XML escaping carries any path intact.
    inline juce::MemoryBlock makeScanRequest (const juce::StringArray& files)
    {
        juce::XmlElement root ("SCAN");

        for (const auto& f : files)
            root.createNewChildElement ("file")->addTextElement (f);

        const auto text = root.toString();
        return juce::MemoryBlock (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    inline juce::StringArray parseScanRequest (const juce::MemoryBlock& mb)
    {
        juce::StringArray files;

        // Not a request at all (truncated pipe, version skew): refuse it
        // loudly rather than returning "no files", which the coordinator
        // would mistake for a clean, empty scan.
        if (mb.getSize() == 0 || mb.getData() == nullptr)
        {
            jassertfalse;
            return files;
        }

        const juce::String text (static_cast<const char*> (mb.getData()), (size_t) mb.getSize());

        if (auto xml = juce::parseXML (text))
            if (xml->hasTagName ("SCAN"))
                for (auto* e : xml->getChildWithTagNameIterator ("file"))
                    files.add (e->getAllSubText());

        return files;
    }

    // Worker -> coordinator: a LIST element holding PluginDescription XML.
    inline juce::MemoryBlock makeScanReply (const juce::OwnedArray<juce::PluginDescription>& types)
    {
        juce::XmlElement list ("LIST");

        for (const auto* d : types)
            if (d != nullptr)
                if (auto xml = d->createXml())
                    list.addChildElement (xml.release());

        const auto text = list.toString();
        return juce::MemoryBlock (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    inline juce::OwnedArray<juce::PluginDescription> parseScanReply (const juce::MemoryBlock& mb)
    {
        juce::OwnedArray<juce::PluginDescription> out;

        const juce::String text (static_cast<const char*> (mb.getData()), mb.getSize());

        if (auto xml = juce::parseXML (text))
        {
            if (xml->hasTagName ("LIST"))
            {
                for (int i = 0; i < xml->getNumChildElements(); ++i)
                {
                    auto* d = new juce::PluginDescription();
                    d->loadFromXml (*xml->getChildElement (i));
                    out.add (d);
                }
            }
        }

        return out;
    }

    // --- durable result file ------------------------------------------------

    inline juce::File scanResultFile (const juce::PropertiesFile* properties)
    {
        if (properties == nullptr)
            return {};

        return properties->getFile().getSiblingFile ("ChordStudioScanResult.xml");
    }

    inline void writeScanResultFile (const juce::File& file, ScanState state,
                                     const juce::OwnedArray<juce::PluginDescription>& types,
                                     const juce::StringArray& failed)
    {
        if (file == juce::File())
            return;

        juce::XmlElement root ("ScanResult");
        root.setAttribute ("state", scanStateName (state));
        root.setAttribute ("plugins", types.size());
        root.setAttribute ("failed", failed.size());
        root.setAttribute ("timestamp", (double) juce::Time::currentTimeMillis());

        for (const auto* d : types)
            if (d != nullptr)
                if (auto xml = d->createXml())
                    root.addChildElement (xml.release());

        for (const auto& f : failed)
            root.createNewChildElement ("Failed")->setAttribute ("file", f);

        file.getParentDirectory().createDirectory();
        root.writeTo (file);
    }

    inline void writeScanResultFile (const juce::File& file, ScanState state,
                                     const juce::Array<juce::PluginDescription>& types,
                                     const juce::StringArray& failed)
    {
        if (file == juce::File())
            return;

        juce::XmlElement root ("ScanResult");
        root.setAttribute ("state", scanStateName (state));
        root.setAttribute ("plugins", types.size());
        root.setAttribute ("failed", failed.size());
        root.setAttribute ("timestamp", (double) juce::Time::currentTimeMillis());

        for (const auto& d : types)
            if (auto xml = d.createXml())
                root.addChildElement (xml.release());

        for (const auto& f : failed)
            root.createNewChildElement ("Failed")->setAttribute ("file", f);

        file.getParentDirectory().createDirectory();
        root.writeTo (file);
    }
}
