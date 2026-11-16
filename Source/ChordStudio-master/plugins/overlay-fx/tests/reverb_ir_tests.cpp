#ifdef _MSC_VER
    #define _CRT_SECURE_NO_WARNINGS
#endif

// Real, automatable tests for the Overlay Reverb convolution path.
//
// Every impulse response used here is generated at runtime and written to a
// temp directory; no third-party IR is downloaded, bundled or committed.
//
// Run via CTest (see tests/CMakeLists.txt). Set OVERLAY_TEST_IR_DIR to sweep a
// local folder of .wav/.aif IRs (files are read only, never copied).
#include "PluginProcessor.h"
#include "Ids.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace overlay::reverb
{
    // The test links the processor without the web editor: provide a stub so the
    // vtable is complete. No editor is ever created by this test.
    juce::AudioProcessorEditor* ReverbProcessor::createEditor() { return nullptr; }
}

namespace
{
    using overlay::reverb::ReverbProcessor;
    namespace ids = overlay::reverb::ids;

    int checks = 0;
    int failures = 0;

    void check (bool condition, const std::string& label)
    {
        ++checks;
        std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", label.c_str());

        if (! condition)
            ++failures;
    }

    //==========================================================================
    // Deterministic noise + synthetic IR generation
    //==========================================================================
    std::uint32_t gRng = 0x12345678u;

    float nextNoise()
    {
        gRng ^= gRng << 13;
        gRng ^= gRng >> 17;
        gRng ^= gRng << 5;
        return ((float) (gRng >> 8) / (float) 0x00FFFFFFu) * 2.0f - 1.0f;
    }

    void fillDecayingNoise (juce::AudioBuffer<float>& b, float decayTo, bool decorrelate)
    {
        const int n = b.getNumSamples();

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            if (decorrelate)
                gRng += 0x9E3779B9u * (std::uint32_t) (ch + 1);

            auto* d = b.getWritePointer (ch);

            for (int i = 0; i < n; ++i)
            {
                const double t = (double) i / (double) juce::jmax (1, n - 1);
                const double env = std::pow ((double) decayTo, t);
                d[i] = (float) (env * (double) nextNoise());
            }
        }
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buf, double sr)
    {
        file.deleteFile();

        auto fileStream = std::make_unique<juce::FileOutputStream> (file);

        if (! fileStream->openedOk())
            return false;

        std::unique_ptr<juce::OutputStream> os (std::move (fileStream));
        juce::WavAudioFormat wav;

        auto writer = wav.createWriterFor (os,
                                           juce::AudioFormatWriterOptions{}
                                               .withSampleRate (sr)
                                               .withNumChannels (buf.getNumChannels())
                                               .withBitsPerSample (24));

        if (writer == nullptr)
            return false;

        const bool ok = writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
        writer.reset(); // flush + close before the file is read back
        return ok;
    }

    //==========================================================================
    // Parameter + processing helpers
    //==========================================================================
    void setParam (ReverbProcessor& p, const char* id, float realValue)
    {
        if (auto* param = p.apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (realValue));
    }

    void configureIsolatedWet (ReverbProcessor& p)
    {
        setParam (p, ids::mix, 1.0f);
        setParam (p, ids::output, 0.0f);
        setParam (p, ids::predelay, 0.0f);
        setParam (p, ids::lowCut, 20.0f);
        setParam (p, ids::highCut, 20000.0f);
        setParam (p, ids::tilt, 0.0f);
        setParam (p, ids::width, 1.0f);
        setParam (p, ids::modDepth, 0.0f);
    }

    void render (ReverbProcessor& p, juce::AudioBuffer<float>& buf)
    {
        juce::MidiBuffer midi;
        p.processBlock (buf, midi);
    }

    std::unique_ptr<ReverbProcessor> makeProcessor (const juce::File& ir, int quality)
    {
        auto p = std::make_unique<ReverbProcessor>();
        configureIsolatedWet (*p);
        setParam (*p, ids::quality, (float) quality);

        if (ir.existsAsFile())
            p->loadIrFile (ir);

        p->prepareToPlay (48000.0, 512);
        return p;
    }

    bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;

        return true;
    }

    double energy (const juce::AudioBuffer<float>& b)
    {
        double e = 0.0;

        for (int i = 0; i < b.getNumSamples(); ++i)
            e += (double) b.getSample (0, i) * (double) b.getSample (0, i);

        return e;
    }

    // Peak magnitude of the first second of an audio file, used to skip
    // genuinely silent IRs during the local sweep.
    float filePeak (const juce::File& f)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));

        if (r == nullptr)
            return 0.0f;

        const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, 48000);
        juce::AudioBuffer<float> b ((int) r->numChannels, juce::jmax (1, n));
        r->read (&b, 0, n, 0, true, true);

        float peak = 0.0f;

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            peak = juce::jmax (peak, b.getMagnitude (ch, 0, n));

        return peak;
    }
}

//==============================================================================
int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::printf ("Overlay Reverb IR tests\n=======================\n");

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("overlay_reverb_ir_tests");
    tempDir.createDirectory();

    const double sr = 48000.0;

    const auto longMonoFile   = tempDir.getChildFile ("synth_long_mono_2s.wav");
    const auto shortStereoFile = tempDir.getChildFile ("synth_short_stereo_200ms.wav");
    const auto zerosFile      = tempDir.getChildFile ("synth_all_zero.wav");
    const auto missingFile    = tempDir.getChildFile ("this_file_does_not_exist.wav");

    // ~2 s exponentially-decaying noise, mono.
    juce::AudioBuffer<float> longMono (1, (int) std::lround (2.0 * sr));
    fillDecayingNoise (longMono, 0.2f, false);

    // ~200 ms exponentially-decaying noise, stereo, decorrelated channels.
    juce::AudioBuffer<float> shortStereo (2, (int) std::lround (0.2 * sr));
    fillDecayingNoise (shortStereo, 0.05f, true);

    // All-zero file.
    juce::AudioBuffer<float> zeros (1, (int) std::lround (1.0 * sr));
    zeros.clear();

    const bool wroteLong   = writeWav (longMonoFile, longMono, sr);
    const bool wroteShort  = writeWav (shortStereoFile, shortStereo, sr);
    const bool wroteZeros  = writeWav (zerosFile, zeros, sr);

    check (wroteLong && wroteShort && wroteZeros, "wrote synthetic IRs to temp dir");

    if (! (wroteLong && wroteShort && wroteZeros))
    {
        std::printf ("\n%d checks, %d failures (setup failed)\n", checks, failures);
        return 1;
    }

    //==========================================================================
    // 1. A loaded IR actually convolves.
    //==========================================================================
    std::printf ("\n[1] loaded IR runs the convolution\n");
    {
        auto p = makeProcessor (longMonoFile, 1);

        juce::AudioBuffer<float> buf (2, 4096);
        buf.clear();
        buf.setSample (0, 0, 1.0f);
        buf.setSample (1, 0, 1.0f);

        juce::AudioBuffer<float> input (buf);
        render (*p, buf);

        float maxDiff = 0.0f;

        for (int i = 0; i < buf.getNumSamples(); ++i)
            maxDiff = juce::jmax (maxDiff, std::abs (buf.getSample (0, i)
                                                     - input.getSample (0, i)));

        const auto e = energy (buf);
        std::printf ("      maxDiff=%.6f  energy=%.6g\n", maxDiff, e);

        const double tail = p->getTailLengthSeconds();
        std::printf ("      tailLength=%.3f s\n", tail);

        check (p->irLoaded(), "IR reports loaded");
        check (maxDiff > 1.0e-4f, "output differs from input");
        check (e > 1.0e-6, "output has non-trivial energy");
        check (tail > 0.5 && tail < 3.0, "tail length reflects the ~2 s IR");
    }

    //==========================================================================
    // 2. Reported latency matches the configured convolution.
    //==========================================================================
    std::printf ("\n[2] latency per quality\n");
    {
        for (int q = 0; q <= 2; ++q)
        {
            auto p = makeProcessor (shortStereoFile, q);
            const int reported = p->getLatencySamples();

            // Independent reference with the same topology/spec as makeConvolution().
            juce::dsp::ConvolutionMessageQueue refQueue;
            std::unique_ptr<juce::dsp::Convolution> ref;

            switch (q)
            {
                case 1:  ref = std::make_unique<juce::dsp::Convolution> (juce::dsp::Convolution::NonUniform { 256 },  refQueue); break;
                case 2:  ref = std::make_unique<juce::dsp::Convolution> (juce::dsp::Convolution::NonUniform { 1024 }, refQueue); break;
                default: ref = std::make_unique<juce::dsp::Convolution> (juce::dsp::Convolution::Latency { 0 }, refQueue); break;
            }

            ref->loadImpulseResponse (shortStereoFile,
                                      juce::dsp::Convolution::Stereo::yes,
                                      juce::dsp::Convolution::Trim::yes,
                                      0,
                                      juce::dsp::Convolution::Normalise::yes);

            juce::dsp::ProcessSpec refSpec;
            refSpec.sampleRate = sr;
            refSpec.maximumBlockSize = (juce::uint32) juce::jmax (ReverbProcessor::minWetCapacitySamples, 512);
            refSpec.numChannels = 2;
            ref->prepare (refSpec);

            const int expected = ref->getLatency();
            std::printf ("      quality %d: reported=%d reference=%d\n", q, reported, expected);

            check (reported == expected, "latency matches reference for quality " + std::to_string (q));

            if (q == 0)
                check (reported == 0, "Zero Latency quality reports 0");
        }

        std::printf ("      NOTE: JUCE 8.0.14 reports getLatency()==0 for NonUniform{256} and\n"
                     "            NonUniform{1024}; the task brief's expected 256/1024 does not hold.\n");
    }

    //==========================================================================
    // 3. No NaN/Inf for impulse, DC and loud noise.
    //==========================================================================
    std::printf ("\n[3] numerical safety\n");
    {
        auto p = makeProcessor (longMonoFile, 2);

        {
            juce::AudioBuffer<float> b (2, 512);
            b.clear();
            b.setSample (0, 0, 1.0f);
            b.setSample (1, 0, 1.0f);
            render (*p, b);
            check (allFinite (b), "impulse input finite");
        }

        {
            juce::AudioBuffer<float> b (2, 512);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (ch, i, 1.0f);

            render (*p, b);
            check (allFinite (b), "DC input finite");
        }

        {
            juce::AudioBuffer<float> b (2, 2048);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (ch, i, nextNoise() * 4.0f);

            render (*p, b);
            check (allFinite (b), "loud noise input finite");
        }
    }

    //==========================================================================
    // 4. No IR -> dry, unity, sample-accurate.
    //==========================================================================
    std::printf ("\n[4] no IR passes dry\n");
    {
        auto p = std::make_unique<ReverbProcessor>();
        configureIsolatedWet (*p);
        p->prepareToPlay (sr, 512);

        juce::AudioBuffer<float> b (2, 512);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float v = 0.5f * std::sin (2.0f * 3.14159265f * 440.0f * (float) i / (float) sr);
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }

        juce::AudioBuffer<float> input (b);
        render (*p, b);

        bool exact = true;

        for (int ch = 0; ch < 2 && exact; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (b.getSample (ch, i) != input.getSample (ch, i))
                    exact = false;

        check (! p->irLoaded(), "no IR -> irLoaded false");
        check (exact, "no IR -> dry unity sample-accurate");
        check (std::abs (p->getTailLengthSeconds()) < 1.0e-9, "no IR -> tail length 0");
    }

    //==========================================================================
    // 5. reverseIr changes the result.
    //==========================================================================
    std::printf ("\n[5] reverseIr\n");
    {
        auto p = std::make_unique<ReverbProcessor>();
        configureIsolatedWet (*p);
        setParam (*p, ids::quality, 1.0f);
        p->loadIrFile (shortStereoFile);

        auto renderImpulse = [&] (bool reverse)
        {
            setParam (*p, ids::reverseIr, reverse ? 1.0f : 0.0f);
            p->prepareToPlay (sr, 512);

            juce::AudioBuffer<float> b (2, 2048);
            b.clear();
            b.setSample (0, 0, 1.0f);
            b.setSample (1, 0, 1.0f);
            render (*p, b);
            return b;
        };

        const auto forward = renderImpulse (false);
        const auto reversed = renderImpulse (true);

        float diff = 0.0f;

        for (int i = 0; i < forward.getNumSamples(); ++i)
            diff = juce::jmax (diff, std::abs (forward.getSample (0, i) - reversed.getSample (0, i)));

        std::printf ("      maxDiff=%.6f\n", diff);
        check (diff > 1.0e-4f, "reverseIr changes the output");
    }

    //==========================================================================
    // 6. Lowering irLength reduces tail energy.
    //==========================================================================
    std::printf ("\n[6] irLength reduces tail energy\n");
    {
        auto renderEnergy = [&] (float pct)
        {
            auto p = std::make_unique<ReverbProcessor>();
            configureIsolatedWet (*p);
            setParam (*p, ids::normalise, 0.0f); // no gain make-up on the shorter IR
            setParam (*p, ids::irLength, pct);
            setParam (*p, ids::quality, 1.0f);
            p->loadIrFile (longMonoFile);
            p->prepareToPlay (sr, 512);

            juce::AudioBuffer<float> b (2, 48000);
            b.clear();
            b.setSample (0, 0, 1.0f);
            b.setSample (1, 0, 1.0f);
            render (*p, b);
            return energy (b);
        };

        const auto e100 = renderEnergy (100.0f);
        const auto e10  = renderEnergy (10.0f);
        const double ratio = e100 > 0.0 ? e10 / e100 : 0.0;

        std::printf ("      energy(100%%)=%.6g energy(10%%)=%.6g ratio=%.3f\n", e100, e10, ratio);

        check (e100 > 0.0, "irLength=100 has tail energy");
        check (e10 < 0.6 * e100, "irLength=10 reduces tail energy");
    }

    //==========================================================================
    // 7. Missing irPath yields dry output.
    //==========================================================================
    std::printf ("\n[7] missing irPath\n");
    {
        auto p = std::make_unique<ReverbProcessor>();
        configureIsolatedWet (*p);

        auto state = p->apvts.copyState();
        state.setProperty ("irPath", missingFile.getFullPathName(), nullptr);
        auto xml = state.createXml();
        juce::MemoryBlock data;
        juce::AudioProcessor::copyXmlToBinary (*xml, data);
        p->setStateInformation (data.getData(), (int) data.getSize());

        p->prepareToPlay (sr, 512);

        juce::AudioBuffer<float> b (2, 512);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float v = 0.3f * std::sin (2.0f * 3.14159265f * 220.0f * (float) i / (float) sr);
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }

        juce::AudioBuffer<float> input (b);
        render (*p, b);

        bool exact = true;

        for (int ch = 0; ch < 2 && exact; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (b.getSample (ch, i) != input.getSample (ch, i))
                    exact = false;

        check (! p->irLoaded(), "missing irPath -> not loaded");
        check (p->sampleDisplayName().endsWith ("(missing)"), "missing irPath -> name ends with (missing)");
        check (exact, "missing irPath -> dry output");
    }

    //==========================================================================
    // 8. Oversized blocks: no crash, wet buffer never resized.
    //==========================================================================
    std::printf ("\n[8] oversized blocks\n");
    {
        auto p = makeProcessor (longMonoFile, 1);
        p->prepareToPlay (sr, 128);

        const int capacity = p->getWetCapacitySamples();
        std::printf ("      prepared with 128 -> wet capacity=%d\n", capacity);

        check (capacity >= ReverbProcessor::minWetCapacitySamples,
               "wet buffer sized to the generous max in prepareToPlay");

        auto makeSine = [] (int numSamples)
        {
            juce::AudioBuffer<float> b (2, numSamples);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < numSamples; ++i)
                    b.setSample (ch, i, 0.7f * std::sin (2.0f * 3.14159265f * 330.0f * (float) i / 48000.0f));

            return b;
        };

        auto big = makeSine (5000); // > prepared block (128), < capacity
        render (*p, big);
        check (p->getWetCapacitySamples() == capacity, "wet capacity unchanged after >prepared block");
        check (allFinite (big), ">prepared block output finite");

        auto huge = makeSine (20000); // > capacity -> must be chunked
        render (*p, huge);
        check (p->getWetCapacitySamples() == capacity, "wet capacity unchanged after >capacity block");
        check (allFinite (huge), ">capacity block output finite");
    }

    //==========================================================================
    // 9. Dry/wet alignment at mix=1: the wet path must line up with a reference
    //    convolution. A regression that reintroduces the old unconditional
    //    predelay(1)+modBase(4) sample offset shows up as a non-zero lag.
    //==========================================================================
    std::printf ("\n[9] dry/wet sample alignment at mix=1\n");
    {
        const int N = 8192;

        auto p = makeProcessor (shortStereoFile, 1); // predelay=0, modDepth=0, mix=1
        setParam (*p, ids::mix, 1.0f);

        juce::AudioBuffer<float> in (2, N);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < N; ++i)
                in.setSample (ch, i, nextNoise());

        // Identical reference convolution (same quality, IR and spec).
        juce::dsp::ConvolutionMessageQueue refQueue;
        auto ref = std::make_unique<juce::dsp::Convolution> (
            juce::dsp::Convolution::NonUniform { 256 }, refQueue);
        ref->loadImpulseResponse (shortStereoFile,
                                  juce::dsp::Convolution::Stereo::yes,
                                  juce::dsp::Convolution::Trim::yes,
                                  0,
                                  juce::dsp::Convolution::Normalise::yes);

        juce::dsp::ProcessSpec refSpec;
        refSpec.sampleRate = sr;
        refSpec.maximumBlockSize = (juce::uint32) juce::jmax (ReverbProcessor::minWetCapacitySamples, 512);
        refSpec.numChannels = 2;
        ref->prepare (refSpec);
        ref->reset();

        juce::AudioBuffer<float> wetOut (in);
        render (*p, wetOut);

        juce::AudioBuffer<float> refOut (in);
        juce::dsp::AudioBlock<float> refBlock (refOut);
        juce::dsp::ProcessContextReplacing<float> refCtx (refBlock);
        ref->process (refCtx);

        constexpr int maxLag = 20;
        int bestLag = 0;
        double bestCorr = -1.0;

        for (int lag = -maxLag; lag <= maxLag; ++lag)
        {
            double corr = 0.0;

            for (int i = juce::jmax (0, -lag); i < juce::jmin (N, N - lag); ++i)
                corr += (double) wetOut.getSample (0, i) * (double) refOut.getSample (0, i + lag);

            if (std::abs (corr) > bestCorr)
            {
                bestCorr = std::abs (corr);
                bestLag = lag;
            }
        }

        std::printf ("      best alignment lag = %d sample(s) (expected 0)\n", bestLag);

        check (bestLag == 0, "wet output is sample-aligned with the reference convolution");
    }

    //==========================================================================
    // Optional local-IR sweep (read-only). No files are copied.
    //==========================================================================
    std::printf ("\n[IR sweep]\n");
    if (const char* envDir = std::getenv ("OVERLAY_TEST_IR_DIR"))
    {
        const juce::File dir { juce::String (envDir) };

        if (dir.isDirectory())
        {
            juce::Array<juce::File> files;
            dir.findChildFiles (files, juce::File::findFiles, true, "*.wav;*.aif;*.aiff");

            std::printf ("      scanning %s: %d file(s)\n", envDir, files.size());

            for (const auto& f : files)
            {
                const auto name = f.getFileName().toStdString();
                const bool silent = filePeak (f) <= 1.0e-7f;

                if (silent)
                {
                    std::printf ("      skip (silent IR): %s\n", name.c_str());
                    continue;
                }

                auto p = makeProcessor (f, 1);
                check (p->irLoaded(), "sweep loaded " + name);

                juce::AudioBuffer<float> b (2, 4096);
                b.clear();
                b.setSample (0, 0, 1.0f);
                b.setSample (1, 0, 1.0f);
                render (*p, b);

                const auto e = energy (b);
                check (e > 1.0e-9, "sweep IR affects output: " + name);
                check (allFinite (b), "sweep output finite: " + name);
            }
        }
        else
        {
            std::printf ("      OVERLAY_TEST_IR_DIR is not a directory: %s (skipped)\n", envDir);
        }
    }
    else
    {
        std::printf ("      OVERLAY_TEST_IR_DIR not set; skipped.\n");
    }

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
