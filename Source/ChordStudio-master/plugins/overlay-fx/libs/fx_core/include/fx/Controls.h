#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "OverlayTheme.h"

#include <memory>

namespace fx
{
    // Rotary knob + caption, bound to a parameter. Shared by every Overlay tool
    // so styling and value formatting stay identical.
    class Knob : public juce::Component
    {
    public:
        Knob (const juce::String& label, juce::AudioProcessorValueTreeState& state, const juce::String& paramId)
            : name (label)
        {
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 14);
            slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                                        juce::MathConstants<float>::pi * 2.75f, true);
            slider.setNumDecimalPlacesToDisplay (1);
            addAndMakeVisible (slider);
            attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramId, slider);
        }

        void resized() override
        {
            auto b = getLocalBounds();
            b.removeFromTop (14);
            slider.setBounds (b);
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::textDim());
            g.setFont (juce::Font (juce::FontOptions().withHeight (10.5f)));
            g.drawText (name, getLocalBounds().removeFromTop (14), juce::Justification::centred, false);
        }

        juce::Slider slider;

    private:
        juce::String name;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    // Toggle bound to a bool parameter.
    class Toggle : public juce::Component
    {
    public:
        Toggle (const juce::String& label, juce::AudioProcessorValueTreeState& state, const juce::String& paramId)
        {
            button.setButtonText (label);
            button.setClickingTogglesState (true);
            addAndMakeVisible (button);
            attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, paramId, button);
        }

        void resized() override { button.setBounds (getLocalBounds().reduced (2, 8)); }

        juce::TextButton button;

    private:
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    };
}
