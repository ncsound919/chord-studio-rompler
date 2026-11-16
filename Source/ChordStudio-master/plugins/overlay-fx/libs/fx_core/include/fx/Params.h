#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace fx::params
{
    // Float parameter helper. Keeps every plugin's parameter creation identical.
    inline juce::AudioParameterFloat* makeFloat (juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                                                 const juce::String& id, const juce::String& name,
                                                 float min, float max, float def,
                                                 float skew = 1.0f,
                                                 const juce::String& suffix = {})
    {
        juce::AudioParameterFloatAttributes attrs;

        if (suffix.isNotEmpty())
            attrs = attrs.withLabel (suffix);

        auto param = std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float> (min, max, 0.0f, skew), def, attrs);

        auto* raw = param.get();
        layout.add (std::move (param));
        return raw;
    }

    inline juce::AudioParameterBool* makeBool (juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                                               const juce::String& id, const juce::String& name, bool def)
    {
        auto param = std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def);
        auto* raw = param.get();
        layout.add (std::move (param));
        return raw;
    }

    inline juce::AudioParameterChoice* makeChoice (juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                                                   const juce::String& id, const juce::String& name,
                                                   const juce::StringArray& choices, int def)
    {
        auto param = std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { id, 1 }, name, choices, def);
        auto* raw = param.get();
        layout.add (std::move (param));
        return raw;
    }
}
