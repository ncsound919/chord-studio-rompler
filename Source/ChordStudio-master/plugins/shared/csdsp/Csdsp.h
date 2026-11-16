#pragma once

// Small, allocation-free DSP toolkit shared by the ChordStudio VST3 plugins.
// Everything here is header-only and safe to call from an audio thread once
// prepare() has run.

#include <juce_audio_processors/juce_audio_processors.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace csdsp
{
    inline float dbToGain (float db) noexcept   { return std::pow (10.0f, db * 0.05f); }
    inline float gainToDb (float g) noexcept    { return 20.0f * std::log10 (std::max (1.0e-6f, g)); }
    inline float clamp01 (float v) noexcept     { return juce::jlimit (0.0f, 1.0f, v); }

    // ---------------------------------------------------------------- filters
    struct Biquad
    {
        enum class Type { lowpass, highpass, bandpass, peak, lowshelf, highshelf };

        void set (Type t, double sr, double freq, double q, double gainDb = 0.0) noexcept
        {
            freq = juce::jlimit (10.0, sr * 0.49, freq);
            q    = juce::jmax (0.05, q);
            const double w = 2.0 * juce::MathConstants<double>::pi * freq / sr;
            const double cw = std::cos (w), sw = std::sin (w);
            const double alpha = sw / (2.0 * q);
            const double A = std::pow (10.0, gainDb / 40.0);
            double nb0 = 1, nb1 = 0, nb2 = 0, na0 = 1, na1 = 0, na2 = 0;

            switch (t)
            {
                case Type::lowpass:
                    nb0 = (1 - cw) * 0.5; nb1 = 1 - cw; nb2 = nb0;
                    na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
                case Type::highpass:
                    nb0 = (1 + cw) * 0.5; nb1 = -(1 + cw); nb2 = nb0;
                    na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
                case Type::bandpass:
                    nb0 = alpha; nb1 = 0; nb2 = -alpha;
                    na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha; break;
                case Type::peak:
                    nb0 = 1 + alpha * A; nb1 = -2 * cw; nb2 = 1 - alpha * A;
                    na0 = 1 + alpha / A; na1 = -2 * cw; na2 = 1 - alpha / A; break;
                case Type::lowshelf:
                {
                    const double s = 2.0 * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) - (A - 1) * cw + s);
                    nb1 = 2 * A * ((A - 1) - (A + 1) * cw);
                    nb2 = A * ((A + 1) - (A - 1) * cw - s);
                    na0 = (A + 1) + (A - 1) * cw + s;
                    na1 = -2 * ((A - 1) + (A + 1) * cw);
                    na2 = (A + 1) + (A - 1) * cw - s;
                    break;
                }
                case Type::highshelf:
                {
                    const double s = 2.0 * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) + (A - 1) * cw + s);
                    nb1 = -2 * A * ((A - 1) + (A + 1) * cw);
                    nb2 = A * ((A + 1) + (A - 1) * cw - s);
                    na0 = (A + 1) - (A - 1) * cw + s;
                    na1 = 2 * ((A - 1) - (A + 1) * cw);
                    na2 = (A + 1) - (A - 1) * cw - s;
                    break;
                }
            }

            b0 = (float) (nb0 / na0); b1 = (float) (nb1 / na0); b2 = (float) (nb2 / na0);
            a1 = (float) (na1 / na0); a2 = (float) (na2 / na0);
        }

        float process (float x) noexcept
        {
            const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
        }

        void reset() noexcept { x1 = x2 = y1 = y2 = 0.0f; }

        float b0 { 1 }, b1 { 0 }, b2 { 0 }, a1 { 0 }, a2 { 0 };
        float x1 { 0 }, x2 { 0 }, y1 { 0 }, y2 { 0 };
    };

    // Single pole high pass, the workhorse for "remove the mud" duties.
    struct OnePoleHP
    {
        void set (double sr, double freq) noexcept
        {
            const double rc = 1.0 / (2.0 * juce::MathConstants<double>::pi * juce::jmax (1.0, freq));
            alpha = (float) (rc / (rc + 1.0 / sr));
        }

        float process (float x) noexcept
        {
            const float y = alpha * (yPrev + x - xPrev);
            xPrev = x; yPrev = y;
            return y;
        }

        void reset() noexcept { xPrev = yPrev = 0.0f; }
        float alpha { 0.99f }, xPrev { 0 }, yPrev { 0 };
    };

    // ----------------------------------------------------------------- delay
    struct DelayLine
    {
        void prepare (int maxSamples)
        {
            buffer.assign ((size_t) juce::jmax (4, maxSamples), 0.0f);
            writePos = 0;
        }

        void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }

        void write (float x) noexcept
        {
            buffer[(size_t) writePos] = x;
            if (++writePos >= (int) buffer.size()) writePos = 0;
        }

        float readFrac (float delaySamples) const noexcept
        {
            const int size = (int) buffer.size();
            delaySamples = juce::jlimit (1.0f, (float) size - 2.0f, delaySamples);
            float readPos = (float) writePos - delaySamples;
            while (readPos < 0.0f) readPos += (float) size;
            const int i0 = (int) readPos;
            const float frac = readPos - (float) i0;
            const int i1 = (i0 + 1) % size;
            return buffer[(size_t) i0] + frac * (buffer[(size_t) i1] - buffer[(size_t) i0]);
        }

        int size() const noexcept { return (int) buffer.size(); }

        std::vector<float> buffer;
        int writePos { 0 };
    };

    // Schroeder allpass, used for input diffusion.
    struct Allpass
    {
        void prepare (int len)
        {
            buffer.assign ((size_t) juce::jmax (16, len), 0.0f);
            pos = 0;
        }

        void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }

        float process (float x, float g) noexcept
        {
            // Schroeder allpass: y[n] = -g*w[n] + w[n-N] with w[n] = x[n] + g*w[n-N].
            // Storing the feedback at a fixed 0.5 while feeding forward at g broke the
            // unity-magnitude property: the response peaked at (1-g)/0.5 per stage, so
            // four stages in a 42 % feedback loop grew without bound.
            const float delayed = buffer[(size_t) pos];
            const float w = x + g * delayed;
            buffer[(size_t) pos] = w;
            if (++pos >= (int) buffer.size()) pos = 0;
            return delayed - g * w;
        }

        std::vector<float> buffer;
        int pos { 0 };
    };

    // ------------------------------------------------------------ waveshapes
    enum class Drive { tube, tanh, hardClip, fold };

    inline float softClip (float x, float drive, Drive type) noexcept
    {
        if (drive <= 0.001f) return x;
        const float g = 1.0f + drive * 4.0f;
        float y = x * g;

        // Divide the saturating shapes by g so small signals keep unity gain. Without this, drive
        // added up to +10 dB of clean gain, which pushed feedback loops (delays, reverbs) past
        // unity and made them grow with no input.
        switch (type)
        {
            case Drive::tube:     y = ((y >= 0.0f) ? 1.0f - std::exp (-y) : -(1.0f - std::exp (y))) / g; break;
            case Drive::tanh:     y = std::tanh (y) / g; break;
            case Drive::hardClip: { const float t = juce::jmax (0.05f, 1.0f - drive * 0.7f); y = juce::jlimit (-t, t, y) / t; break; }
            case Drive::fold:     { if (y > 1.0f) y = 2.0f - y; if (y < -1.0f) y = -2.0f - y; y = std::sin (y * juce::MathConstants<float>::halfPi); break; }
        }

        return x * (1.0f - drive * 0.6f) + y * (drive * 0.6f);
    }

    // Quantiser with sample-and-hold rate reduction (the lo-fi block).
    struct BitCrusher
    {
        void set (float bits, float reduction) noexcept
        {
            step = std::pow (2.0f, juce::jlimit (1.0f, 16.0f, bits)) * 0.5f;
            hold = juce::jmax (1, (int) std::round (juce::jlimit (1.0f, 16.0f, reduction)));
        }

        float process (float x) noexcept
        {
            if (--counter <= 0) { counter = hold; held = std::round (x * step) / step; }
            return held;
        }

        void reset() noexcept { counter = 0; held = 0.0f; }
        float step { 1024.0f }, held { 0.0f };
        int hold { 1 }, counter { 0 };
    };

    struct EnvFollower
    {
        void set (double sr, double attackMs, double releaseMs) noexcept
        {
            aCoef = (float) std::exp (-1.0 / (sr * juce::jmax (0.1, attackMs) * 0.001));
            rCoef = (float) std::exp (-1.0 / (sr * juce::jmax (0.1, releaseMs) * 0.001));
        }

        float process (float x) noexcept
        {
            const float rect = std::abs (x);
            const float c = (rect > env) ? aCoef : rCoef;
            env = rect + c * (env - rect);
            return env;
        }

        void reset() noexcept { env = 0.0f; }
        float env { 0.0f }, aCoef { 0.9f }, rCoef { 0.999f };
    };

    // ------------------------------------------------------------- utilities
    // Offline onset detection, ported from the Chop Station slice finder.
    // Returns slice start positions in samples, always beginning with 0.
    inline std::vector<int> detectSlices (const float* data, int numSamples, double sampleRate,
                                          float sensitivity, float minDistanceSec)
    {
        std::vector<int> slices { 0 };
        if (data == nullptr || numSamples <= 0) return slices;

        const float frameSec = 0.01f;
        const int frameSize = juce::jmax (1, (int) (sampleRate * frameSec));
        const int numFrames = numSamples / frameSize;
        if (numFrames < 4) return slices;

        std::vector<float> energy ((size_t) numFrames, 0.0f);
        for (int f = 0; f < numFrames; ++f)
        {
            float sum = 0.0f;
            const int offset = f * frameSize;
            for (int i = 0; i < frameSize; ++i) { const float v = data[offset + i]; sum += v * v; }
            energy[(size_t) f] = std::sqrt (sum / (float) frameSize);
        }

        std::vector<float> flux ((size_t) numFrames, 0.0f);
        float maxFlux = 0.0f;
        for (int f = 1; f < numFrames; ++f)
        {
            const float d = energy[(size_t) f] - energy[(size_t) f - 1];
            flux[(size_t) f] = d > 0.0f ? d : 0.0f;
            maxFlux = juce::jmax (maxFlux, flux[(size_t) f]);
        }

        if (maxFlux <= 0.0f) return slices;

        const float threshold = maxFlux * (1.0f - clamp01 (sensitivity) * 0.8f);
        const int minFrames = juce::jmax (1, (int) (minDistanceSec / frameSec));
        int last = 0;

        for (int f = 2; f < numFrames - 1; ++f)
        {
            if (flux[(size_t) f] > threshold
                && flux[(size_t) f] >= flux[(size_t) f - 1]
                && flux[(size_t) f] >= flux[(size_t) f + 1]
                && (f - last) >= minFrames)
            {
                int pos = f * frameSize;
                // Snap to the nearest zero crossing within 10 ms so slices do not click.
                const int win = (int) (sampleRate * 0.01);
                const int lo = juce::jmax (0, pos - win), hi = juce::jmin (numSamples - 2, pos + win);
                for (int i = lo; i < hi; ++i)
                    if ((data[i] >= 0.0f) != (data[i + 1] >= 0.0f)) { pos = i; break; }

                if (! slices.empty() && pos - slices.back() < (int) (sampleRate * 0.02)) continue;
                slices.push_back (pos);
                last = f;
            }
        }

        return slices;
    }

    // --------------------------------------------------------------- editor
    // Compact parameter panel: rotary/choice/toggle per parameter, laid out in
    // a grid. Used instead of writing four bespoke editors.
    class ParamPanel : public juce::Component
    {
    public:
        ParamPanel (juce::AudioProcessorValueTreeState& state, int columns = 6)
            : apvts (state), cols (columns)
        {
            for (auto* p : apvts.processor.getParameters())
            {
                auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p);
                if (withId == nullptr) continue;

                if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p))
                {
                    auto* box = new juce::ComboBox();
                    box->addItemList (choice->choices, 1);
                    addAndMakeVisible (box);
                    combos.add (box);
                    comboAttachments.add (new juce::AudioProcessorValueTreeState::ComboBoxAttachment (apvts, withId->paramID, *box));
                    labels.add (new juce::Label ({}, withId->name));
                    addAndMakeVisible (labels.getLast());
                    kinds.add (2);
                }
                else if (dynamic_cast<juce::AudioParameterBool*> (p) != nullptr)
                {
                    auto* toggle = new juce::ToggleButton (withId->name);
                    addAndMakeVisible (toggle);
                    toggles.add (toggle);
                    buttonAttachments.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (apvts, withId->paramID, *toggle));
                    kinds.add (1);
                }
                else
                {
                    auto* slider = new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag,
                                                     juce::Slider::TextBoxBelow);
                    slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 15);
                    addAndMakeVisible (slider);
                    sliders.add (slider);
                    sliderAttachments.add (new juce::AudioProcessorValueTreeState::SliderAttachment (apvts, withId->paramID, *slider));
                    labels.add (new juce::Label ({}, withId->name));
                    labels.getLast()->setJustificationType (juce::Justification::centred);
                    addAndMakeVisible (labels.getLast());
                    kinds.add (0);
                }
            }

            setSize (180 * cols, 110 * juce::jmax (1, (kinds.size() + cols - 1) / cols));
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff14161a));
        }

        void resized() override
        {
            if (cols <= 0)
                return;

            const int cw = 180, ch = 110;
            const int w = juce::jmax (cw, getWidth() / juce::jmax (1, cols));
            int i = 0, sliderIndex = 0, toggleIndex = 0, comboIndex = 0, labelIndex = 0;

            for (int k = 0; k < kinds.size(); ++k)
            {
                const int col = i % cols, row = i / cols;
                juce::Rectangle<int> cell (col * w, row * ch, w, ch);

                if (kinds[k] == 0)
                {
                    labels[labelIndex++]->setBounds (cell.removeFromTop (16));
                    sliders[sliderIndex++]->setBounds (cell.reduced (6));
                }
                else if (kinds[k] == 1)
                {
                    toggles[toggleIndex++]->setBounds (cell.reduced (10, 30));
                }
                else
                {
                    labels[labelIndex++]->setBounds (cell.removeFromTop (16));
                    combos[comboIndex++]->setBounds (cell.withSizeKeepingCentre (cell.getWidth() - 20, 26));
                }

                ++i;
            }
        }

    private:
        juce::AudioProcessorValueTreeState& apvts;
        int cols;
        juce::OwnedArray<juce::AudioProcessorValueTreeState::SliderAttachment> sliderAttachments;
        juce::OwnedArray<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAttachments;
        juce::OwnedArray<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAttachments;
        juce::OwnedArray<juce::Slider> sliders;
        juce::OwnedArray<juce::ComboBox> combos;
        juce::OwnedArray<juce::ToggleButton> toggles;
        juce::OwnedArray<juce::Label> labels;
        juce::Array<int> kinds; // 0 slider, 1 toggle, 2 combo
    };

    inline void applyDarkLookAndFeel (juce::LookAndFeel_V4& lnf)
    {
        lnf.setColourScheme ({ juce::Colour (0xff14161a), juce::Colour (0xff1e2228),
                               juce::Colour (0xff2a3038), juce::Colour (0xffd7dce3),
                               juce::Colour (0xff6ee7b7), juce::Colour (0xff1e2228),
                               juce::Colour (0xffd7dce3), juce::Colour (0xff2a3038),
                               juce::Colour (0xff6ee7b7) });
        lnf.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xff6ee7b7));
        lnf.setColour (juce::Slider::thumbColourId, juce::Colour (0xffd7dce3));
        lnf.setColour (juce::Label::textColourId, juce::Colour (0xff9aa4b2));
    }
}
