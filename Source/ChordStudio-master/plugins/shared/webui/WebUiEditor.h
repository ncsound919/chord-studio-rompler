#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <cstring>
#include <functional>
#include <optional>
#include <vector>

namespace csweb
{
    inline juce::var paramsToVar (juce::AudioProcessorValueTreeState& apvts)
    {
        auto* obj = new juce::DynamicObject();

        for (auto* param : apvts.processor.getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
                if (auto* value = apvts.getRawParameterValue (rp->paramID))
                    obj->setProperty (rp->paramID, value->load());

        return juce::var (obj);
    }

    inline juce::var paramMeta (juce::AudioProcessorValueTreeState& apvts)
    {
        juce::Array<juce::var> list;

        for (auto* param : apvts.processor.getParameters())
        {
            auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param);
            if (rp == nullptr)
                continue;

            auto* obj = new juce::DynamicObject();
            const auto& range = rp->getNormalisableRange();

            obj->setProperty ("id", rp->paramID);
            obj->setProperty ("name", rp->getName (64));
            obj->setProperty ("min", range.start);
            obj->setProperty ("max", range.end);
            obj->setProperty ("def", rp->convertFrom0to1 (rp->getDefaultValue()));
            obj->setProperty ("step", range.interval);
            obj->setProperty ("type", "float");

            if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
            {
                juce::Array<juce::var> choices;
                for (const auto& text : choice->choices)
                    choices.add (text);

                obj->setProperty ("type", "choice");
                obj->setProperty ("choices", choices);
            }
            else if (dynamic_cast<juce::AudioParameterBool*> (param) != nullptr)
            {
                obj->setProperty ("type", "bool");
            }

            list.add (juce::var (obj));
        }

        return juce::var (list);
    }

    inline juce::String mimeFor (const juce::String& path)
    {
        if (path.endsWithIgnoreCase (".html")) return "text/html";
        if (path.endsWithIgnoreCase (".js"))   return "text/javascript";
        if (path.endsWithIgnoreCase (".css"))  return "text/css";
        if (path.endsWithIgnoreCase (".json")) return "application/json";
        if (path.endsWithIgnoreCase (".svg"))  return "image/svg+xml";
        if (path.endsWithIgnoreCase (".png"))  return "image/png";
        if (path.endsWithIgnoreCase (".jpg"))  return "image/jpeg";
        if (path.endsWithIgnoreCase (".woff2")) return "font/woff2";
        return "application/octet-stream";
    }

    template <typename GetResource, typename Names, typename Originals>
    inline std::optional<juce::WebBrowserComponent::Resource>
    findResource (const juce::String& path,
                  Names names,
                  Originals originals,
                  int count,
                  GetResource getResource)
    {
        juce::String rel = path == "/" ? juce::String ("index.html")
                                       : path.fromFirstOccurrenceOf ("/", false, false);
        rel = rel.upToFirstOccurrenceOf ("?", false, false);

        for (int i = 0; i < count; ++i)
        {
            juce::String original (originals[i]);
            original = original.replaceCharacter ('\\', '/');

            if (original.endsWithIgnoreCase ("/" + rel) || original.equalsIgnoreCase (rel))
            {
                int size = 0;
                const char* data = getResource (names[i], size);

                if (data == nullptr || size <= 0)
                    return std::nullopt;

                std::vector<std::byte> bytes ((size_t) size);
                std::memcpy (bytes.data(), data, (size_t) size);
                return juce::WebBrowserComponent::Resource { std::move (bytes), mimeFor (rel) };
            }
        }

        return std::nullopt;
    }

    class WebUiEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
    {
    public:
        using StateBuilder = std::function<juce::var()>;
        using CommandHandler = std::function<juce::var (const juce::String&, const juce::Array<juce::var>&)>;
        using ResourceProvider = std::function<std::optional<juce::WebBrowserComponent::Resource> (const juce::String&)>;

        WebUiEditor (juce::AudioProcessor& processor,
                     juce::AudioProcessorValueTreeState& state,
                     juce::String plugin,
                     StateBuilder buildExtra,
                     CommandHandler handleCommand,
                     ResourceProvider resources,
                     int width,
                     int height)
            : AudioProcessorEditor (&processor),
              apvts (state),
              pluginId (std::move (plugin)),
              extraBuilder (std::move (buildExtra)),
              commandHandler (std::move (handleCommand))
        {
            setSize (width, height);

            auto options = juce::WebBrowserComponent::Options {}
                               .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
                               .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
                                   .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                            .getChildFile ("ChordStudioWebView"))
                                   .withBackgroundColour (juce::Colour (0xff090f15)))
                               .withNativeIntegrationEnabled()
                               .withKeepPageLoadedWhenBrowserIsHidden()
                               .withResourceProvider ([resources] (const juce::String& path) { return resources (path); })
                               .withNativeFunction ("getState",
                                   [this] (const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion done)
                                   {
                                       done (buildState());
                                   })
                               .withNativeFunction ("setParam",
                                   [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion done)
                                   {
                                       if (args.size() >= 2)
                                           if (auto* param = apvts.getParameter (args[0].toString()))
                                           {
                                               const auto actual = (float) (double) args[1];
                                               param->setValueNotifyingHost (
                                                   param->getNormalisableRange().convertTo0to1 (actual));
                                           }

                                       done (juce::var (true));
                                   })
                               .withNativeFunction ("gesture",
                                   [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion done)
                                   {
                                       if (args.size() >= 2)
                                           if (auto* param = apvts.getParameter (args[0].toString()))
                                           {
                                               if (args[1].toString() == "start")
                                                   param->beginChangeGesture();
                                               else
                                                   param->endChangeGesture();
                                           }

                                       done (juce::var (true));
                                   })
                               .withNativeFunction ("command",
                                   [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion done)
                                   {
                                       const auto name = args.size() >= 1 ? args[0].toString() : juce::String();
                                       juce::Array<juce::var> rest;

                                       for (int i = 1; i < args.size(); ++i)
                                           rest.add (args[i]);

                                       done (commandHandler != nullptr ? commandHandler (name, rest) : buildState());
                                   });

            if (juce::WebBrowserComponent::areOptionsSupported (options))
            {
                webView = std::make_unique<juce::WebBrowserComponent> (options);
                addAndMakeVisible (*webView);
                webView->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
            }
            else
            {
                fallback = std::make_unique<juce::Label>();
                fallback->setJustificationType (juce::Justification::centred);
                fallback->setColour (juce::Label::textColourId, juce::Colour (0xffe6edf3));
                fallback->setText ("This plugin needs the Microsoft Edge WebView2 Runtime.\n"
                                   "Install it from https://go.microsoft.com/fwlink/p/?LinkId=2124703 "
                                   "and reopen the plugin.",
                                   juce::dontSendNotification);
                addAndMakeVisible (*fallback);
            }

            startTimerHz (15);
        }

        ~WebUiEditor() override
        {
            stopTimer();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff090f15));
        }

        void resized() override
        {
            if (webView != nullptr)
                webView->setBounds (getLocalBounds());

            if (fallback != nullptr)
                fallback->setBounds (getLocalBounds().reduced (28));
        }

    protected:
        juce::var buildState() const
        {
            auto* state = new juce::DynamicObject();
            state->setProperty ("plugin", pluginId);
            state->setProperty ("params", paramsToVar (apvts));
            state->setProperty ("meta", paramMeta (apvts));

            if (extraBuilder != nullptr)
            {
                const auto extra = extraBuilder();

                if (auto* obj = extra.getDynamicObject())
                    for (const auto& property : obj->getProperties())
                        state->setProperty (property.name, property.value);
            }

            return juce::var (state);
        }

        juce::AudioProcessorValueTreeState& apvts;

    private:
        void timerCallback() override
        {
            if (webView != nullptr)
                webView->emitEventIfBrowserIsVisible ("stateUpdate", buildState());
        }

        juce::String pluginId;
        StateBuilder extraBuilder;
        CommandHandler commandHandler;
        std::unique_ptr<juce::WebBrowserComponent> webView;
        std::unique_ptr<juce::Label> fallback;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WebUiEditor)
    };
}
