#include "PluginWindow.h"

namespace cs
{
    PluginWindow::PluginWindow (juce::AudioProcessor& processor, juce::String title)
        : DocumentWindow (title, juce::Colours::black, DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);

        juce::AudioProcessorEditor* editor = processor.createEditorAndMakeActive();

        if (editor == nullptr)
            editor = new juce::GenericAudioProcessorEditor (processor);

        setContentOwned (editor, true);
        setResizable (true, true);
        setResizeLimits (320, 220, 2400, 1600);
        centreWithSize (juce::jmax (getWidth(), 480), juce::jmax (getHeight(), 320));
        setVisible (true);
        toFront (true);
    }

    void PluginWindow::closeButtonPressed()
    {
        if (onClose)
            onClose();
    }

    void PluginWindowManager::showFor (const juce::String& key, juce::AudioProcessor* processor)
    {
        if (processor == nullptr)
            return;

        closeFor (key);

        auto window = std::make_unique<PluginWindow> (*processor, processor->getName());
        window->onClose = [this, key]
        {
            juce::MessageManager::callAsync ([this, key] { closeFor (key); });
        };

        windows[key] = std::move (window);
    }

    void PluginWindowManager::closeFor (const juce::String& key)
    {
        windows.erase (key);
    }

    void PluginWindowManager::closeAll()
    {
        windows.clear();
    }

    bool PluginWindowManager::isOpen (const juce::String& key) const
    {
        return windows.find (key) != windows.end();
    }
}
