#include "SampleAnalysis.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace romp
{
    namespace
    {
        int nextPowerOfTwo (int n)
        {
            int p = 1;

            while (p < n)
                p <<= 1;

            return p;
        }
    }

    int detectRootNote (const juce::AudioBuffer<float>& buffer, double sampleRate)
    {
        if (buffer.getNumSamples() < 512 || sampleRate < 8000.0)
            return -1;

        const int total = buffer.getNumSamples();
        const int channels = juce::jmax (1, buffer.getNumChannels());

        // Skip the attack; decay/sustain is where the pitch is stable.
        const int skip = juce::jmin (total / 5, (int) (0.05 * sampleRate));
        int fftSize = nextPowerOfTwo (juce::jmin (32768, total));

        while (fftSize > total && fftSize > 2048)
            fftSize >>= 1;

        if (fftSize < 2048)
            return -1;

        const int start = juce::jmax (0, juce::jmin (total - fftSize, skip));
        const int order = (int) std::lround (std::log2 ((double) fftSize));

        std::vector<float> data ((size_t) fftSize * 2, 0.0f);

        double mean = 0.0;

        for (int i = 0; i < fftSize; ++i)
        {
            double s = 0.0;

            for (int ch = 0; ch < channels; ++ch)
                s += buffer.getSample (ch, start + i);

            mean += s / channels;
        }

        mean /= (double) fftSize;

        for (int i = 0; i < fftSize; ++i)
        {
            double s = 0.0;

            for (int ch = 0; ch < channels; ++ch)
                s += buffer.getSample (ch, start + i);

            s = s / channels - mean;
            const double w = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                   * (double) i / (double) (fftSize - 1));
            data[(size_t) i] = (float) (s * w);
        }

        juce::dsp::FFT fft (order);
        fft.performFrequencyOnlyForwardTransform (data.data());

        const int half = fftSize / 2;
        const double binHz = sampleRate / (double) fftSize;
        const int loBin = juce::jmax (1, (int) std::floor (25.0 / binHz));
        const int hiBin = juce::jmin (half - 1, (int) std::ceil (2500.0 / binHz));

        if (hiBin <= loBin + 2)
            return -1;

        // Strongest spectral peak, then walk down to a subharmonic when the
        // fundamental is present but weaker than its 2nd/3rd harmonic. This
        // works for a pure sine (no harmonics) and for harmonic instruments.
        double bestMag = 0.0;
        int bestBin = loBin;

        for (int b = loBin; b <= hiBin; ++b)
        {
            const double m = (double) data[(size_t) b];

            if (m > bestMag)
            {
                bestMag = m;
                bestBin = b;
            }
        }

        if (bestMag <= 0.0)
            return -1;

        auto magnitudeNear = [&] (int bin)
        {
            double m = 0.0;

            for (int b = juce::jmax (loBin, bin - 1); b <= juce::jmin (hiBin, bin + 1); ++b)
                m = juce::jmax (m, (double) data[(size_t) b]);

            return m;
        };

        for (int div = 2; div <= 4; ++div)
        {
            const int cand = bestBin / div;

            if (cand < loBin)
                break;

            const double m = magnitudeNear (cand);

            if (m > bestMag * 0.22)
            {
                bestBin = cand;
                bestMag = m;
                break;
            }
        }

        double bandSum = 0.0;

        for (int b = loBin; b <= hiBin; ++b)
            bandSum += (double) data[(size_t) b];

        const double bandMean = bandSum / (double) (hiBin - loBin + 1);

        // Reject flat/noisy material: a note puts far more energy in one bin
        // than the average of the band.
        if (bestMag < bandMean * 3.0)
            return -1;

        // Parabolic interpolation around the peak.
        double offset = 0.0;

        if (bestBin > 1 && bestBin < half - 1)
        {
            const double y0 = (double) data[(size_t) bestBin - 1];
            const double y1 = (double) data[(size_t) bestBin];
            const double y2 = (double) data[(size_t) bestBin + 1];
            const double denom = y0 - 2.0 * y1 + y2;

            if (std::abs (denom) > 1.0e-12)
                offset = 0.5 * (y0 - y2) / denom;
        }

        const double f0 = ((double) bestBin + offset) * binHz;

        if (f0 < 20.0 || f0 > 4000.0)
            return -1;

        return juce::jlimit (0, 127, (int) std::lround (69.0 + 12.0 * std::log2 (f0 / 440.0)));
    }

    int detectRootNoteFromFile (const juce::File& file, juce::AudioFormatManager& formats,
                                int maxSamples)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
            return -1;

        const int n = (int) juce::jmin<juce::int64> (reader->lengthInSamples, maxSamples);
        const int ch = (int) juce::jmax (1, (int) reader->numChannels);

        juce::AudioBuffer<float> buffer (ch, n);
        reader->read (&buffer, 0, n, 0, true, true);

        return detectRootNote (buffer, reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0);
    }
}
