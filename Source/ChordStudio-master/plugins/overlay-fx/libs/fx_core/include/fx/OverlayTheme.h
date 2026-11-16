#pragma once

#include <juce_graphics/juce_graphics.h>

// One palette for the whole Overlay suite. Every plugin uses the same base,
// panel, stroke, text and accent colours so the tools read as one family.
namespace fx::theme
{
    // Base
    inline const juce::Colour background()  { return juce::Colour (0xff0b0f14); }
    inline const juce::Colour panel()       { return juce::Colour (0xff121821); }
    inline const juce::Colour panelAlt()    { return juce::Colour (0xff1a2230); }
    inline const juce::Colour panelDeep()   { return juce::Colour (0xff080b10); }
    inline const juce::Colour stroke()      { return juce::Colour (0xff263041); }
    inline const juce::Colour strokeBright(){ return juce::Colour (0xff38455a); }

    // Text
    inline const juce::Colour text()        { return juce::Colour (0xffe6edf3); }
    inline const juce::Colour textDim()     { return juce::Colour (0xff8b98a9); }
    inline const juce::Colour textFaint()   { return juce::Colour (0xff5b6675); }

    // Semantic
    inline const juce::Colour accent()      { return juce::Colour (0xff35d6ed); } // primary cyan
    inline const juce::Colour accentSoft()  { return juce::Colour (0xff1f6f7d); }
    inline const juce::Colour accent2()     { return juce::Colour (0xff7c5cff); } // violet
    inline const juce::Colour good()        { return juce::Colour (0xff3fb950); }
    inline const juce::Colour warn()        { return juce::Colour (0xffd29922); }
    inline const juce::Colour bad()         { return juce::Colour (0xfff85149); }

    inline const juce::Colour glow (juce::Colour c, float alpha = 0.35f)
    {
        return c.withAlpha (alpha);
    }
}
