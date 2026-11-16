#pragma once

#include <JuceHeader.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace cs
{
    // MPC-style sampler input: records an audio-input pair (or the engine's own
    // output, "resample") into a buffer allocated up front, so the audio thread
    // never allocates or locks.
    //
    // Threads:
    //  - message thread: prepare, arm, stop, setters, takeRecording, readPeaks
    //  - audio thread:   process (once per device block)
    //
    // Every state change goes through a command the audio thread applies, so
    // Armed -> Recording (audio) and a stop from the UI (message) cannot race.
    // A finished take is handed over with a release/acquire flag; the audio
    // thread never touches the buffer again until the take has been taken.
    class InputSampler
    {
    public:
        enum class State : int { Idle = 0, Armed = 1, Recording = 2 };

        static constexpr int kResample = -1;
        static constexpr int kPrerollSamples = 512;   // ~10 ms kept before the trigger
        static constexpr float kImmediateDb = -60.0f; // at/below: start on arm

        // Message thread, with the device stopped (audioDeviceAboutToStart).
        // A take in progress when the device restarts is kept, not dropped:
        // it is finished at its old rate and the new rate applies once it has
        // been collected.
        void prepare (double newSampleRate, double maxSeconds = 60.0)
        {
            if (prepared.load() && state() == State::Recording && written > 0)
                finish();

            if (takeReady.load (std::memory_order_acquire))
            {
                pendingRate = newSampleRate;
                pendingSeconds = maxSeconds;
                state_.store ((int) State::Idle);
                command.store (kNone);
                return;
            }

            const int capacity = juce::jmax (1, (int) std::ceil (newSampleRate * maxSeconds));
            sr = newSampleRate;

            if (capacity != bufferCapacity)
            {
                buffer.setSize (2, capacity, false, true, false);
                bufferCapacity = capacity;
            }

            preroll.assign ((size_t) kPrerollSamples * 2, 0.0f);
            prerollFill = 0;
            prerollHead = 0;
            written = 0;
            takeLength = 0;
            command.store (kNone);
            takeReady.store (false);
            state_.store ((int) State::Idle);
            prepared.store (true);
        }

        double sampleRate() const noexcept { return sr; }
        // Rate the waiting take was recorded at.
        double takeSampleRate() const noexcept { return takeRate; }
        int capacitySamples() const noexcept { return bufferCapacity; }

        // --- message thread ---------------------------------------------
        // False when there is nothing to record into yet, or a finished take
        // is still waiting to be collected.
        bool arm (bool on)
        {
            if (! prepared.load() || takeReady.load (std::memory_order_acquire))
                return false;

            command.store (on ? kArm : kStop);
            return true;
        }

        void stop() { command.store (kStop); }

        void setThresholdDb (float db) noexcept { thresholdDb.store (juce::jlimit (-60.0f, 0.0f, db)); }
        float getThresholdDb() const noexcept { return thresholdDb.load(); }
        void setSource (int source) noexcept { source_.store (source); }
        int getSource() const noexcept { return source_.load(); }
        void setMonitor (bool on) noexcept { monitor.store (on); }
        bool getMonitor() const noexcept { return monitor.load(); }

        State state() const noexcept { return (State) state_.load(); }
        bool hasTake() const noexcept { return takeReady.load (std::memory_order_acquire); }
        // False until prepare() has run (device never started / not opened with
        // an input). arm() refuses in this state; callers use this to report
        // the real reason rather than blaming a pending take.
        bool isPrepared() const noexcept { return prepared.load(); }
        int recordedSamples() const noexcept { return writtenAtomic.load(); }

        // Moves the finished take out (stereo). True once per take.
        bool takeRecording (juce::AudioBuffer<float>& out)
        {
            if (! takeReady.load (std::memory_order_acquire))
                return false;

            out.setSize (2, juce::jmax (0, takeLength), false, true, false);

            for (int ch = 0; ch < 2; ++ch)
                if (takeLength > 0)
                    out.copyFrom (ch, 0, buffer, ch, 0, takeLength);

            takeReady.store (false, std::memory_order_release);

            if (pendingRate > 0.0)
            {
                const double rate = pendingRate;
                pendingRate = 0.0;
                prepare (rate, pendingSeconds);
            }

            return true;
        }

        // Peak of the selected source since the last read, per side.
        std::pair<float, float> readPeaks() noexcept
        {
            return { peakL.exchange (0.0f), peakR.exchange (0.0f) };
        }

        // --- audio thread -------------------------------------------------
        // `mix` is the engine's finished output for this block: the resample
        // source, and where the monitored input is added.
        void process (const float* const* in, int numIn, juce::AudioBuffer<float>& mix, int n) noexcept
        {
            if (! prepared.load (std::memory_order_relaxed) || n <= 0)
                return;

            applyCommand();

            const int src = source_.load (std::memory_order_relaxed);
            const float* l = nullptr;
            const float* r = nullptr;

            if (src == kResample)
            {
                l = mix.getNumChannels() > 0 ? mix.getReadPointer (0) : nullptr;
                r = mix.getNumChannels() > 1 ? mix.getReadPointer (1) : l;
            }
            else if (src >= 0 && in != nullptr)
            {
                const int c0 = src * 2, c1 = c0 + 1;
                l = c0 < numIn ? in[c0] : nullptr;
                r = c1 < numIn && in[c1] != nullptr ? in[c1] : l;   // mono input: both sides
            }

            meter (l, r, n);

            const auto st = (State) state_.load (std::memory_order_relaxed);

            if (st == State::Armed)
                processArmed (l, r, n);
            else if (st == State::Recording)
                capture (l, r, 0, n);

            // Monitoring the resample source would feed the output back into itself.
            if (monitor.load (std::memory_order_relaxed) && src != kResample && l != nullptr)
            {
                if (mix.getNumChannels() > 0) mix.addFrom (0, 0, l, n);
                if (mix.getNumChannels() > 1) mix.addFrom (1, 0, r, n);
            }
        }

    private:
        enum Command : int { kNone = 0, kArm = 1, kStop = 2 };

        void applyCommand() noexcept
        {
            const int c = command.exchange (kNone, std::memory_order_acq_rel);
            const auto st = (State) state_.load (std::memory_order_relaxed);

            if (c == kArm && st == State::Idle && ! takeReady.load (std::memory_order_acquire))
            {
                written = 0;
                writtenAtomic.store (0);
                prerollFill = 0;
                prerollHead = 0;
                state_.store ((int) State::Armed);
            }
            else if (c == kStop)
            {
                if (st == State::Recording)
                    finish();
                else if (st == State::Armed)
                    state_.store ((int) State::Idle);
            }
        }

        static float sampleAt (const float* p, int i) noexcept { return p != nullptr ? p[i] : 0.0f; }

        void meter (const float* l, const float* r, int n) noexcept
        {
            float pl = 0.0f, pr = 0.0f;

            for (int i = 0; i < n; ++i)
            {
                pl = std::max (pl, std::abs (sampleAt (l, i)));
                pr = std::max (pr, std::abs (sampleAt (r, i)));
            }

            if (pl > peakL.load (std::memory_order_relaxed)) peakL.store (pl, std::memory_order_relaxed);
            if (pr > peakR.load (std::memory_order_relaxed)) peakR.store (pr, std::memory_order_relaxed);
        }

        void processArmed (const float* l, const float* r, int n) noexcept
        {
            const float db = thresholdDb.load (std::memory_order_relaxed);
            const float threshold = db <= kImmediateDb ? 0.0f : juce::Decibels::decibelsToGain (db);

            for (int i = 0; i < n; ++i)
            {
                const float a = sampleAt (l, i), b = sampleAt (r, i);

                if (std::max (std::abs (a), std::abs (b)) >= threshold)
                {
                    // Pre-roll first (oldest first), so the transient's attack
                    // that sat just under the threshold is kept.
                    const int start = (prerollHead - prerollFill + kPrerollSamples) % kPrerollSamples;

                    for (int k = 0; k < prerollFill && written < bufferCapacity; ++k)
                    {
                        const int at = (start + k) % kPrerollSamples;
                        buffer.setSample (0, written, preroll[(size_t) at * 2]);
                        buffer.setSample (1, written, preroll[(size_t) at * 2 + 1]);
                        ++written;
                    }

                    state_.store ((int) State::Recording);
                    capture (l, r, i, n);
                    return;
                }

                preroll[(size_t) prerollHead * 2] = a;
                preroll[(size_t) prerollHead * 2 + 1] = b;
                prerollHead = (prerollHead + 1) % kPrerollSamples;
                prerollFill = std::min (prerollFill + 1, kPrerollSamples);
            }
        }

        void capture (const float* l, const float* r, int from, int n) noexcept
        {
            const int count = std::min (n - from, bufferCapacity - written);

            for (int i = 0; i < count; ++i)
            {
                buffer.setSample (0, written + i, sampleAt (l, from + i));
                buffer.setSample (1, written + i, sampleAt (r, from + i));
            }

            written += count;
            writtenAtomic.store (written, std::memory_order_relaxed);

            if (written >= bufferCapacity)
                finish();   // full: the take ends itself
        }

        void finish() noexcept
        {
            takeLength = written;
            takeRate = sr;
            state_.store ((int) State::Idle);
            takeReady.store (true, std::memory_order_release);
        }

        double sr = 44100.0;
        juce::AudioBuffer<float> buffer;
        int bufferCapacity = 0;
        std::vector<float> preroll;
        int prerollFill = 0, prerollHead = 0;
        int written = 0;
        int takeLength = 0;
        double takeRate = 44100.0;
        double pendingRate = 0.0, pendingSeconds = 60.0;

        std::atomic<bool> prepared { false };
        std::atomic<int> command { kNone };
        std::atomic<int> state_ { (int) State::Idle };
        std::atomic<bool> takeReady { false };
        std::atomic<int> writtenAtomic { 0 };
        std::atomic<float> thresholdDb { -30.0f };
        std::atomic<int> source_ { 0 };
        std::atomic<bool> monitor { false };
        std::atomic<float> peakL { 0.0f }, peakR { 0.0f };
    };
}
