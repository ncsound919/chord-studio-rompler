#include <JuceHeader.h>
#include "MainComponent.h"
#include "CrashHandler.h"

class ChordStudioApplication : public juce::JUCEApplication
{
public:
    ChordStudioApplication() = default;

    const juce::String getApplicationName() override    { return "Chord Studio"; }
    const juce::String getApplicationVersion() override { return ProjectInfo::versionString; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String&) override
    {
        cs::installCrashHandler();
        mainWindow = std::make_unique<MainWindow> (getApplicationName());
    }

    void shutdown() override
    {
        mainWindow = nullptr;
    }

    void systemRequestedQuit() override
    {
        // Unsaved work gets a Save / Don't Save / Cancel prompt; closing used
        // to discard the session silently.
        if (mainWindow != nullptr)
            if (auto* main = dynamic_cast<MainComponent*> (mainWindow->getContentComponent()))
            {
                main->confirmQuit ([] { juce::JUCEApplication::getInstance()->quit(); });
                return;
            }

        quit();
    }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, juce::Colours::black, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (960, 600, 4000, 3000);

            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto physical = display != nullptr ? display->physicalBounds
                                                     : juce::Rectangle<int> (0, 0, 1280, 800);
            const double scale = display != nullptr && display->scale > 0.0 ? display->scale : 1.0;

            const int logicalW = juce::roundToInt ((double) physical.getWidth()  / scale);
            const int logicalH = juce::roundToInt ((double) physical.getHeight() / scale);

            const int w = juce::jmin (1280, logicalW - 60);
            const int h = juce::jmin (820,  logicalH - 120);

            centreWithSize (juce::jmax (960, w), juce::jmax (600, h));
            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (ChordStudioApplication)
