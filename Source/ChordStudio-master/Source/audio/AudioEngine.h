#pragma once

#include <JuceHeader.h>
#include "Track.h"
#include "PitchStack.h"
#include "PluginHost.h"
#include "RtPublisher.h"
#include "DrumEngine.h"
#include "InputSampler.h"
#include "AudioClipPlayer.h"
#include "StretchCache.h"
#include "music/Sequence.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>

namespace cs
{
    // MPC-style mixer: kNumTracks channels (instrument/multi-out returns) + a
    // set of submix group buses + a master chain, summed with delay compensation.
    class AudioEngine : public juce::AudioIODeviceCallback,
                        public juce::MidiInputCallback
    {
    public:
        static constexpr int kNumTracks = 16;
        static constexpr int kNumSubmixes = 8;
        static constexpr int kMaxChainInserts = 8;

        enum class NormalizeMode { Off, Peak, Lufs };

        // RenderOptions::onlyTrack value that renders the drum machine alone.
        static constexpr int kDrumStem = -2;
        // RenderOptions::onlyTrack for one drum-machine output channel (its
        // pads, dry): drumChannelStem (k) for k in 0..kDrumChannelCount-1.
        static constexpr int kDrumChannelStemBase = -100;
        static constexpr int drumChannelStem (int channel) noexcept { return kDrumChannelStemBase - channel; }
        static constexpr int drumChannelOfStem (int onlyTrack) noexcept
        {
            return onlyTrack <= kDrumChannelStemBase ? kDrumChannelStemBase - onlyTrack : -1;
        }
        static constexpr bool isDrumOnlyStem (int onlyTrack) noexcept
        {
            return onlyTrack == kDrumStem || onlyTrack <= kDrumChannelStemBase;
        }

        struct RenderOptions
        {
            int onlyTrack = -1;          // -1 full mix, 0.. one track, kDrumStem drums only
            double tailSeconds = 1.0;
            NormalizeMode normalize = NormalizeMode::Off;
            double targetLufs = -14.0;
            double lengthBeats = 0.0;
            // Render only beats [startBeat, startBeat+lengthBeats) (0 = from the
            // top). The arrangement is scheduled from startBeat; drum clips and
            // the free-running drum pattern still start at bar 1.
            double startBeat = 0.0;
            enum class OutputFormat { Wav = 0, Aiff, Flac, Ogg };
            OutputFormat format = OutputFormat::Wav;
            bool includeDrums = true;    // play the drum pattern/chain from bar 1
            // false: skip the master inserts and master gain. Automix stems use
            // it: a master limiter must not squash each stem on its own (it
            // only ever sees the sum), or the analysis balances wrong levels.
            bool applyMaster = true;
            // Checked once per block; when it turns true the bounce stops and
            // reports failure (the target file is left untouched).
            const std::atomic<bool>* cancel = nullptr;
        };

        // A bounce plus the integrated loudness of its un-normalised mix
        // (BS.1770-4). Returned by value: nothing crosses a thread boundary as a
        // borrowed pointer, so a worker-thread render cannot write into a dead
        // caller stack frame. `measuredLufs` is -infinity when nothing was
        // measured (silence, or a render too long to buffer for measurement).
        struct RenderResult
        {
            bool ok = false;
            double measuredLufs = -std::numeric_limits<double>::infinity();
        };

        AudioEngine();
        ~AudioEngine() override;

        void start();
        void stop();

        void initialisePluginHost (juce::PropertiesFile* properties);
        PluginHost* plugins() const { return pluginHost.get(); }

        void loadInstrumentAsync (int trackIndex, const juce::String& pluginID,
                                  std::function<void (juce::String)> done);
        void addInsertAsync (int trackIndex, const juce::String& pluginID,
                             std::function<void (juce::String)> done);
        void addMasterInsertAsync (const juce::String& pluginID,
                                   std::function<void (juce::String)> done);
        bool addSubmixInsertAsync (int submix, const juce::String& pluginID,
                                   std::function<void (juce::String)> done);

        // Test seams: publish a master/submix insert whose instance is already
        // constructed, bypassing the async PluginHost path. Production code
        // always instantiates asynchronously; tests use these to exercise the
        // chain without a scanner. Unlike the manual add-insert async path
        // (which relies on RtPublisher for the swap), the seams intentionally
        // take renderLock so a test's publish cannot overlap a render.
        bool addMasterInsertForTest (std::shared_ptr<juce::AudioPluginInstance> instance,
                                     const juce::PluginDescription& description);
        bool addSubmixInsertForTest (int submix,
                                     std::shared_ptr<juce::AudioPluginInstance> instance,
                                     const juce::PluginDescription& description);

        juce::String loadPluginFromFile (int trackIndex, const juce::File& file);

        // The production path for "load a .vst3 the user picked from disk".
        //
        // loadPluginFromFile() above does the same work but runs
        // findAllTypesForFile() and the BLOCKING createPluginInstance() inline.
        // It is reached from a FileChooser completion, which JUCE delivers on
        // the message thread -- and the message thread is also the thread that
        // serves every WebView2 call in and every state push out. So a single
        // heavy .vst3 froze every control in the app for the whole of module
        // enumeration + IComponent::initialize + activate (measured: seconds).
        // That was the "loading VST3s freezes the controls" defect.
        //
        // This variant does the enumeration and the blocking instantiation on a
        // background pool thread, then hops to the message thread only to
        // publish the slot and report. `done` always runs on the message thread
        // with an empty string on success, mirroring the other *Async methods.
        void loadPluginFromFileAsync (int trackIndex, const juce::File& file,
                                      std::function<void (juce::String)> done);

        // Adds an insert whose instance is already constructed. The automix
        // applier instantiates a whole session's plugins first (off the message
        // thread) and then applies them here, where the async PluginHost path is
        // not usable per-op. Returns an error string; empty on success.
        juce::String addTrackInsertInstance (int trackIndex,
                                             std::shared_ptr<juce::AudioPluginInstance> instance,
                                             const juce::PluginDescription& description);

        void clearTrack (int trackIndex);

        bool removeInsert (int trackIndex, int index);
        bool moveInsert (int trackIndex, int from, int to);
        bool removeMasterInsert (int index);
        bool moveMasterInsert (int from, int to);
        bool setMasterInsertBypass (int index, bool bypass);
        bool removeSubmixInsert (int submix, int index);
        bool moveSubmixInsert (int submix, int from, int to);
        bool setSubmixInsertBypass (int submix, int index, bool bypass);

        juce::AudioProcessor* trackProcessor (int trackIndex) const;
        juce::AudioProcessor* insertProcessor (int trackIndex, int index) const;
        juce::AudioProcessor* masterInsertProcessor (int index) const;
        PluginSlot* masterInsertSlot (int index) const;
        int numMasterInserts() const;

        // Milliseconds since the audio callback last produced audible output
        // (peak above -100 dBFS). Autosave waits for silence because
        // createProjectState holds renderLock, which mutes the callback.
        juce::uint32 msSinceAudibleOutput() const noexcept
        {
            return juce::Time::getMillisecondCounter() - lastAudibleMs.load (std::memory_order_relaxed);
        }
        PluginSlot* submixInsertSlot (int submix, int index) const;
        int numSubmixInserts (int submix) const;
        juce::AudioProcessor* submixInsertProcessor (int submix, int index) const;

        // sourceChannel < 0 => own instrument/synth; >= 0 => that channel's bus.
        // outputBus < 0 => master; >= 0 => submix index.
        void setChannelRouting (int trackIndex, int sourceChannel, int sourceBus, int outputBus);

        // Offline bounce. Takes `renderLock` for its whole duration, so the live
        // callback emits silence while it runs rather than calling processBlock
        // on the same plugin instances and scratch buffers from a second thread.
        // Safe to call from a background thread; do not call it from the audio
        // thread or from inside a callback that already holds `renderLock`.
        bool renderSequenceToWav (const Sequence& sequence, const juce::File& outFile,
                                  const RenderOptions& options);

        // Bounce and report the un-normalised loudness in one pass. Used by the
        // automix closed loop to measure then correct the master drive.
        RenderResult renderSequenceToWavMeasured (const Sequence& sequence, const juce::File& outFile,
                                                  const RenderOptions& options);

        // Two overloads rather than `const RenderOptions& options = {}`: GCC
        // rejects a default argument that constructs a nested type while the
        // enclosing class is still incomplete, so the default-argument form
        // broke every GCC build of this header. MSVC and Clang accept it, which
        // is why it survived -- ProjectTests.cpp is the only TU that includes
        // this header, and the one CI job that compiles it on Linux was
        // continue-on-error.
        bool renderSequenceToWav (const Sequence& sequence, const juce::File& outFile)
        {
            return renderSequenceToWav (sequence, outFile, RenderOptions {});
        }
        // Prepares the graph for offline rendering when no audio device has been
        // started (headless tools/tests). The live app prepares via the device.
        void prepareOffline (double sampleRate, int blockSize);
        // ffmpeg is an external process, so a conversion can fail for
        // environmental reasons (a wedged install, a locked output file on
        // Windows, a slow box tripping the wait) with a fully-written output
        // file left behind. Pass logOut to get ffmpeg's own account of the
        // failure instead of a bare false.
        bool convertWavToMp3 (const juce::File& wavFile, const juce::File& mp3File,
                              juce::String* logOut = nullptr);
        // AAC-LC in an .m4a container via ffmpeg (Pro Tools imports .m4a/.aac).
        bool convertWavToAac (const juce::File& wavFile, const juce::File& m4aFile,
                              juce::String* logOut = nullptr, int bitrateKbps = 256);

        void playChordOnTrack (int trackIndex, const std::vector<int>& notes,
                               int bassNote, float velocity, int durationMs);
        void noteOnTrack (int trackIndex, int note, float velocity);
        void noteOffTrack (int trackIndex, int note);

        // --- live song transport ---
        // The song arrangement the transport plays live (message thread;
        // published to the audio thread as an immutable snapshot). Its
        // tempo/beatsPerBar/totalBars/events drive the playhead, and the drum
        // sequencer is started/stopped with it at the same tempo.
        // Also publishes the sequence's audio clips (see publishAudioClips).
        void setLiveSequence (const Sequence& sequence);

        // --- timeline audio clips (message thread) ---
        // Opens every file the sequence's audio clips use (header only: the
        // audio streams from disk while playing) and publishes them to the
        // audio thread. Stretch clips off their source tempo play a cached
        // time-stretched render; until it is ready they repitch. Clips whose
        // file cannot be opened are left out (silent) and returned.
        juce::StringArray publishAudioClips (const Sequence& sequence);
        // Opens `path` for streaming (header only). Null + error if unreadable.
        StreamFilePtr openAudioClipFile (const juce::String& path, juce::String& error);
        // Whole-file waveform peaks, computed on a worker thread and cached;
        // `done` runs on the message thread (seconds = 0 when unreadable).
        void requestAudioPeaks (const juce::String& path, int buckets,
                                std::function<void (double seconds, const std::vector<float>& peaks)> done);
        // Paths the last publish could not load.
        juce::StringArray missingAudioClipFiles() const;
        // Stretch renders still running or queued.
        bool stretchRendersPending() const { return stretchCache.busy(); }
        // Samples the audio thread played as silence because the disk had not
        // caught up (since start).
        int audioClipUnderruns() const noexcept { return clipUnderruns.load(); }

        // --- timeline audio recording ---
        // While armed, a transport recording also records the audio input
        // (`firstInput` and the next one when stereo) to a WAV take.
        void setTimelineAudioArm (bool armed, int firstInput, bool stereo);
        bool timelineAudioArmed() const noexcept { return recAudioArmed.load(); }
        int timelineAudioInput() const noexcept { return recInputFirst.load(); }
        bool timelineAudioStereo() const noexcept { return recInputStereo.load(); }
        // Message thread: starts a take into `folder` for mixer `channel`.
        bool beginAudioTake (const juce::File& folder, int channel, juce::String& error);
        // Message thread: stops writing; the take is finished (file closed)
        // once the render is past it, then onAudioTake runs (message thread).
        void endAudioTake();
        bool audioTakeActive() const noexcept { return recWriter != nullptr; }

        struct AudioTake
        {
            juce::File file;
            int channel = 0;
            double sampleRate = 44100.0;
            juce::int64 frames = 0;
            double startBeat = 0.0;        // song beat of the first recorded frame
            double loopStartBeat = 0.0;    // where each wrapped pass restarts
            std::vector<juce::int64> wraps; // file frames where the loop wrapped
            int latencyFrames = 0;         // device in+out latency (audio arrives this late)
            double tempo = 120.0;
            int droppedBlocks = 0;
        };
        std::function<void (const AudioTake&)> onAudioTake;

        void transportPlay();
        void transportStop();
        // Locate to a beat offset from the song start (0 = bar 1 beat 1). While
        // playing, playback continues from there; while stopped, only the
        // playhead moves.
        void transportLocate (double beat);
        bool transportPlaying() const noexcept { return transportPlayingFlag.load(); }
        // Arm/disarm arrangement recording. While armed and playing, live MIDI
        // notes on the target track are captured with their song-beat positions.
        void setTransportRecording (bool recording);
        bool transportRecording() const noexcept { return transportRecordingFlag.load(); }
        // Message thread: drains the notes captured since the last call. Call
        // after disarming, then fold them into the arrangement.
        std::vector<RecordedNote> takeRecordedNotes();
        // Playhead in beats from the song start (0-based, fractional). UI poll.
        double transportBeat() const noexcept { return transportBeatAtomic.load(); }
        // Loop the whole song, or [startBeat, endBeat) beats when endBeat > start.
        void setTransportLoop (bool enabled, double startBeat = 0.0, double endBeat = -1.0);
        bool transportLoopEnabled() const noexcept { return transportLoopFlag.load(); }

        // --- metronome + count-in (internal synth click, audio-clock timed) ---
        void setMetronomeEnabled (bool enabled) noexcept { metronomeOnFlag.store (enabled); }
        bool metronomeEnabled() const noexcept { return metronomeOnFlag.load(); }
        // Clicks per beat: 4 = quarter notes (1/4), 2 = 1/8, 1 = 1/4T-ish, 8 = 1/32.
        void setMetronomeRate (int stepsPerBeat) noexcept
        {
            metronomeRateSteps.store (juce::isPositiveAndBelow (stepsPerBeat, 64) ? stepsPerBeat : 4);
        }
        int metronomeRate() const noexcept { return metronomeRateSteps.load(); }
        void setMetronomeGain (float gain) noexcept { metronomeGain.store (juce::jlimit (0.0f, 1.0f, gain)); }
        float metronomeGainValue() const noexcept { return metronomeGain.load(); }
        // Bars of count-in before recording starts (0 = off). Play starts early,
        // the click plays through the pre-roll, and the drums wait for bar 1.
        void setCountInBars (int bars) noexcept { countInBars.store (juce::jlimit (0, 8, bars)); }
        int countInBarsValue() const noexcept { return countInBars.load(); }
        bool countInRunning() const noexcept { return countInRunningFlag.load(); }

        // --- punch in/out (record only inside the window) ---
        void setPunch (bool enabled, double inBeat, double outBeat) noexcept
        {
            punchEnabledFlag.store (enabled);
            punchInBeat.store (juce::jmax (0.0, inBeat));
            punchOutBeat.store (juce::jmax (inBeat, outBeat));
        }
        bool punchEnabled() const noexcept { return punchEnabledFlag.load(); }
        double punchIn() const noexcept { return punchInBeat.load(); }
        double punchOut() const noexcept { return punchOutBeat.load(); }

        // --- song mode (single timeline) ---
        // When on and the arrangement carries song spans, the transport plays the
        // spans in order with their repeat counts instead of the flat timeline.
        void setSongMode (bool enabled) noexcept { songModeFlag.store (enabled); }
        bool songMode() const noexcept { return songModeFlag.load(); }

        // JUCE's AudioPlayHead::PositionInfo is the canonical transport shape
        // (ppq = quarter-notes/beats, isPlaying, isLooping, bpm, time signature).
        // A standalone app owns its own playhead; this mirrors that shape so a
        // UI poll (or a future AudioPlayHead adapter for hosted plugins) reads
        // one consistent snapshot. Denominator is always 4 (quarter-note beat).
        struct TransportPosition
        {
            bool playing = false;
            bool looping = false;
            bool songEnded = false;
            double ppqPosition = 0.0;    // beats from the song start
            double bpm = 92.0;
            int timeSigNumerator = 4;
            int timeSigDenominator = 4;
            int barCount = 0;            // whole bars elapsed
            double loopStartBeats = 0.0;
            double loopEndBeats = -1.0;  // < 0 = song end
        };
        TransportPosition transportPosition() const;

        // Adapter so a hosted plugin's getPlayHead()->getPosition() returns the
        // song transport. The engine keeps it current each block for live
        // playback and each render block for an offline bounce.
        class PlayHead : public juce::AudioPlayHead
        {
        public:
            void setInfo (const juce::AudioPlayHead::PositionInfo& p) noexcept { info = p; }
            juce::Optional<PositionInfo> getPosition() const override { return info; }

        private:
            juce::AudioPlayHead::PositionInfo info;
        };

        // The adapter handed to hosted plugins (the last processed block's
        // position). Exposed for tests; plugins receive it via Track.
        juce::AudioPlayHead* playHead() noexcept { return &transportPlayHead; }

        // True while the LIVE sequence (not the drum pattern) has events to play.
        bool hasLiveSequence() const { return liveSequenceEvents.load (std::memory_order_relaxed) > 0; }

        // --- global pitch / transpose / tuning (message writes, audio reads) ---
        // Added for pitch knobs: three scopes (global/track/instrument) sum additively.
        std::atomic<int> globalTranspose { 0 };
        std::atomic<float> globalPitchCents { 0.0f };
        std::atomic<float> globalTuningHz { 440.0f };

        void setGlobalPitch (int transpose, float pitchCents, float tuningHz) noexcept
        {
            PitchStack p;
            p.transpose = transpose;
            p.pitchCents = pitchCents;
            p.tuningHz = tuningHz;
            p.clamp();
            globalTranspose.store (p.transpose, std::memory_order_relaxed);
            globalPitchCents.store (p.pitchCents, std::memory_order_relaxed);
            globalTuningHz.store (p.tuningHz, std::memory_order_relaxed);
        }

        PitchStack globalPitchStack() const noexcept
        {
            PitchStack p;
            p.transpose = globalTranspose.load (std::memory_order_relaxed);
            p.pitchCents = globalPitchCents.load (std::memory_order_relaxed);
            p.tuningHz = globalTuningHz.load (std::memory_order_relaxed);
            return p;
        }

        void setTrackPitch (int track, int transpose, float pitchCents, float tuningHz) noexcept
        {
            if (! juce::isPositiveAndBelow (track, kNumTracks))
                return;
            tracks[(size_t) track].setPitch (transpose, pitchCents, tuningHz);
        }

        void setInstrumentPitch (int track, int transpose, float pitchCents, float tuningHz) noexcept
        {
            if (! juce::isPositiveAndBelow (track, kNumTracks))
                return;
            tracks[(size_t) track].setInstrumentPitch (transpose, pitchCents, tuningHz);
        }

        // Bumped whenever createProjectState's schema changes incompatibly.
        // v2 adds the <song> (settings + chords + arrangement) and <kit> elements.
        // v3 adds <pitch> (global + per-track + per-instrument transpose/pitch/Hz).
        static constexpr int kProjectFormatVersion = 3;

        std::unique_ptr<juce::XmlElement> createProjectState() const;

        enum class ProjectLoadResult
        {
            ok,
            notAProject,   // root element is not <project>
            tooNew         // written by a newer build; nothing was changed
        };

        // Applies a project, replacing all per-track state. Returns `tooNew`
        // (and changes nothing) if the file's version is ahead of this build,
        // and `notAProject` if the root element is not <project>.
        //
        // A project that references a plugin which is not in the catalogue (or
        // whose instance fails to construct) still loads: the slot is left
        // empty rather than half-restoring a foreign state blob. Those slots are
        // reported through onProjectLoadIssues so the user is told the load was
        // incomplete, instead of discovering it later as a silent data loss.
        ProjectLoadResult applyProjectState (const juce::XmlElement& project);

        // Message thread. Invoked once a project's queue of plugin restores has
        // settled, with one human-readable label per slot that could not be
        // restored (missing plugin, failed instantiation, throwing state blob).
        // Not invoked when every queued slot restored. May be invoked
        // synchronously from applyProjectState when every referenced plugin is
        // already known to be missing.
        std::function<void (const juce::StringArray&)> onProjectLoadIssues;

        std::atomic<int> liveTargetTrack { 0 };
        // True while an offline bounce owns the graph. Live MIDI input is not
        // routed into the tracks during a bounce, so what you played mid-export
        // cannot end up in the file.
        bool isBouncing() const noexcept { return bouncing.load(); }
        // Called on the MIDI thread. This is a bare std::function, so assigning it
        // while a MIDI device is open is a data race (the assignment frees the
        // old target under the reader). Install it before start() and never
        // reassign it afterwards -- see MainComponent's constructor.
        std::function<bool (const juce::MidiMessage&)> midiFilter;
        std::function<void (const juce::MidiMessage&)> onLiveMidi;

        // MIDI input activity, for the UI monitor. The counter is bumped on the
        // MIDI thread; the source name is written there and read rarely (polled
        // with the MIDI map), so it is guarded rather than lock-free.
        std::uint64_t midiActivityCount() const noexcept { return midiActivityTicks.load (std::memory_order_relaxed); }
        juce::String getLastMidiInputName() const;

        void panic();

        void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                               int numInputChannels,
                                               float* const* outputChannelData,
                                               int numOutputChannels,
                                               int numSamples,
                                               const juce::AudioIODeviceCallbackContext& context) override;
        void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
        void audioDeviceStopped() override;

        void handleIncomingMidiMessage (juce::MidiInput* source,
                                        const juce::MidiMessage& message) override;

        juce::AudioDeviceManager deviceManager;
        juce::AudioPluginFormatManager formats;
        std::array<Track, kNumTracks> tracks;

        // Dedicated MPC-style drum engine (24-channel mixer on its own bus).
        DrumEngine& drums() noexcept { return drumEngine; }
        const DrumEngine& drums() const noexcept { return drumEngine; }

        // Sampler input. The device opens without inputs (no microphone in use
        // until the user asks); enabling reopens it with the first input pair.
        InputSampler& inputSampler() noexcept { return sampler; }
        bool setAudioInputEnabled (bool enabled, juce::String& error);
        bool audioInputEnabled() const;
        // "In 1-2", "In 3-4", ... for the open input channels, then "Resample".
        juce::StringArray inputSourceNames() const;

        // -2.5 dB: the J13 soak (every style x 3 seeds, full-scale drum
        // samples at default pad settings) peaked at -0.1 dBFS with 0.85, so
        // a default song hit the -1 dBTP streaming ceiling before any mixing.
        // At 0.75 the worst case sits near -1.2 dBFS. Projects keep their own.
        std::atomic<float> masterGain { 0.75f };

        std::atomic<juce::uint32> lastAudibleMs { 0 };

        double sampleRate() const { return currentSampleRate.load(); }

        // Submix mixer state (message writes; audio reads).
        std::array<std::atomic<float>, kNumSubmixes> submixGain;
        std::array<std::atomic<float>, kNumSubmixes> submixPan;

        // Audio-thread click-free ramps (see Track): primed on the first block so
        // a static mix stays bit-exact and only a change between blocks ramps.
        std::array<float, kNumSubmixes> submixRampL {};
        std::array<float, kNumSubmixes> submixRampR {};
        std::array<bool, kNumSubmixes> submixRampPrimed {};
        float masterRamp = 1.0f;
        bool masterRampPrimed = false;
        // Realtime-only fade state: a held graph lock (save, plugin restore)
        // fades the output out and back in rather than hard-cutting.
        float graphGain = 1.0f;

    private:
        // Shared bounce body. `wantMeasurement` forces the accumulate buffer to
        // exist so the loudness can be reported; `measuredLufsOut` is only
        // written when the buffer exists.
        RenderResult renderInternal (const Sequence& sequence, const juce::File& outFile,
                                     const RenderOptions& options, bool wantMeasurement);

        // MIDI input activity (see midiActivityCount/getLastMidiInputName). The
        // pointer short-circuits the lock for the common case of one device.
        std::atomic<std::uint64_t> midiActivityTicks { 0 };
        std::atomic<juce::MidiInput*> lastMidiSource { nullptr };
        mutable juce::SpinLock midiSourceLock;
        juce::String lastMidiSourceName;

        struct InsertChain
        {
            std::array<std::shared_ptr<PluginSlot>, kMaxChainInserts> inserts;
            int numInserts = 0;
        };

        // Message thread: owning handle. Audio thread: masterForRead()/
        // submixForRead(), borrowed for one block only.
        std::shared_ptr<const InsertChain> currentMaster() const;
        const InsertChain* liveMaster() const noexcept { return masterChain.live(); }
        void publishMaster (std::shared_ptr<const InsertChain> next);
        void processMaster (juce::AudioBuffer<float>& mix, int numSamples);

        // Per-render-block borrow of the group-bus chains, mirroring
        // Track::beginRenderBlock. The latency pass (submixInsertLatency) and the
        // processing pass (processSubmix/processMaster) inside one renderGraph
        // must describe the same snapshot: publishSubmix does not take renderLock,
        // so re-reading live() mid-block let a publish hand the two passes
        // different chains and one block of wrong delay compensation. When no
        // block is active (masterLatencySamples on the export thread) this falls
        // back to the live pointer.
        const InsertChain* masterForRead() const noexcept
        {
            return blockChainsActive ? blockMasterChain : liveMaster();
        }
        const InsertChain* submixForRead (int submix) const noexcept
        {
            return blockChainsActive ? blockSubmixChains[(size_t) submix] : liveSubmix (submix);
        }
        void borrowGroupChains() noexcept
        {
            blockMasterChain = masterChain.live();

            for (int s = 0; s < kNumSubmixes; ++s)
                blockSubmixChains[(size_t) s] = submixChains[(size_t) s].live();

            blockChainsActive = true;
        }
        void releaseGroupChains() noexcept
        {
            blockChainsActive = false;
            blockMasterChain = nullptr;
            blockSubmixChains.fill (nullptr);
        }
        const InsertChain* blockMasterChain = nullptr;
        std::array<const InsertChain*, kNumSubmixes> blockSubmixChains {};
        bool blockChainsActive = false;

        std::shared_ptr<const InsertChain> currentSubmix (int submix) const;
        const InsertChain* liveSubmix (int submix) const noexcept;
        void publishSubmix (int submix, std::shared_ptr<const InsertChain> next);
        int submixInsertLatency (int submix) const;
        void processSubmix (int submix, juce::AudioBuffer<float>& buffer, int numSamples);

        // Audio thread: advances the live transport by one block, posts the
        // sequence's note events to the tracks (by sample offset) and holds the
        // drum sequencer in step with it. No allocation, no lock.
        void scheduleTransport (int numSamples);

        // The full mixer graph: channels -> submixes -> master (+ drums), with
        // delay compensation baked in. Shared by the live callback and offline
        // bounce so an export matches what you hear. `soloChannelOverride >= 0`
        // renders only that channel (used for per-track stems).
        void renderGraph (juce::AudioBuffer<float>& mix, int numSamples, int soloChannelOverride = -1,
                          bool applyMaster = true);
        // Total latency the graph adds before the master output (for offline trim).
        int masterLatencySamples() const;

        // --- renderGraph phases (kept as named steps so each is readable and
        //     testable on its own; behaviour is unchanged) -------------------
        // Per-channel and per-submix delay compensation for one block, plus the
        // graph's leading latency (max over every path into master).
        struct GraphLatency
        {
            int channel[kNumTracks] = {};
            int submixInMax[kNumSubmixes] = {};
            int submixLatency[kNumSubmixes] = {};
            int masterMax = 0;
        };

        // Follows a return channel's source chain to the channel that owns an
        // instrument, with a hop guard against a routing cycle.
        int resolveOwnerChannel (int t) const noexcept;
        // The latency values only -- no buffer work, so it is safe to call from
        // masterLatencySamples() as well as the render.
        GraphLatency computeGraphLatencyValues() const noexcept;
        // Sizes and clears the submix buses to the prepared capacity for a block.
        void prepareSubmixBuffers (int numSamples);
        // Phase A: every channel renders its own instrument / synth (returns
        // drop their bus so stale audio cannot be read).
        void renderGraphSources (int numSamples);
        // Timeline audio clips for this block into clipBuffers (clipTouched
        // marks the channels that got audio); mixed into each channel's
        // source ahead of its inserts by renderGraphChannelInserts.
        void renderGraphAudioClips (int numSamples);
        // `renderStretchNow`: render missing stretches synchronously (bounce)
        // instead of queueing them and repitching meanwhile.
        std::shared_ptr<const AudioClipSet> buildAudioClipSet (const Sequence& sequence, juce::StringArray& missing,
                                                               bool renderStretchNow);
        void provideStreamWants (std::vector<StreamWant>& out);
        void prefetchClipsForBounce (const AudioClipSet& set, double beatStart, double beatEnd, double realSecondsPerBeat);
        void finishAudioTakeIfReady();
        void writeAudioTake (const float* const* inputs, int numInputs, int numSamples) noexcept;
        // Derives each channel/source bus into its output buffer. A channel in
        // `keyTracks` is processed even when not audible, so a duck on a
        // per-track stem can read that track's post-insert key.
        void renderGraphChannelInserts (int numSamples, const bool* audible, const bool* keyTracks);
        // Drums, their pad sends and their routed channels, delayed to line up
        // with the compensated tracks. `keysOnly` runs the machine to fill the
        // ducking keys but adds nothing to the mix: a per-track stem drops the
        // drum bus yet still needs the pattern to key its sidechain.
        void renderGraphDrums (int numSamples, int soloChannelOverride,
                               const int* submixInMax, int masterMax, bool keysOnly = false);
        // Duck then route every channel into its submix or the master mix.
        void renderGraphDuckAndRoute (juce::AudioBuffer<float>& mix, int numSamples,
                                      const GraphLatency& lat, const bool* audible,
                                      const bool* keyTracks);
        // Phase C: submix inserts, group delay and summing into master.
        void renderGraphSubmixes (juce::AudioBuffer<float>& mix, int numSamples,
                                  const GraphLatency& lat);

        class StereoDelay
        {
        public:
            void prepare (int maxSamples);
            void reset();
            void process (juce::AudioBuffer<float>& buffer, int numSamples, int delaySamples);
        private:
            juce::AudioBuffer<float> buffer;
            int writePos = 0;
        };

        bool restoreSlot (const juce::XmlElement& xml,
                          std::shared_ptr<juce::AudioPluginInstance>& instanceOut,
                          juce::PluginDescription& descriptionOut);

        // Project load instantiates plugins one at a time via the async API so
        // the message thread (and UI) never blocks — MPC loads projects on a
        // background thread for the same reason.
        struct QueuedSlotLoad
        {
            int kind = 0;   // 0 instrument, 1 track insert, 2 master, 3 submix
            int track = 0;  // channel index (kind 0/1)
            int submix = 0; // submix index (kind 3)
            juce::String id;
            juce::String xml;
        };
        std::vector<QueuedSlotLoad> pendingLoads;
        // Slots from the current load that could not be restored. Message
        // thread only; drained by deliverProjectLoadIssuesIfIdle().
        juce::StringArray projectLoadIssues;
        // Bumped by every applyProjectState. An async instantiation callback
        // captured a generation; if it no longer matches, the project was
        // replaced while the plugin was still loading and the result is
        // discarded rather than applied to the new project.
        std::uint64_t projectLoadGeneration = 0;
        void pumpPendingLoads();
        // Calls onProjectLoadIssues when the load queue is empty and at least
        // one issue is pending, then clears the queue of issues.
        void deliverProjectLoadIssuesIfIdle();

        std::unique_ptr<PluginHost> pluginHost;
        DrumEngine drumEngine;
        InputSampler sampler;
        std::array<juce::AudioBuffer<float>, kNumTracks> trackBuffers;
        std::array<juce::AudioBuffer<float>, kNumTracks> channelOutBuffers;
        std::array<StereoDelay, kNumTracks> delays;
        std::array<juce::AudioBuffer<float>, kNumSubmixes> submixBuffers;
        std::array<StereoDelay, kNumSubmixes> submixDelays;
        // Drum bus and pad sends. The drum machine has no latency of its own,
        // so it is delayed to line up with the latency-compensated tracks
        // (it used to be summed after compensation and led them by the
        // graph's latency), and its sends feed submixes 1 and 2.
        juce::AudioBuffer<float> drumBuffer;
        std::array<juce::AudioBuffer<float>, 2> drumSendBuffers;
        // Drum channels routed to a submix (DrumChannel::outputSubmix) render
        // here first, then through a delay matching the sends' treatment, then
        // into that submix — so the submix's inserts process them.
        std::array<juce::AudioBuffer<float>, kNumSubmixes> drumRouteBuffers;
        // One mono lane per drum output channel: the ducking keys of this block.
        juce::AudioBuffer<float> duckKeys;
        // One mono lane per mixer track: post-insert, pre-duck keys for
        // track-keyed ducks, snapshotted before any ducking is applied.
        juce::AudioBuffer<float> trackKeys;
        StereoDelay drumDelay;
        std::array<StereoDelay, 2> drumSendDelays;
        std::array<StereoDelay, kNumSubmixes> drumRouteDelays;
        juce::AudioBuffer<float> mixBuffer;
        RtPublisher<InsertChain> masterChain;
        std::array<RtPublisher<InsertChain>, kNumSubmixes> submixChains;
        // Reused empty MIDI for insert chains (master/submix), which take no
        // MIDI. A local MidiBuffer is free while empty, but hoisting removes
        // even the construction from the per-block path.
        juce::MidiBuffer emptyMidi;

        // Bumped by the audio callback once per block. Retired chains are held
        // until it proves the render can no longer reach them, so plugin
        // destructors always run on the message thread.
        RenderClock renderClock;

        // --- live transport state ---
        // Immutable snapshot of the arrangement, borrowed by the audio thread
        // for one block (like every other publisher).
        RtPublisher<Sequence> transportSequence;

        // --- timeline audio clips ---
        RtPublisher<AudioClipSet> audioClipSet;
        mutable juce::CriticalSection clipCacheLock;   // message + streamer + bounce threads, never audio
        ClipStreamer clipStreamer { renderClock };
        StretchCache stretchCache;
        std::shared_ptr<const AudioClipSet> clipSetForStreamer;   // under clipCacheLock
        double clipTempoForStreamer = 120.0;                      // under clipCacheLock
        Sequence lastClipSequence;                                // message thread: republish after a stretch render
        std::map<juce::String, std::pair<double, std::vector<float>>> clipPeakCache;   // message thread
        std::map<juce::String, std::vector<std::function<void (double, const std::vector<float>&)>>> clipPeakWaiting;
        std::unique_ptr<juce::ThreadPool> peakPool;
        // VST3 enumeration + blocking instantiation for loadPluginFromFileAsync.
        // Separate from peakPool so a slow peak render can never delay a plugin
        // load (and vice versa); 2 threads so two quick loads in a row do not
        // serialise behind each other.
        std::unique_ptr<juce::ThreadPool> pluginPool;
        std::shared_ptr<std::atomic<bool>> engineAlive = std::make_shared<std::atomic<bool>> (true);
        juce::StringArray clipMissing;
        std::atomic<int> clipUnderruns { 0 };
        bool streamerStarted = false;   // message thread
        // Audio thread: this block's song-beat spans (set by scheduleTransport
        // or the bounce loop; 0 = transport not playing).
        BeatSpan clipSpans[4];
        int clipSpanCount = 0;
        bool clipPrevPlaying = false;     // audio thread: clips sounded last block
        double clipPrevEndBeat = 0.0;     // audio thread: where last block's clips stopped
        int blockWrapSample = -1;         // audio thread: loop wrap inside this block

        // --- timeline audio recording ---
        juce::TimeSliceThread recDiskThread { "ChordStudio take writer" };
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> recWriter;   // message thread
        std::atomic<juce::AudioFormatWriter::ThreadedWriter*> recWriterLive { nullptr };
        std::atomic<bool> recAudioArmed { false };
        std::atomic<int> recInputFirst { 0 };
        std::atomic<bool> recInputStereo { true };
        std::atomic<juce::int64> recFrames { 0 };
        std::atomic<double> recStartBeat { -1.0 };
        std::array<std::atomic<juce::int64>, 64> recWraps {};
        std::atomic<int> recWrapCount { 0 };
        std::atomic<int> recDropped { 0 };
        std::atomic<int> deviceLatencyFrames { 0 };
        juce::AudioBuffer<float> recScratch;   // zeros for a missing input
        AudioTake recPending;                  // message thread: the take being written
        bool recFinishing = false;
        std::uint64_t recStopTick = 0;
        double clipSamplesPerBeat = 0.0;
        std::array<juce::AudioBuffer<float>, kNumTracks> clipBuffers;
        bool clipTouched[kNumTracks] = {};
        juce::AudioBuffer<float> clipMixScratch;
        const AudioClipSet* bounceClipSet = nullptr;   // the bounce's own set while bouncing
        // Published event count, so hasLiveSequence() needs no borrow.
        std::atomic<int> liveSequenceEvents { 0 };
        std::atomic<bool> transportPlayingFlag { false };
        std::atomic<double> transportBeatAtomic { 0.0 };
        std::atomic<bool> transportPlayPending { false };
        std::atomic<bool> transportStopPending { false };
        std::atomic<bool> transportLocatePending { false };
        std::atomic<double> transportLocateBeat { 0.0 };
        std::atomic<bool> transportLoopFlag { false };
        std::atomic<double> transportLoopStart { 0.0 };
        std::atomic<double> transportLoopEnd { -1.0 };
        std::atomic<bool> transportSongEnded { false };
        // Audio-thread authoritative playhead in beats from the song start.
        double transportBeatLocal = 0.0;
        // The transport adapter handed to hosted plugins.
        PlayHead transportPlayHead;
        // Cursor into the sorted event list, so a block only visits the events
        // it actually spans (O(events in block), not O(all events)). Reset on
        // play/locate/loop and whenever the published sequence changes. The
        // generation is compared instead of the raw pointer: the host publishes
        // a fresh heap Sequence each time and frees the old one, so the
        // allocator can reuse the address and a pointer compare would read
        // "unchanged" and skip the re-aim.
        std::uint64_t transportLastGen = 0;
        int transportNextEvent = 0;
        // Message-thread only: bumped on each setLiveSequence publish.
        std::uint64_t sequenceGenerationCounter = 0;

        // --- metronome (audio-thread click synth, sample-counted) ---
        std::atomic<bool> metronomeOnFlag { false };
        std::atomic<int> metronomeRateSteps { 4 };
        std::atomic<float> metronomeGain { 0.5f };
        std::atomic<int> countInBars { 0 };
        std::atomic<bool> countInRunningFlag { false };
        // Set when play starts with a count-in; the audio thread starts the drum
        // sequencer at bar 1 and clears it.
        std::atomic<bool> countInDrumStartPending { false };
        struct MetronomeClick
        {
            bool active = false;
            int pos = 0;
            int length = 0;
            double phase = 0.0;
            double inc = 0.0;
            float gain = 0.0f;
        };
        MetronomeClick click;
        static constexpr int kMaxClicksPerBlock = 32;
        int clickOffsets[kMaxClicksPerBlock] = {};
        bool clickAccent[kMaxClicksPerBlock] = {};
        int clickCount = 0;
        void renderMetronome (juce::AudioBuffer<float>& mix, int numSamples);

        // --- punch in/out ---
        std::atomic<bool> punchEnabledFlag { false };
        std::atomic<double> punchInBeat { 0.0 };
        std::atomic<double> punchOutBeat { 0.0 };

        // --- song mode (audio thread cursor) ---
        std::atomic<bool> songModeFlag { false };
        int songStepLocal = 0;
        int songRepeatLeft = 0;

        // --- arrangement recording (MIDI thread -> message thread) ---
        std::atomic<bool> transportRecordingFlag { false };
        std::atomic<double> transportBpm { 92.0 };
        // Playhead (beats) and wall-clock ms at the last block's start, so the
        // MIDI thread can date a note by arrival time.
        std::atomic<double> transportBlockStartBeat { 0.0 };
        std::atomic<double> transportBlockStartMs { 0.0 };
        // Notes currently held, MIDI thread only (single producer).
        struct ActiveNote { bool on = false; int track = 0; int velocity = 100; double startBeat = 0.0; };
        std::array<ActiveNote, 128> activeRecordNotes {};
        // Completed notes: MIDI thread pushes, message thread drains.
        static constexpr int kRecordCapacity = 512;
        juce::AbstractFifo recordFifo { kRecordCapacity };
        std::array<RecordedNote, kRecordCapacity> recordData;
        void recordMidiNoteOn (int track, int midi, int velocity);
        void recordMidiNoteOff (int midi);
        // Ends every note still held when recording stops (so none is lost).
        void closeHeldRecordNotes();
        bool recordLoopBounds (double& start, double& end) const;
        // Held-note table and FIFO writer: shared by the MIDI thread and the message thread.
        juce::SpinLock recordLock;
        std::atomic<int> outputLatencyFrames { 0 };
        // The playhead right now, interpolated from the last block start.
        double transportBeatAtNow() const;
        // Drains retired chains on the message thread; without it, edits made
        // while the transport is idle would sit parked forever.
        void collectRetiredChains();
        // Sizes every render buffer up front (device start / offline prepare).
        void prepareGraphBuffers (int blockSize);
        // Samples every graph buffer can hold without reallocating (set by
        // prepareGraphBuffers); the render asserts against this.
        int graphBlockCapacity = 0;

        // Owns the message-thread side of chain reclamation. A plugin's
        // destructor runs from here, never from the audio callback.
        struct ChainCollector : juce::Timer
        {
            explicit ChainCollector (AudioEngine& owner) : engine (owner) {}
            void timerCallback() override { engine.collectRetiredChains(); }
            AudioEngine& engine;
        };

        ChainCollector chainCollector { *this };
        std::atomic<double> currentSampleRate { 44100.0 };
        std::atomic<int> currentBlockSize { 512 };

        // Guards the entire mixer graph: trackBuffers, channelOutBuffers,
        // submixBuffers, mixBuffer, the delay lines, and every hosted plugin
        // instance reachable from it. Exactly one thread may be inside
        // renderGraph() at a time, because juce::AudioProcessor::processBlock is
        // not re-entrant and neither are the shared scratch buffers.
        //
        // Contract: the message/background thread takes it with ScopedLock
        // (offline bounce, device start/stop, prepareOffline, and every live
        // plugin get/setStateInformation). The audio thread only ever
        // ScopedTryLock's it and emits silence on contention — it must never
        // block waiting for a bounce that can run for minutes.
        mutable juce::CriticalSection renderLock;
        std::atomic<bool> bouncing { false };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
    };
}
