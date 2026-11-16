#include "fx/WebEditorBase.h"

#include <OverlayUI.h>

#include <cstddef>
#include <cstring>
#include <vector>

namespace fx
{
    namespace
    {
        juce::String mimeTypeFor (const juce::String& path)
        {
            const auto ext = path.fromLastOccurrenceOf (".", false, false).toLowerCase();

            if (ext == "html" || ext == "htm")  return "text/html";
            if (ext == "js" || ext == "mjs")    return "text/javascript";
            if (ext == "css")                   return "text/css";
            if (ext == "json" || ext == "map")  return "application/json";
            if (ext == "wasm")                  return "application/wasm";
            if (ext == "svg")                   return "image/svg+xml";
            if (ext == "png")                   return "image/png";
            if (ext == "jpg" || ext == "jpeg")  return "image/jpeg";
            if (ext == "gif")                   return "image/gif";
            if (ext == "ico")                   return "image/x-icon";
            if (ext == "woff2")                 return "font/woff2";
            if (ext == "woff")                  return "font/woff";
            if (ext == "ttf")                   return "font/ttf";
            if (ext == "otf")                   return "font/otf";

            return "application/octet-stream";
        }
    }

    WebEditorBase::WebEditorBase (juce::AudioProcessor& processor,
                                  juce::AudioProcessorValueTreeState& state,
                                  WebEditorConfig config)
        : juce::AudioProcessorEditor (&processor),
          proc (processor),
          apvts (state),
          cfg (std::move (config))
    {
        webView = std::make_unique<juce::WebBrowserComponent> (buildWebOptions());
        addAndMakeVisible (*webView);

        // Watch the APVTS so host automation (and our own writes) can be pushed
        // back to the page. parameterChanged() may arrive off the message
        // thread, so it only triggers the AsyncUpdater.
        for (auto* p : proc.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
                apvts.addParameterListener (withId->paramID, this);

        if (cfg.getExtra)
            apvts.state.addListener (this);

        setSize (cfg.width, cfg.height);
        webView->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    }

    WebEditorBase::~WebEditorBase()
    {
        stopTimer();
        endAllGestures();

        if (cfg.getExtra)
            apvts.state.removeListener (this);

        for (auto* p : proc.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
                apvts.removeParameterListener (withId->paramID, this);

        // Detach the resource provider / native functions that captured `this`.
        webView.reset();
    }

    void WebEditorBase::paint (juce::Graphics& g)
    {
        g.fillAll (juce::Colours::black);
    }

    void WebEditorBase::resized()
    {
        if (webView != nullptr)
            webView->setBounds (getLocalBounds());
    }

    //==============================================================================
    juce::var WebEditorBase::buildParam (const juce::AudioProcessorParameter& p) const
    {
        juce::String id = p.getName (64);

        if (auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*> (&p))
            id = withId->paramID;

        auto* o = new juce::DynamicObject();
        o->setProperty ("id", id);
        o->setProperty ("name", p.getName (64));

        const auto group = cfg.groupFor ? cfg.groupFor (id) : juce::String();
        o->setProperty ("group", group.isEmpty() ? juce::String ("Params") : group);

        juce::String type = "float";
        float minValue = 0.0f, maxValue = 1.0f;
        float value = 0.0f, defaultValue = 0.0f;
        juce::String unit = p.getLabel();
        juce::Array<juce::var> choices;

        if (auto* b = dynamic_cast<const juce::AudioParameterBool*> (&p))
        {
            type = "bool";
            value = b->get() ? 1.0f : 0.0f;
            defaultValue = p.getDefaultValue() >= 0.5f ? 1.0f : 0.0f;
            unit = {};
        }
        else if (auto* c = dynamic_cast<const juce::AudioParameterChoice*> (&p))
        {
            type = "choice";
            const auto range = c->getNormalisableRange();
            minValue = range.start;
            maxValue = range.end;
            value = (float) c->getIndex();
            defaultValue = juce::jlimit (minValue, maxValue,
                                         c->convertFrom0to1 (p.getDefaultValue()));

            for (const auto& choice : c->choices)
                choices.add (choice);

            unit = {};
        }
        else if (auto* ip = dynamic_cast<const juce::AudioParameterInt*> (&p))
        {
            // Integer parameters travel in real units like floats (the UI sends real
            // values back and convertTo0to1 rounds them), with a step of 1.
            type = "float";
            const auto range = ip->getNormalisableRange();
            minValue = range.start;
            maxValue = range.end;
            value = (float) ip->get();
            defaultValue = juce::jlimit (minValue, maxValue, ip->convertFrom0to1 (p.getDefaultValue()));
            o->setProperty ("step", 1.0);
        }
        else if (auto* f = dynamic_cast<const juce::AudioParameterFloat*> (&p))
        {
            type = "float";
            minValue = f->range.start;
            maxValue = f->range.end;
            // The UI must map knob travel with the same skew as the host,
            // otherwise readouts, resets and drags land in the wrong place.
            o->setProperty ("skew", (double) f->range.skew);
            value = f->get();
            defaultValue = juce::jlimit (minValue, maxValue,
                                         f->convertFrom0to1 (p.getDefaultValue()));
        }
        else
        {
            // Unknown parameter kind: expose the normalised value honestly.
            value = p.getValue();
            defaultValue = p.getDefaultValue();
        }

        o->setProperty ("type", type);
        o->setProperty ("min", minValue);
        o->setProperty ("max", maxValue);
        o->setProperty ("value", value);
        o->setProperty ("default", defaultValue);

        if (unit.isNotEmpty())
            o->setProperty ("unit", unit);

        if (! choices.isEmpty())
            o->setProperty ("choices", choices);

        return juce::var (o);
    }

    juce::var WebEditorBase::buildPresets()
    {
        juce::Array<juce::var> presets;
        const int num = cfg.numPresets ? cfg.numPresets() : 0;

        for (int i = 0; i < num; ++i)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", cfg.presetName ? cfg.presetName (i) : juce::String());
            o->setProperty ("category", "Factory");
            o->setProperty ("tags", juce::Array<juce::var>());
            presets.add (juce::var (o));
        }

        return juce::var (presets);
    }

    juce::var WebEditorBase::buildState()
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("plugin", cfg.plugin);
        o->setProperty ("title", cfg.title);
        o->setProperty ("subtitle", cfg.subtitle);
        o->setProperty ("viz", cfg.vizKind);

        juce::Array<juce::var> params;

        for (auto* p : proc.getParameters())
            if (p != nullptr)
                params.add (buildParam (*p));

        o->setProperty ("params", params);

        if (cfg.panel.isNotEmpty())
        {
            o->setProperty ("panel", cfg.panel);

            auto* map = new juce::DynamicObject();

            for (const auto& kv : cfg.panelMap)
                map->setProperty (juce::Identifier (kv.first), kv.second);

            o->setProperty ("panelMap", juce::var (map));

            juce::Array<juce::var> actions;

            for (const auto& kv : cfg.panelActions)
                if (kv.second)
                    actions.add (kv.first);

            o->setProperty ("panelActions", actions);
        }

        if (cfg.sampleName)
        {
            const auto name = cfg.sampleName();

            if (name.isNotEmpty())
                o->setProperty ("sampleName", name);
        }

        if (! cfg.macroIds.isEmpty())
        {
            juce::Array<juce::var> macros;

            for (const auto& id : cfg.macroIds)
            {
                juce::String label = id;

                for (auto* p : proc.getParameters())
                    if (auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*> (p))
                        if (withId->paramID == id && p != nullptr)
                        {
                            label = p->getName (64);
                            break;
                        }

                auto* m = new juce::DynamicObject();
                m->setProperty ("id", id);
                m->setProperty ("label", label);
                macros.add (juce::var (m));
            }

            o->setProperty ("macros", macros);
        }

        if (cfg.numPresets)
        {
            const int num = cfg.numPresets();

            if (num > 0)
            {
                o->setProperty ("presets", buildPresets());
                o->setProperty ("presetIndex",
                                juce::jlimit (0, num - 1, proc.getCurrentProgram()));
            }
        }

        if (cfg.getExtra)
        {
            auto extra = cfg.getExtra();

            if (! extra.isVoid())
                o->setProperty ("extra", extra);
        }

        if (cfg.getChainOrder)
        {
            auto order = cfg.getChainOrder();

            if (! order.isVoid())
                o->setProperty ("chainOrder", order);
        }

        return juce::var (o);
    }

    juce::var WebEditorBase::buildViz()
    {
        if (cfg.buildViz)
            return cfg.buildViz();

        // No analysis is wired for this plugin: report honest silence rather
        // than fabricating animated data.
        auto* o = new juce::DynamicObject();
        o->setProperty ("spectrum", juce::Array<juce::var>());
        o->setProperty ("scope", juce::Array<juce::var>());
        o->setProperty ("sample", juce::Array<juce::var>());

        auto* meters = new juce::DynamicObject();
        meters->setProperty ("in", 0.0);
        meters->setProperty ("outL", 0.0);
        meters->setProperty ("outR", 0.0);
        meters->setProperty ("gr", 0.0);
        o->setProperty ("meters", juce::var (meters));

        return juce::var (o);
    }

    void WebEditorBase::setParamValue (const juce::String& id, double value)
    {
        auto* param = apvts.getParameter (id);

        if (param == nullptr)
            return;

        const auto now = juce::Time::getMillisecondCounter();

        // A continuous drag arrives as a stream of setParam calls. Open the
        // gesture once and close it from the timer once the stream goes quiet,
        // so the host sees a single automation gesture per drag.
        if (activeGestures.find (id) == activeGestures.end())
        {
            if (apvts.undoManager != nullptr)
                apvts.undoManager->beginNewTransaction ("UI: " + id);

            param->beginChangeGesture();
            activeGestures[id] = now;
            startTimer (50);
        }

        param->setValueNotifyingHost (param->convertTo0to1 ((float) value));
        activeGestures[id] = now;
    }

    void WebEditorBase::beginGesture (const juce::String& id)
    {
        auto* param = apvts.getParameter (id);

        if (param == nullptr)
            return;

        heldGestures.insert (id);

        if (activeGestures.find (id) == activeGestures.end())
        {
            if (apvts.undoManager != nullptr)
                apvts.undoManager->beginNewTransaction ("UI: " + id);

            param->beginChangeGesture();
            activeGestures[id] = juce::Time::getMillisecondCounter();
            startTimer (50);
        }
    }

    void WebEditorBase::endGesture (const juce::String& id)
    {
        heldGestures.erase (id);

        if (auto it = activeGestures.find (id); it != activeGestures.end())
        {
            if (auto* param = apvts.getParameter (id))
                param->endChangeGesture();

            activeGestures.erase (it);
        }
    }

    void WebEditorBase::timerCallback()
    {
        const auto now = juce::Time::getMillisecondCounter();

        for (auto it = activeGestures.begin(); it != activeGestures.end();)
        {
            if (heldGestures.count (it->first) == 0 && (juce::int64) (now - it->second) > 150)
            {
                if (auto* param = apvts.getParameter (it->first))
                    param->endChangeGesture();

                it = activeGestures.erase (it);
            }
            else
            {
                ++it;
            }
        }

        if (activeGestures.empty())
            stopTimer();
    }

    void WebEditorBase::endAllGestures()
    {
        heldGestures.clear();
        for (const auto& g : activeGestures)
            if (auto* param = apvts.getParameter (g.first))
                param->endChangeGesture();

        activeGestures.clear();
    }

    void WebEditorBase::parameterChanged (const juce::String&, float)
    {
        // Coalesces bursts (a drag, host automation chase) into one push.
        triggerAsyncUpdate();
    }

    void WebEditorBase::handleAsyncUpdate()
    {
        if (webView != nullptr)
            webView->emitEventIfBrowserIsVisible ("paramsChanged", buildState());
    }

    //==============================================================================
    juce::WebBrowserComponent::Options WebEditorBase::buildWebOptions()
    {
        using Options = juce::WebBrowserComponent::Options;
        using Args = juce::Array<juce::var>;
        using Completion = juce::WebBrowserComponent::NativeFunctionCompletion;

        auto opts = Options {}
                        .withNativeIntegrationEnabled()
                        .withResourceProvider ([this] (const juce::String& path)
                                               { return getWebResource (path); });

    #if JUCE_WINDOWS
        opts = opts.withBackend (Options::Backend::webview2);
    #endif

        opts = opts
                   .withNativeFunction ("getState", [this] (const Args&, Completion done)
                                        { done (buildState()); })
                   .withNativeFunction ("setParam", [this] (const Args& a, Completion done)
                                        {
                                            if (a.size() >= 2)
                                                setParamValue (a[0].toString(), (double) a[1]);

                                            done (juce::var());
                                        })
                   .withNativeFunction ("gesture", [this] (const Args& a, Completion done)
                                        {
                                            // gesture(id, "start" | "end")
                                            if (a.size() >= 2)
                                            {
                                                if (a[1].toString() == "start") beginGesture (a[0].toString());
                                                else                            endGesture (a[0].toString());
                                            }

                                            done (juce::var());
                                        })
                   .withNativeFunction ("panelAction", [this] (const Args& a, Completion done)
                                        {
                                            // panelAction(name): only names the plugin registered run.
                                            if (! a.isEmpty())
                                            {
                                                const auto it = cfg.panelActions.find (a[0].toString());

                                                if (it != cfg.panelActions.end() && it->second)
                                                    it->second();
                                            }

                                            done (buildState());
                                        })
                   .withNativeFunction ("getViz", [this] (const Args&, Completion done)
                                        { done (buildViz()); })
                   .withNativeFunction ("setPreset", [this] (const Args& a, Completion done)
                                        {
                                            const int index = a.isEmpty() ? 0 : (int) a[0];

                                             if (cfg.applyPreset)
                                                 cfg.applyPreset (index);
                                             else
                                                 proc.setCurrentProgram (index);

                                             done (buildState());
                                        })
                   // Sample/IR loading. When the plugin supplies a
                   // loadSampleFile callback we open a real file chooser and
                   // route the result through it; otherwise this stays the
                   // previous no-op that returns the unchanged state.
                   .withNativeFunction ("loadSample", [this] (const Args&, Completion done)
                                        {
                                            if (! cfg.loadSampleFile)
                                            {
                                                done (buildState());
                                                return;
                                            }

                                            if (fileChooser == nullptr)
                                                fileChooser = std::make_unique<juce::FileChooser> (
                                                    "Load audio file", juce::File{},
                                                    "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

                                            auto safe = juce::Component::SafePointer<WebEditorBase> (this);

                                            fileChooser->launchAsync (
                                                juce::FileBrowserComponent::openMode
                                                    | juce::FileBrowserComponent::canSelectFiles,
                                                [safe, done] (const juce::FileChooser& fc) mutable
                                                {
                                                    if (auto* self = safe.getComponent())
                                                    {
                                                        const auto file = fc.getResult();

                                                        if (file.existsAsFile() && self->cfg.loadSampleFile)
                                                            self->cfg.loadSampleFile (file);

                                                        done (self->buildState());
                                                    }
                                                });
                                        })
                   // (The four v1 reference natives were no-ops and are gone: Overlay Master
                   // loads references through its "loadReference" panel action, and the
                   // reference index / monitor / match are ordinary parameters.)
                   .withNativeFunction ("undo", [this] (const Args&, Completion done)
                                        {
                                            if (apvts.undoManager != nullptr)
                                                apvts.undoManager->undo();

                                            done (buildState());
                                        })
                   .withNativeFunction ("redo", [this] (const Args&, Completion done)
                                        {
                                            if (apvts.undoManager != nullptr)
                                                apvts.undoManager->redo();

                                            done (buildState());
                                        })
                   .withNativeFunction ("setExtra", [this] (const Args& a, Completion done)
                                        {
                                            // setExtra(key, value): plugin data that is not a parameter.
                                            if (cfg.setExtra && a.size() >= 2)
                                                cfg.setExtra (a[0].toString(), a[1]);

                                            done (buildState());
                                        })
                   .withNativeFunction ("setChainOrder", [this] (const Args& a, Completion done)
                                        {
                                            if (cfg.setChainOrder)
                                            {
                                                juce::StringArray order;

                                                if (! a.isEmpty())
                                                    if (auto* arr = a[0].getArray())
                                                        for (const auto& v : *arr)
                                                            order.add (v.toString());

                                                cfg.setChainOrder (order);
                                            }

                                            done (buildState());
                                        });

        return opts;
    }

    std::optional<juce::WebBrowserComponent::Resource>
    WebEditorBase::getWebResource (const juce::String& path) const
    {
        auto name = path;

        if (name.isEmpty() || name == "/")
            name = "index.html";
        else
            name = name.fromLastOccurrenceOf ("/", false, false);

        for (int i = 0; i < OverlayUI::namedResourceListSize; ++i)
        {
            if (juce::String (OverlayUI::originalFilenames[i]).equalsIgnoreCase (name))
            {
                int size = 0;
                const char* data = OverlayUI::getNamedResource (OverlayUI::namedResourceList[i], size);

                if (data == nullptr)
                    break;

                std::vector<std::byte> bytes ((size_t) size);
                std::memcpy (bytes.data(), data, (size_t) size);

                return juce::WebBrowserComponent::Resource { std::move (bytes),
                                                             mimeTypeFor (name) };
            }
        }

        return std::nullopt;
    }
}
