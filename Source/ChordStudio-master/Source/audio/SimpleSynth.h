#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

namespace cs
{
    // Minimal polyphonic fallback so the app makes sound (and renders WAV)
    // without any plugin loaded. Not a vintage emulation -- just a voice.
    class SimpleSynth
    {
    public:
        void prepare (double newSampleRate)
        {
            sampleRate = newSampleRate;
            allNotesOff();
            reset();
        }

        void reset()
        {
            for (auto& v : voices)
            {
                v.note = -1;
                v.phase = 0.0;
                v.env = Env::Idle;
                v.level = 0.0f;
            }
        }

        void noteOn (int midi, float velocity)
        {
            for (auto& v : voices)
            {
                if (v.note == midi)
                {
                    v.env = Env::Attack;
                    v.velocity = velocity;
                    return;
                }
            }

            for (auto& v : voices)
            {
                if (v.env == Env::Idle || v.env == Env::Release)
                {
                    v.note = midi;
                    v.phase = 0.0;
                    v.velocity = velocity;
                    v.level = 0.0f;
                    v.env = Env::Attack;
                    return;
                }
            }
        }

        void noteOff (int midi)
        {
            for (auto& v : voices)
                if (v.note == midi && v.env != Env::Idle)
                    v.env = Env::Release;
        }

        void allNotesOff()
        {
            for (auto& v : voices)
                if (v.env != Env::Idle)
                    v.env = Env::Release;
        }

        void process (juce::AudioBuffer<float>& buffer, int numSamples)
        {
            const int channels = buffer.getNumChannels();

            for (int i = 0; i < numSamples; ++i)
            {
                float sample = 0.0f;

                for (auto& v : voices)
                {
                    if (v.env == Env::Idle)
                        continue;

                    const double freq = 440.0 * std::pow (2.0, (v.note - 69) / 12.0);
                    const float saw = (float) (2.0 * v.phase - 1.0);
                    const float sine = (float) std::sin (2.0 * juce::MathConstants<double>::pi * v.phase);
                    const float wave = 0.6f * saw + 0.4f * sine;

                    sample += wave * v.level * v.velocity * 0.22f;

                    v.phase += freq / sampleRate;

                    if (v.phase >= 1.0)
                        v.phase -= 1.0;

                    switch (v.env)
                    {
                        case Env::Attack:
                            v.level += 1.0f / (float) (0.005 * sampleRate);
                            if (v.level >= 1.0f) { v.level = 1.0f; v.env = Env::Decay; }
                            break;
                        case Env::Decay:
                            v.level -= (1.0f - 0.6f) / (float) (0.120 * sampleRate);
                            if (v.level <= 0.6f) { v.level = 0.6f; v.env = Env::Sustain; }
                            break;
                        case Env::Sustain:
                            break;
                        case Env::Release:
                            v.level -= 0.6f / (float) (0.200 * sampleRate);
                            if (v.level <= 0.0f) { v.level = 0.0f; v.env = Env::Idle; v.note = -1; }
                            break;
                        case Env::Idle:
                        default:
                            break;
                    }
                }

                for (int ch = 0; ch < channels; ++ch)
                    buffer.addSample (ch, i, sample);
            }
        }

    private:
        enum class Env { Idle, Attack, Decay, Sustain, Release };

        struct Voice
        {
            int note = -1;
            double phase = 0.0;
            float velocity = 0.0f;
            float level = 0.0f;
            Env env = Env::Idle;
        };

        std::array<Voice, 16> voices;
        double sampleRate = 44100.0;
    };
}
