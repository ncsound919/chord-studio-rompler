#pragma once

#include <JuceHeader.h>
#include <functional>
#include <map>
#include <memory>

namespace cs
{
    // A top-level window hosting a hosted plugin's own editor (or a generic
    // parameter editor if the plugin provides no UI).
    class PluginWindow : public juce::DocumentWindow
    {
    public:
        PluginWindow (juce::AudioProcessor& processor, juce::String title);
        void closeButtonPressed() override;
        std::function<void()> onClose;
    };

    class PluginWindowManager
    {
    public:
        void showFor (const juce::String& key, juce::AudioProcessor* processor);
        void closeFor (const juce::String& key);
        void closeAll();
        bool isOpen (const juce::String& key) const;

    private:
        std::map<juce::String, std::unique_ptr<PluginWindow>> windows;
    };
}
