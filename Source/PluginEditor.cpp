#include "PluginEditor.h"

#include <RomplerWeb.h>

#include <cstring>

namespace romp
{
    RomplerAudioProcessorEditor::RomplerAudioProcessorEditor (RomplerAudioProcessor& p)
        : AudioProcessorEditor (&p), processor (p)
    {
        setResizable (true, true);
        // Protocol scale contract: standard 1320x780, compact 1120x660.
        setResizeLimits (1120, 660, 1600, 1000);
        setSize (1320, 780);

        auto opts = buildWebOptions();

        // JUCE silently falls back to a legacy backend if the requested one is
        // unavailable; check explicitly and show a real message rather than a
        // blank/broken editor (e.g. missing WebView2 runtime).
        if (juce::WebBrowserComponent::areOptionsSupported (opts))
        {
            webView = std::make_unique<juce::WebBrowserComponent> (opts);
            addAndMakeVisible (*webView);
            webView->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
        }
        else
        {
            fallback = std::make_unique<juce::Label>();
            fallback->setJustificationType (juce::Justification::centred);
            fallback->setColour (juce::Label::textColourId, juce::Colour (0xfff1eee7));
            fallback->setText ("Chord Studio Rompler needs the Microsoft Edge WebView2 Runtime.\n"
                               "Install it from https://go.microsoft.com/fwlink/p/?LinkId=2124703 "
                               "and reopen the plugin.",
                               juce::dontSendNotification);
            addAndMakeVisible (*fallback);
        }
    }
    RomplerAudioProcessorEditor::~RomplerAudioProcessorEditor()
    {
        chooser.reset();
    }

    void RomplerAudioProcessorEditor::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colour (0xff0e0e11));
    }

    void RomplerAudioProcessorEditor::resized()
    {
        if (webView != nullptr)
            webView->setBounds (getLocalBounds());

        if (fallback != nullptr)
            fallback->setBounds (getLocalBounds().reduced (24));
    }

    juce::String RomplerAudioProcessorEditor::mimeFor (const juce::String& name)
    {
        const auto ext = name.fromLastOccurrenceOf (".", false, false).toLowerCase();

        if (ext == "html" || ext == "htm") return "text/html";
        if (ext == "js"  || ext == "mjs")  return "text/javascript";
        if (ext == "css")                  return "text/css";
        if (ext == "json")                 return "application/json";
        if (ext == "svg")                  return "image/svg+xml";
        if (ext == "png")                  return "image/png";
        if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
        if (ext == "woff2")                return "font/woff2";
        if (ext == "wasm")                 return "application/wasm";

        return "application/octet-stream";
    }

    std::optional<juce::WebBrowserComponent::Resource>
    RomplerAudioProcessorEditor::getWebResource (const juce::String& path)
    {
        auto name = path;

        if (name.isEmpty() || name == "/")
            name = "index.html";
        else
            name = name.fromLastOccurrenceOf ("/", false, false);

        for (int i = 0; i < RomplerWeb::namedResourceListSize; ++i)
        {
            if (juce::String (RomplerWeb::originalFilenames[i]).equalsIgnoreCase (name))
            {
                int size = 0;
                const char* data = RomplerWeb::getNamedResource (RomplerWeb::namedResourceList[i], size);

                if (data == nullptr)
                    break;

                std::vector<std::byte> bytes ((size_t) size);
                std::memcpy (bytes.data(), data, (size_t) size);

                return juce::WebBrowserComponent::Resource { std::move (bytes), mimeFor (name) };
            }
        }

        return std::nullopt;
    }

    void RomplerAudioProcessorEditor::openFolderChooser (juce::WebBrowserComponent::NativeFunctionCompletion done)
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a sample folder", juce::File{}, "*");

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [this, done] (const juce::FileChooser& fc)
                              {
                                  const auto result = fc.getResult();

                                  if (result.isDirectory())
                                      processor.loadFolder (result);

                                  done (processor.buildUiState());
                              });
    }

    juce::WebBrowserComponent::Options RomplerAudioProcessorEditor::buildWebOptions()
    {
        using Options    = juce::WebBrowserComponent::Options;
        using Args       = juce::Array<juce::var>;
        using Completion = juce::WebBrowserComponent::NativeFunctionCompletion;

        auto opts = Options {}
                        .withNativeIntegrationEnabled()
                        // Without this, JUCE blanks the page when the editor is
                        // hidden (FL Studio and others then show a white panel).
                        .withKeepPageLoadedWhenBrowserIsHidden()
                        .withResourceProvider ([this] (const juce::String& path)
                                               { return getWebResource (path); });

#if JUCE_WINDOWS
        auto webviewOpts = Options::WinWebView2 {}
                               .withBackgroundColour (juce::Colour (0xff0e0f11))
                               .withBuiltInErrorPageDisabled()
                               .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                        .getChildFile ("ChordStudioRomplerWebView"));

        opts = opts.withBackend (Options::Backend::webview2)
                   .withWinWebView2Options (webviewOpts);
#endif

        opts = opts
                   .withNativeFunction ("getState", [this] (const Args&, Completion done)
                                        { done (processor.buildUiState()); })
                   .withNativeFunction ("openFolder", [this] (const Args&, Completion done)
                                        { openFolderChooser (done); })
                   .withNativeFunction ("setParam", [this] (const Args& a, Completion done)
                                        {
                                            if (a.size() >= 2)
                                                if (auto* param = processor.apvts.getParameter (a[0].toString()))
                                                    param->setValueNotifyingHost ((float) (double) a[1]);

                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("selectSample", [this] (const Args& a, Completion done)
                                        {
                                            processor.selectBrowserSample (a.isEmpty() ? 0 : (int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("nextSample", [this] (const Args&, Completion done)
                                        {
                                            processor.stepBrowserSample (1);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("prevSample", [this] (const Args&, Completion done)
                                        {
                                            processor.stepBrowserSample (-1);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChord", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().fromVar (a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordStep", [this] (const Args& a, Completion done)
                                        {
                                            if (a.size() >= 2 && a[1].isObject())
                                            {
                                                const int index = (int) a[0];
                                                auto* o = a[1].getDynamicObject();
                                                if (o != nullptr)
                                                {
                                                    auto snap = processor.getChordProgression().getSnapshot();
                                                    if (index >= 0 && index < romp::kChordSteps)
                                                    {
                                                        auto step = snap.steps[(size_t) index];
                                                        if (o->hasProperty ("root")) step.root = ((int) o->getProperty ("root") % 12 + 12) % 12;
                                                        if (o->hasProperty ("quality")) step.quality = juce::jlimit (0, (int) romp::chordQualities().size() - 1, (int) o->getProperty ("quality"));
                                                        if (o->hasProperty ("octave")) step.octave = juce::jlimit (1, 6, (int) o->getProperty ("octave"));
                                                        if (o->hasProperty ("inversion")) step.inversion = juce::jlimit (0, 3, (int) o->getProperty ("inversion"));
                                                        if (o->hasProperty ("enabled")) step.enabled = (bool) o->getProperty ("enabled");
                                                        processor.getChordProgression().setStep (index, step);
                                                    }
                                                }
                                            }
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("triggerChordStep", [this] (const Args& a, Completion done)
                                        {
                                            const int index = a.size() > 0 ? (int) a[0] : 0;
                                            const float vel = a.size() > 1 ? (float) (double) a[1] : 0.8f;
                                            const bool on = a.size() > 2 ? (bool) a[2] : true;
                                            processor.getChordProgression().triggerStep (index, vel, on);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordEnabled", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setEnabled ((bool) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordMode", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setMode ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordLength", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setLength ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordRate", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setRateIndex ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordInputMode", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setInputMode ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordKey", [this] (const Args& a, Completion done)
                                        {
                                            if (a.size() >= 2)
                                            {
                                                processor.getChordProgression().setKeyRoot ((int) a[0]);
                                                processor.getChordProgression().setKeyScale ((int) a[1]);
                                            }
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordStyle", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setStyleIndex ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordSeed", [this] (const Args& a, Completion done)
                                        {
                                            if (! a.isEmpty())
                                                processor.getChordProgression().setGenSeed ((int) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("generateChordProgression", [this] (const Args& a, Completion done)
                                        {
                                            auto& chord = processor.getChordProgression();
                                            auto snap = chord.getSnapshot();
                                            const int style = a.size() > 0 ? (int) a[0] : snap.styleIndex;
                                            const int keyRoot = a.size() > 1 ? (int) a[1] : snap.keyRoot;
                                            const int keyScale = a.size() > 2 ? (int) a[2] : snap.keyScale;
                                            const int seed = a.size() > 3 ? (int) a[3] : snap.genSeed;
                                            const int length = a.size() > 4 ? (int) a[4] : snap.length;
                                            chord.generateProgression (style, keyRoot, keyScale, seed, length);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("randomizeChordProgression", [this] (const Args& a, Completion done)
                                        {
                                            const float amount = a.size() > 0 ? (float) (double) a[0] : 0.5f;
                                            const bool keepKey = a.size() > 1 ? (bool) a[1] : true;
                                            const int seed = a.size() > 2 ? (int) a[2] : juce::Random::getSystemRandom().nextInt (10000);
                                            processor.getChordProgression().randomizeProgression (amount, keepKey, seed);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setBandSettings", [this] (const Args& a, Completion done)
                                        {
                                            if (a.size() > 0) processor.setBandId (a[0].toString());
                                            if (a.size() > 1) processor.setBandRole (a[1].toString());
                                            if (a.size() > 2) processor.setBandInstrument (a[2].toString());
                                            if (a.size() > 3) processor.setBandFollow ((bool) a[3]);
                                            if (a.size() > 4) processor.setBandLeader ((bool) a[4]);
                                            processor.publishBandState();
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setBandLeader", [this] (const Args& a, Completion done)
                                        {
                                            processor.setBandLeader (a.isEmpty() ? true : (bool) a[0]);
                                            done (processor.buildUiState());
                                        })
                   .withNativeFunction ("setChordArticulation", [this] (const Args& a, Completion done)
                                        {
                                            auto& c = processor.getChordProgression();
                                            auto snap = c.getSnapshot();
                                            const float gate = a.size() > 0 ? (float) (double) a[0] : snap.gate;
                                            const int strum = a.size() > 1 ? (int) a[1] : snap.strumMs;
                                            const float hum = a.size() > 2 ? (float) (double) a[2] : snap.humanize;
                                            const int play = a.size() > 3 ? (int) a[3] : snap.playMode;
                                            const bool bass = a.size() > 4 ? (bool) a[4] : snap.bassSplit;
                                            const float swing = a.size() > 5 ? (float) (double) a[5] : snap.swing;
                                            const int curve = a.size() > 6 ? (int) a[6] : snap.velCurve;
                                            const int thum = a.size() > 7 ? (int) a[7] : snap.timingHumanizeMs;
                                            c.setArticulation (gate, strum, hum, play, bass, swing, curve, thum);
                                            done (processor.buildUiState());
                                        });

        return opts;
    }
}
