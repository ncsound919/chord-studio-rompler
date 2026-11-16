#pragma once

#include <JuceHeader.h>
#include <vector>

namespace cs
{
    // Indexes user sample folders so kit imports can resolve sample names to
    // files, the way MPC's browser resolves content. References paths only.
    class SampleLibrary
    {
    public:
        void load();
        void save() const;

        int numFolders() const { return (int) folders.size(); }
        juce::String folderPath (int index) const;

        void addFolder (const juce::File& folder);
        void removeFolder (int index);

        std::vector<juce::File> listAudioFiles (int folderIndex) const;

        // Case-insensitive match on base name or filename across all folders.
        juce::File resolveByName (const juce::String& name) const;

        static bool isAudioFile (const juce::File& file);

    private:
        static juce::File settingsFile();

        std::vector<juce::File> folders;
    };
}
