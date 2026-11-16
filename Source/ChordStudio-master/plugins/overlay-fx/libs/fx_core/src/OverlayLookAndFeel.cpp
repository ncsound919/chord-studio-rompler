#include "fx/OverlayLookAndFeel.h"

namespace fx
{
    using juce::Colour;
    using juce::Graphics;
    using juce::Path;
    using juce::PathStrokeType;
    using juce::Rectangle;

    OverlayLookAndFeel::OverlayLookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, theme::background());
        setColour (juce::Label::textColourId,                 theme::text());
        setColour (juce::TextButton::textColourOffId,         theme::text());
        setColour (juce::TextButton::textColourOnId,          theme::background());
        setColour (juce::ComboBox::backgroundColourId,        theme::panelAlt());
        setColour (juce::ComboBox::textColourId,              theme::text());
        setColour (juce::ComboBox::outlineColourId,           theme::stroke());
        setColour (juce::ComboBox::arrowColourId,             theme::accent());
        setColour (juce::PopupMenu::backgroundColourId,       theme::panel());
        setColour (juce::PopupMenu::textColourId,             theme::text());
        setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::accentSoft());
        setColour (juce::TooltipWindow::backgroundColourId,   theme::panel());
        setColour (juce::TooltipWindow::textColourId,         theme::text());

        setColour (juce::Slider::rotarySliderFillColourId,    theme::accent());
        setColour (juce::Slider::rotarySliderOutlineColourId, theme::stroke());
        setColour (juce::Slider::thumbColourId,               theme::accent());
        setColour (juce::Slider::trackColourId,               theme::accentSoft());
        setColour (juce::Slider::backgroundColourId,          theme::panelDeep());
    }

    juce::Font OverlayLookAndFeel::getLabelFont (juce::Label&)
    {
        return juce::Font (juce::FontOptions().withHeight (13.0f));
    }

    juce::Font OverlayLookAndFeel::getComboBoxFont (juce::ComboBox&)
    {
        return juce::Font (juce::FontOptions().withHeight (12.5f));
    }

    juce::Font OverlayLookAndFeel::getTextButtonFont (juce::TextButton&, int)
    {
        return juce::Font (juce::FontOptions().withHeight (12.5f).withStyle ("Bold"));
    }

    void OverlayLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int width, int height,
                                               float sliderPos, float rotaryStartAngle,
                                               float rotaryEndAngle, juce::Slider& slider)
    {
        const auto enabled = slider.isEnabled();
        const auto bounds  = Rectangle<int> (x, y, width, height).toFloat();
        const auto radius  = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 5.0f;
        const auto centre  = bounds.getCentre();
        const auto lineW   = 3.0f;
        const auto arcR    = radius - lineW * 1.5f;
        const auto angle   = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

        const auto accent  = enabled ? theme::accent() : theme::textFaint();

        // Track
        Path track;
        track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour (theme::panelDeep());
        g.strokePath (track, PathStrokeType (lineW + 1.5f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (theme::stroke());
        g.strokePath (track, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));

        // Value arc + glow
        if (std::abs (angle - rotaryStartAngle) > 1.0e-3f)
        {
            Path value;
            value.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
            g.setColour (accent.withAlpha (0.22f));
            g.strokePath (value, PathStrokeType (lineW + 7.0f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent.withAlpha (0.35f));
            g.strokePath (value, PathStrokeType (lineW + 3.0f, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (accent);
            g.strokePath (value, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // Knob body
        const auto bodyR = arcR - lineW * 2.0f;
        g.setColour (theme::panelAlt());
        g.fillEllipse (centre.x - bodyR, centre.y - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (theme::strokeBright());
        g.drawEllipse (centre.x - bodyR, centre.y - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        // Pointer
        Path pointer;
        pointer.addRoundedRectangle (-1.3f, -bodyR + 2.0f, 2.6f, bodyR * 0.52f, 1.3f);
        g.setColour (accent);
        g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (centre.x, centre.y));

        g.setColour (accent.withAlpha (0.9f));
        g.fillEllipse (centre.x - 1.6f, centre.y - 1.6f, 3.2f, 3.2f);
    }

    void OverlayLookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int width, int height,
                                               float sliderPos, float minSliderPos, float maxSliderPos,
                                               juce::Slider::SliderStyle style, juce::Slider& slider)
    {
        juce::ignoreUnused (maxSliderPos);

        if (style == juce::Slider::LinearVertical)
        {
            const auto cx = x + width * 0.5f;
            const auto top = (float) y + 3.0f;
            const auto bot = (float) (y + height) - 3.0f;
            const auto enabled = slider.isEnabled();
            const auto accent = enabled ? theme::accent() : theme::textFaint();

            g.setColour (theme::panelDeep());
            g.fillRoundedRectangle (cx - 3.0f, top, 6.0f, bot - top, 3.0f);
            g.setColour (theme::stroke());
            g.drawRoundedRectangle (cx - 3.0f, top, 6.0f, bot - top, 3.0f, 1.0f);

            g.setColour (accent.withAlpha (0.6f));
            g.fillRoundedRectangle (cx - 2.0f, sliderPos, 4.0f, bot - sliderPos, 2.0f);

            g.setColour (accent.withAlpha (0.25f));
            g.fillEllipse (cx - 9.0f, sliderPos - 9.0f, 18.0f, 18.0f);
            g.setColour (accent);
            g.fillEllipse (cx - 5.0f, sliderPos - 5.0f, 10.0f, 10.0f);
            return;
        }

        // Horizontal
        const auto cy = y + height * 0.5f;
        const auto left = (float) x + 3.0f;
        const auto right = (float) (x + width) - 3.0f;
        const auto enabled = slider.isEnabled();
        const auto accent = enabled ? theme::accent() : theme::textFaint();

        g.setColour (theme::panelDeep());
        g.fillRoundedRectangle (left, cy - 3.0f, right - left, 6.0f, 3.0f);
        g.setColour (theme::stroke());
        g.drawRoundedRectangle (left, cy - 3.0f, right - left, 6.0f, 3.0f, 1.0f);

        g.setColour (accent.withAlpha (0.6f));
        g.fillRoundedRectangle (left, cy - 2.0f, juce::jmax (0.0f, sliderPos - left), 4.0f, 2.0f);

        g.setColour (accent.withAlpha (0.25f));
        g.fillEllipse (sliderPos - 9.0f, cy - 9.0f, 18.0f, 18.0f);
        g.setColour (accent);
        g.fillEllipse (sliderPos - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    }

    void OverlayLookAndFeel::drawButtonBackground (Graphics& g, juce::Button& button,
                                                   const Colour&, bool highlighted, bool down)
    {
        const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const auto toggled = button.getToggleState();
        const auto radius = juce::jmin (6.0f, bounds.getHeight() * 0.5f);
        const auto accent = theme::accent();

        if (toggled)
        {
            g.setColour (accent.withAlpha (0.18f));
            g.fillRoundedRectangle (bounds, radius);
            g.setColour (accent.withAlpha (0.30f));
            g.drawRoundedRectangle (bounds, radius, 1.4f);
            g.setColour (accent.withAlpha (down ? 0.95f : 0.75f));
            g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
        }
        else
        {
            auto fill = theme::panelAlt();
            if (down)       fill = theme::panelAlt().brighter (0.18f);
            else if (highlighted) fill = theme::panelAlt().brighter (0.08f);

            g.setColour (fill);
            g.fillRoundedRectangle (bounds, radius);
            g.setColour (highlighted ? theme::strokeBright() : theme::stroke());
            g.drawRoundedRectangle (bounds, radius, 1.0f);
        }
    }

    void OverlayLookAndFeel::drawToggleButton (Graphics& g, juce::ToggleButton& button,
                                               bool highlighted, bool)
    {
        const auto bounds = button.getLocalBounds().toFloat();
        const auto boxSize = juce::jmin (16.0f, bounds.getHeight());
        auto box = Rectangle<float> (bounds.getX(), bounds.getCentreY() - boxSize * 0.5f, boxSize, boxSize);
        const auto accent = theme::accent();

        g.setColour (button.getToggleState() ? accent.withAlpha (0.85f) : theme::panelDeep());
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (button.getToggleState() ? accent : theme::stroke());
        g.drawRoundedRectangle (box, 4.0f, 1.2f);

        if (button.getToggleState())
        {
            g.setColour (theme::background());
            g.fillEllipse (box.getCentreX() - 3.0f, box.getCentreY() - 3.0f, 6.0f, 6.0f);
        }

        g.setColour (highlighted ? theme::text() : theme::textDim());
        g.setFont (juce::Font (juce::FontOptions().withHeight (12.5f)));
        g.drawFittedText (button.getButtonText(),
                          bounds.withTrimmedLeft (boxSize + 8.0f).toNearestInt(),
                          juce::Justification::centredLeft, 1);
    }

    void OverlayLookAndFeel::drawComboBox (Graphics& g, int width, int height, bool,
                                           int, int, int, int, juce::ComboBox& box)
    {
        const auto bounds = Rectangle<int> (0, 0, width, height).toFloat().reduced (0.5f);
        const auto radius = juce::jmin (6.0f, (float) height * 0.5f);

        g.setColour (theme::panelAlt());
        g.fillRoundedRectangle (bounds, radius);
        g.setColour (box.hasKeyboardFocus (false) ? theme::accent().withAlpha (0.6f) : theme::stroke());
        g.drawRoundedRectangle (bounds, radius, 1.0f);

        juce::Path arrow;
        const auto cx = (float) width - 14.0f;
        const auto cy = (float) height * 0.5f;
        arrow.startNewSubPath (cx - 4.0f, cy - 2.0f);
        arrow.lineTo (cx, cy + 3.0f);
        arrow.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (theme::accent());
        g.strokePath (arrow, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
    }
}
