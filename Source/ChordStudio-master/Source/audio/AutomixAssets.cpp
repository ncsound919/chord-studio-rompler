#include "audio/AutomixAssets.h"

#include "music/TrackRole.h"

#include <algorithm>
#include <cmath>

namespace cs::automix
{
    std::vector<float> monoAtRate (const juce::AudioBuffer<float>& audio, double sourceRate, double targetRate)
    {
        if (audio.getNumChannels() < 1 || audio.getNumSamples() < 1 || ! (sourceRate > 0.0) || ! (targetRate > 0.0))
            return {};

        const int n = audio.getNumSamples();
        const int chans = audio.getNumChannels();

        // Mono sum (mean, so a centred mono source keeps its level).
        juce::AudioBuffer<float> mono (1, n);
        mono.clear();

        for (int c = 0; c < chans; ++c)
            mono.addFrom (0, 0, audio, c, 0, n, 1.0f / (float) chans);

        const double ratio = sourceRate / targetRate;   // input samples per output sample

        if (ratio > 1.0)
        {
            // Two cascaded 2nd-order Butterworth low-passes at 45% of the new
            // rate: 24 dB/oct, enough that 16 kHz hats do not fold back into
            // the 5-10 kHz range the de-esser analysis reads.
            const auto coeffs = juce::IIRCoefficients::makeLowPass (sourceRate, 0.45 * targetRate);

            for (int pass = 0; pass < 2; ++pass)
            {
                juce::IIRFilter lp;
                lp.setCoefficients (coeffs);
                lp.processSamples (mono.getWritePointer (0), n);
            }
        }

        const int frames = (int) std::floor ((double) n / ratio);

        if (frames < 1)
            return {};

        std::vector<float> out ((size_t) frames, 0.0f);

        if (std::abs (ratio - 1.0) < 1e-9)
        {
            std::copy (mono.getReadPointer (0), mono.getReadPointer (0) + frames, out.begin());
        }
        else
        {
            juce::LagrangeInterpolator interp;
            interp.process (ratio, mono.getReadPointer (0), out.data(), frames, n, 0);
        }

        return out;
    }

    MonoStreamResampler::MonoStreamResampler (double sourceRate, double targetRate)
        : ratio (sourceRate > 0.0 && targetRate > 0.0 ? sourceRate / targetRate : 1.0),
          filtering (ratio > 1.0)
    {
        if (filtering)
        {
            const auto coeffs = juce::IIRCoefficients::makeLowPass (sourceRate, 0.45 * targetRate);
            lp1.setCoefficients (coeffs);
            lp2.setCoefficients (coeffs);
        }
    }

    void MonoStreamResampler::push (const juce::AudioBuffer<float>& block, int numSamples, std::vector<float>& out)
    {
        const int chans = block.getNumChannels();

        if (numSamples <= 0 || chans < 1)
            return;

        const size_t base = pending.size();
        pending.resize (base + (size_t) numSamples, 0.0f);
        float* dst = pending.data() + base;

        for (int c = 0; c < chans; ++c)
        {
            const float* src = block.getReadPointer (c);

            for (int i = 0; i < numSamples; ++i)
                dst[i] += src[i] / (float) chans;
        }

        if (filtering)
        {
            lp1.processSamples (dst, numSamples);
            lp2.processSamples (dst, numSamples);
        }

        // Produce only what the buffered input fully supports; the
        // interpolator keeps its own history, so the rest waits for more input.
        const int available = (int) pending.size();
        const int produce = (int) std::floor ((double) (available - 4) / ratio);

        if (produce <= 0)
            return;

        const size_t outBase = out.size();
        out.resize (outBase + (size_t) produce);
        const int used = interp.process (ratio, pending.data(), out.data() + outBase, produce, available, 0);
        pending.erase (pending.begin(), pending.begin() + std::clamp (used, 0, available));
    }

    void MonoStreamResampler::finish (std::vector<float>& out)
    {
        const int available = (int) pending.size();
        const int produce = (int) std::floor ((double) available / ratio);

        if (produce > 0)
        {
            const size_t outBase = out.size();
            out.resize (outBase + (size_t) produce);
            interp.process (ratio, pending.data(), out.data() + outBase, produce, available, 0);
        }

        pending.clear();
    }

    StemPcm encodeMonoPcm16 (const float* mono, int frames, double sampleRate)
    {
        StemPcm out;

        if (mono == nullptr || frames < 1)
            return out;

        juce::MemoryBlock pcm ((size_t) frames * 2, true);
        auto* bytes = static_cast<juce::uint8*> (pcm.getData());
        float peak = 0.0f;

        for (int i = 0; i < frames; ++i)
        {
            const float v = juce::jlimit (-1.0f, 1.0f, std::isfinite (mono[i]) ? mono[i] : 0.0f);
            peak = juce::jmax (peak, std::abs (v));
            const auto u = (juce::uint16) (juce::int16) juce::roundToInt (v * 32767.0f);
            bytes[(size_t) i * 2] = (juce::uint8) (u & 0xff);
            bytes[(size_t) i * 2 + 1] = (juce::uint8) (u >> 8);
        }

        out.pcm16Base64 = juce::Base64::toBase64 (pcm.getData(), pcm.getSize());
        out.frames = frames;
        out.sampleRate = sampleRate;
        out.peak = peak;
        return out;
    }

    StemPcm encodeStemForAutomix (const juce::AudioBuffer<float>& audio, double sourceRate,
                                  double targetRate, int maxFrames)
    {
        if (maxFrames < 1)
            return {};

        const auto mono = monoAtRate (audio, sourceRate, targetRate);
        return encodeMonoPcm16 (mono.data(), juce::jmin ((int) mono.size(), maxFrames), targetRate);
    }

    std::vector<int> chooseAnalysisWindows (const std::vector<std::vector<bool>>& activity,
                                            int windowBlocks, int budgetBlocks)
    {
        size_t blocks = 0;

        for (const auto& a : activity)
            blocks = std::max (blocks, a.size());

        if (blocks == 0 || windowBlocks < 1 || budgetBlocks < windowBlocks)
            return {};

        if ((int) blocks <= budgetBlocks)
            return { 0 };

        const int total = (int) blocks;
        const int maxWindows = budgetBlocks / windowBlocks;
        const auto activeAt = [&] (size_t s, int b) { return b < (int) activity[s].size() && activity[s][(size_t) b]; };

        // Each stem wants to be heard for up to `quota` blocks: enough to be
        // represented, not so much that one busy stem takes the whole budget.
        const int quota = std::max (windowBlocks, budgetBlocks / 3);
        std::vector<int> need (activity.size(), 0);

        for (size_t s = 0; s < activity.size(); ++s)
        {
            int on = 0;

            for (int b = 0; b < total; ++b)
                on += activeAt (s, b) ? 1 : 0;

            need[s] = std::min (on, quota);
        }

        std::vector<bool> taken ((size_t) total, false);
        std::vector<int> chosen;

        for (int w = 0; w < maxWindows; ++w)
        {
            int best = -1;
            long bestGain = -1, bestDensity = -1;

            for (int start = 0; start + windowBlocks <= total; ++start)
            {
                bool overlaps = false;

                for (int b = start; b < start + windowBlocks && ! overlaps; ++b)
                    overlaps = taken[(size_t) b];

                if (overlaps)
                    continue;

                long gain = 0, density = 0;

                for (size_t s = 0; s < activity.size(); ++s)
                {
                    int on = 0;

                    for (int b = start; b < start + windowBlocks; ++b)
                        on += activeAt (s, b) ? 1 : 0;

                    gain += std::min (on, need[s]);
                    density += on;
                }

                // Most unheard material first; then the densest (the "typical"
                // full arrangement); then the earliest, for determinism.
                if (gain > bestGain || (gain == bestGain && density > bestDensity))
                {
                    best = start;
                    bestGain = gain;
                    bestDensity = density;
                }
            }

            if (best < 0 || bestDensity <= 0)
                break;

            for (int b = best; b < best + windowBlocks; ++b)
                taken[(size_t) b] = true;

            for (size_t s = 0; s < activity.size(); ++s)
                for (int b = best; b < best + windowBlocks; ++b)
                    if (activeAt (s, b) && need[s] > 0)
                        --need[s];

            chosen.push_back (best);
        }

        std::sort (chosen.begin(), chosen.end());
        return chosen;
    }

    juce::String automixRoleHintForChannel (int channel)
    {
        if (channel < 0 || channel >= cs::kRoleCount)
            return {};

        switch ((cs::TrackRole) channel)
        {
            case cs::TrackRole::Bass:    return "bass";
            case cs::TrackRole::Piano:   return "keys";
            case cs::TrackRole::Guitar:  return "guitar";
            case cs::TrackRole::Synth:   return "keys";
            case cs::TrackRole::Pads:    return "pad";
            case cs::TrackRole::Strings: return "pad";
            case cs::TrackRole::Lead:    return "sample";   // the melodic focus of an instrumental
            case cs::TrackRole::Rhythm:  return "keys";     // comping
        }

        return {};
    }

    // ------------------------------------------------------------------------

    bool isAutomixIrFile (const juce::File& file)
    {
        const auto dir = file.getParentDirectory();
        return dir.getFileName() == "IR" && dir.getParentDirectory().getFileName() == "Automix";
    }

    namespace
    {
        bool isOverlayReverbSlot (const juce::XmlElement& slot)
        {
            const auto name = slot.getStringAttribute ("name").removeCharacters (" ").toLowerCase();
            return slot.hasTagName ("slot") && name.contains ("overlay") && name.contains ("reverb");
        }

        // Visits every Overlay Reverb slot's decoded state; `edit` returns true
        // when it changed the state, which is then re-encoded into the slot.
        template <typename Fn>
        void forEachReverbState (juce::XmlElement& project, Fn&& edit)
        {
            std::function<void (juce::XmlElement&)> walk = [&] (juce::XmlElement& e)
            {
                if (isOverlayReverbSlot (e))
                {
                    juce::MemoryBlock block;

                    if (block.fromBase64Encoding (e.getStringAttribute ("state")))
                        if (auto state = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()))
                            if (edit (*state))
                            {
                                juce::MemoryBlock updated;
                                juce::AudioProcessor::copyXmlToBinary (*state, updated);
                                e.setAttribute ("state", updated.toBase64Encoding());
                            }
                }

                for (auto* child : e.getChildIterator())
                    walk (*child);
            };

            walk (project);
        }
    }

    juce::String carryAutomixIrs (juce::XmlElement& project, const juce::File& irDir, int& carried)
    {
        carried = 0;
        juce::StringArray failed;

        forEachReverbState (project, [&] (juce::XmlElement& state)
        {
            const auto path = state.getStringAttribute ("irPath");

            if (path.isEmpty() || ! juce::File::isAbsolutePath (path))
                return false;

            const juce::File source (path);

            if (! source.existsAsFile() || ! isAutomixIrFile (source) || source.getParentDirectory() == irDir)
                return false;

            if (! irDir.isDirectory() && ! irDir.createDirectory().wasOk())
            {
                failed.addIfNotAlreadyThere (irDir.getFullPathName());
                return false;
            }

            const auto target = irDir.getChildFile (source.getFileName());

            if (! source.copyFileTo (target))
            {
                failed.addIfNotAlreadyThere (source.getFileName());
                return false;
            }

            state.setAttribute ("irPath", target.getFullPathName());
            ++carried;
            return true;
        });

        return failed.isEmpty() ? juce::String()
                                : "could not copy automix IR(s) into the project: " + failed.joinIntoString (", ");
    }

    int repairAutomixIrs (juce::XmlElement& project, const juce::File& irDir)
    {
        int fixed = 0;

        forEachReverbState (project, [&] (juce::XmlElement& state)
        {
            const auto path = state.getStringAttribute ("irPath");

            if (path.isEmpty())
                return false;

            // Only an absolute path that no longer resolves is repaired; a
            // relative one would trip JUCE's File assertion, so read the name
            // as text rather than through juce::File.
            if (juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile())
                return false;

            const auto name = path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);

            if (name.isEmpty() || ! juce::File::createLegalFileName (name).equalsIgnoreCase (name))
                return false;

            const auto candidate = irDir.getChildFile (name);

            if (! candidate.existsAsFile())
                return false;

            state.setAttribute ("irPath", candidate.getFullPathName());
            ++fixed;
            return true;
        });

        return fixed;
    }
}
