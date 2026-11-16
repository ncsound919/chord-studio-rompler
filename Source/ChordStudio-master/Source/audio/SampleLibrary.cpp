#include "SampleLibrary.h"

namespace cs
{
    juce::File SampleLibrary::settingsFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("ChordStudio")
                   .getChildFile ("sample-folders.txt");
    }

    bool SampleLibrary::isAudioFile (const juce::File& file)
    {
        static const char* extensions[] = { "wav", "aif", "aiff", "flac", "ogg", "mp3" };

        for (const auto* ext : extensions)
            if (file.hasFileExtension (ext))
                return true;

        return false;
    }

    void SampleLibrary::load()
    {
        folders.clear();

        const auto file = settingsFile();

        if (! file.existsAsFile())
            return;

        for (const auto& line : juce::StringArray::fromLines (file.loadFileAsString()))
        {
            const auto path = line.trim();

            if (path.isEmpty())
                continue;

            const juce::File folder (path);

            if (folder.isDirectory())
                folders.push_back (folder);
        }
    }

    void SampleLibrary::save() const
    {
        const auto file = settingsFile();
        file.getParentDirectory().createDirectory();

        juce::StringArray lines;

        for (const auto& folder : folders)
            lines.add (folder.getFullPathName());

        file.replaceWithText (lines.joinIntoString ("\n"));
    }

    juce::String SampleLibrary::folderPath (int index) const
    {
        if (index < 0 || index >= (int) folders.size())
            return {};

        return folders[(size_t) index].getFullPathName();
    }

    void SampleLibrary::addFolder (const juce::File& folder)
    {
        if (! folder.isDirectory())
            return;

        for (const auto& existing : folders)
            if (existing == folder)
                return;

        folders.push_back (folder);
        save();
    }

    void SampleLibrary::removeFolder (int index)
    {
        if (index < 0 || index >= (int) folders.size())
            return;

        folders.erase (folders.begin() + index);
        save();
    }

    std::vector<juce::File> SampleLibrary::listAudioFiles (int folderIndex) const
    {
        std::vector<juce::File> files;

        if (folderIndex < 0 || folderIndex >= (int) folders.size())
            return files;

        for (const auto& entry : juce::RangedDirectoryIterator (folders[(size_t) folderIndex],
                                                                true, "*", juce::File::findFiles))
            if (isAudioFile (entry.getFile()))
                files.push_back (entry.getFile());

        std::sort (files.begin(), files.end(),
                   [] (const juce::File& a, const juce::File& b)
                   { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });

        return files;
    }

    juce::File SampleLibrary::resolveByName (const juce::String& name) const
    {
        if (name.isEmpty())
            return {};

        for (const auto& folder : folders)
        {
            if (! folder.isDirectory())
                continue;

            for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*",
                                                                    juce::File::findFiles))
            {
                const auto file = entry.getFile();

                if (! isAudioFile (file))
                    continue;

                if (file.getFileName().equalsIgnoreCase (name)
                    || file.getFileNameWithoutExtension().equalsIgnoreCase (name))
                    return file;
            }
        }

        return {};
    }
}
