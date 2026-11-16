// MainComponent: the WebView bridge.
//
// buildWebOptions() registers every native function the React UI can call.
// Each call is one row in the routing table below; the entries forward to the
// controllers (app/*Controller.h) and the surviving MainComponent methods.
// Split out of MainComponent.cpp, which was 4,900 lines.
#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include <set>

#include "chords/Scale.h"
#include "audio/SampleEdit.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "chords/Randomizer.h"
#include "music/Melody.h"
#include "music/MidiWriter.h"
#include "ui/SynthBridge.h"

#include <ChordStudioWeb.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

using namespace csapp;

juce::WebBrowserComponent::Options MainComponent::buildWebOptions()
{
    using Options        = juce::WebBrowserComponent::Options;
    using Args           = juce::Array<juce::var>;
    using Completion     = juce::WebBrowserComponent::NativeFunctionCompletion;
    using NativeFunction = juce::WebBrowserComponent::NativeFunction;

    const auto dev = devServerUrl();

    auto opts = Options {}
                    .withNativeIntegrationEnabled()
                    .withResourceProvider ([this] (const juce::String& path)
                                           { return getWebResource (path); },
                                           dev.isNotEmpty()
                                               ? std::optional<juce::String> (dev)
                                               : std::nullopt);

#if JUCE_WINDOWS
    opts = opts.withBackend (Options::Backend::webview2);
#endif

    // Timeline edits: republish the merged song so a clip change is heard on
    // the next block even while playing (it used to be sent only at play/record).
    auto publishTimeline = [this]
    {
        comp.timelineChanged();
        audio.setLiveSequence (comp.sequence());
    };

    // Runs one edit under an undo snapshot; a refused edit leaves no snapshot.
    auto editTimeline = [this, publishTimeline] (const std::function<bool()>& edit)
    {
        comp.timelineSnapshot();

        if (edit())
            publishTimeline();
        else
            comp.timelineDiscardSnapshot();
    };

    // Native-function routing table. Adding a call the UI can make is adding
    // one row here; it no longer means appending another link to a long chain.
    const std::pair<const char*, NativeFunction> routes[] =
    {
        { "getState", [this] (const Args&, Completion done)
          { done (buildState()); } },
        { "generate", [this] (const Args& a, Completion done)
          {
              comp.applySettingsPatch (a.isEmpty() ? juce::var() : a[0]);
              comp.regenerate();
              done (buildState());
          } },
        { "playPad", [this] (const Args& a, Completion done)
          {
              playPad (a.isEmpty() ? 0 : (int) a[0]);
              done (juce::var());
          } },
        { "selectTrack", [this] (const Args& a, Completion done)
          {
              hw.selectTrack (a.isEmpty() ? 0 : (int) a[0]);
              done (buildState());
          } },
        { "loadVst3", [this] (const Args&, Completion done)
          {
              pluginChain.loadVst3 (hw.selectedTrack());
              done (juce::var());
          } },
        { "showPluginUI", [this] (const Args&, Completion done)
          {
              pluginChain.showInstrument (hw.selectedTrack());
              done (juce::var());
          } },
        { "clearTrack", [this] (const Args& a, Completion done)
          {
              const int index = a.isEmpty() ? hw.selectedTrack() : (int) a[0];
              audio.clearTrack (index);
              pluginChain.closeTrackWindows (index);
              pushTracks();
              done (buildState());
          } },
        { "showAudioSettings", [this] (const Args&, Completion done)
          {
              showAudioSettings();
              done (juce::var());
          } },
        { "exportMidi", [this] (const Args&, Completion done)
          {
              projectIo.exportMidiFile();
              done (juce::var());
          } },
        { "renderWav", [this] (const Args&, Completion done)
          {
              projectIo.renderWavFile();
              done (juce::var());
          } },
        { "exportStems", [this] (const Args&, Completion done)
          {
              projectIo.exportStems();
              done (juce::var());
          } },
        { "exportSamples", [this] (const Args& a, Completion done)
          {
              projectIo.exportSamples (a.isEmpty() ? juce::var() : a[0]);
              done (juce::var());
          } },
        { "randomize", [this] (const Args& a, Completion done)
          {
              comp.randomize (a.isEmpty() ? juce::var() : a[0]);
              done (buildState());
          } },
        { "changeGenre", [this] (const Args& a, Completion done)
          {
              comp.changeGenre (a.isEmpty() ? juce::var() : a[0]);
              done (buildState());
          } },
        { "exportMp3", [this] (const Args&, Completion done)
          {
              projectIo.exportMp3File();
              done (juce::var());
          } },
        { "exportAac", [this] (const Args&, Completion done)
          {
              projectIo.exportAacFile();
              done (juce::var());
          } },
        { "importDrumProgram", [this] (const Args&, Completion done)
          {
              drums.importProgram();
              done (juce::var());
          } },
        { "exportDrumProgram", [this] (const Args&, Completion done)
          {
              drums.exportProgram();
              done (juce::var());
          } },
        { "triggerDrumPad", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.triggerPadLive ((int) a[0],
                                        a.size() >= 2 ? (float) (double) a[1] : 1.0f);
              done (juce::var());
          } },
        { "releaseDrumPad", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.releasePadLive ((int) a[0]);
              done (juce::var());
          } },
        { "holdDrumRepeat", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.holdRepeat ((int) a[0], a.size() >= 2 ? (float) (double) a[1] : 1.0f,
                                    a.size() >= 3 ? (int) a[2] : 0);
              done (juce::var());
          } },
        { "releaseDrumRepeat", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.releaseRepeat ((int) a[0]);
              done (juce::var());
          } },
        { "setHardwarePadPage", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  hw.setPadPage ((int) a[0]);
              done (juce::var());
          } },
        { "setDrumStepLength", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.setStepLength ((int) a[0], (int) a[1], (int) a[2]);
              done (drums.state());
          } },
        { "setDrumStepProbability", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.setStepProbability ((int) a[0], (int) a[1], (int) a[2]);
              done (drums.state());
          } },
        { "setDrumStepRatchet", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.setStepRatchet ((int) a[0], (int) a[1], (int) a[2]);
              done (drums.state());
          } },
        { "loadDrumSample", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.loadSampleIntoPad ((int) a[0], a.size() >= 2 ? (int) a[1] : 0);
              done (juce::var());
          } },
        { "uploadDrumSample", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.uploadSample ((int) a[0], a[1].toString(), a[2].toString(),
                                      a.size() >= 4 ? (int) a[3] : 0);
              done (juce::var());
          } },
        { "setDrumPad", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  drums.setPad ((int) a[0], a[1]);
              done (drums.state());
          } },
        { "setDrumChannel", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  drums.setChannel ((int) a[0], a[1]);
              done (drums.state());
          } },
        { "getInputSampler", [this] (const Args&, Completion done)
          {
              done (drums.inputState());
          } },
        { "setInputEnabled", [this] (const Args& a, Completion done)
          {
              done (drums.setInputEnabled (! a.isEmpty() && (bool) a[0]));
          } },
        { "armInputSampler", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  done (drums.armInput ((int) a[0], (int) a[1], (bool) a[2]));
              else
                  done (drums.inputState());
          } },
        { "stopInputSampler", [this] (const Args&, Completion done)
          {
              done (drums.stopInput());
          } },
        { "setInputSampler", [this] (const Args& a, Completion done)
          {
              done (a.isEmpty() ? drums.inputState() : drums.setInputOptions (a[0]));
          } },
        { "setInputMetering", [this] (const Args& a, Completion done)
          {
              drums.setInputMetering (! a.isEmpty() && (bool) a[0]);
              done (juce::var());
          } },
        { "clearDrumPad", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.clearPad ((int) a[0]);
              done (drums.state());
          } },
        { "getDrumPeaks", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  done (drums.peaks ((int) a[0],
                                     a.size() >= 2 ? (int) a[1] : 128,
                                     a.size() >= 3 ? (int) a[2] : 0));
              else
                  done (juce::var());
          } },
        { "setPadMode", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  hw.setPadMode ((int) a[0]);
              done (buildState());
          } },
        { "setNoteRepeatDivision", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  hw.setNoteRepeatDivision ((int) a[0]);
              done (buildState());
          } },
        { "drumPlay", [this] (const Args&, Completion done)
          {
              drums.play();
              done (drums.state());
          } },
        { "drumStop", [this] (const Args&, Completion done)
          {
              drums.stop();
              done (drums.state());
          } },
        { "transportPlay", [this] (const Args&, Completion done)
          {
              // Publish the arrangement the transport plays, then play it.
              audio.setLiveSequence (comp.sequence());
              audio.transportPlay();
              pushState();   // the UI's transport state must change, not just the promise's
              done (buildState());
          } },
        { "transportStop", [this] (const Args&, Completion done)
          {
              // Stop ends a recording too, and keeps the take.
              finishRecording();
              audio.transportStop();
              pushState();   // reset the transport control to Play
              done (buildState());
          } },
        { "transportLocate", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  audio.transportLocate ((double) a[0]);
              pushState();
              done (buildState());
          } },
        { "transportSetLoop", [this] (const Args& a, Completion done)
          {
              const bool on = ! a.isEmpty() && (bool) a[0];
              const double start = a.size() >= 2 ? (double) a[1] : 0.0;
              const double end = a.size() >= 3 ? (double) a[2] : -1.0;
              audio.setTransportLoop (on, start, end);
              pushState();
              done (buildState());
          } },
        { "transportRecord", [this] (const Args& a, Completion done)
          {
              const bool on = ! a.isEmpty() && (bool) a[0];

              if (on)
              {
                  // Record-arming plays the arrangement, DAW-style.
                  audio.setLiveSequence (comp.sequence());
                  audio.takeRecordedNotes();   // start from an empty take

                  if (! audio.transportPlaying())
                      audio.transportPlay();

                  audio.setTransportRecording (true);

                  // An armed timeline audio input records alongside the MIDI,
                  // into the project's Recordings folder, for the armed channel.
                  if (audio.timelineAudioArmed() && ! audio.audioTakeActive())
                  {
                      juce::String error;

                      if (! audio.beginAudioTake (projectIo.projectAssetRoot().getChildFile ("Recordings"),
                                                  hw.selectedTrack(), error))
                          notify (false, "Audio not recording: " + error);
                  }
              }
              else
              {
                  // Fold the take into the arrangement and play it back.
                  finishRecording();
              }

              pushState();
              done (buildState());
          } },
        { "setMetronome", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  audio.setMetronomeEnabled ((bool) a[0]);

              if (a.size() >= 2)
                  audio.setMetronomeRate ((int) a[1]);

              if (a.size() >= 3)
                  audio.setMetronomeGain ((float) (double) a[2]);

              done (buildState());
          } },
        { "setCountIn", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  audio.setCountInBars ((int) a[0]);

              done (buildState());
          } },
        { "setPunch", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  audio.setPunch ((bool) a[0], (double) a[1], (double) a[2]);

              done (buildState());
          } },
        { "getTimeline", [this] (const Args&, Completion done)
          {
              done (comp.timelineState());
          } },
        { "addTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
              {
                  comp.timelineSnapshot();

                  if (comp.timeline().addMidiClip ((int) a[0], (double) a[1], (double) a[2]) == 0)
                      comp.timelineDiscardSnapshot();
                  else
                      publishTimeline();
              }
              done (comp.timelineState());
          } },
        { "moveTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().moveClip ((int) a[0], (double) a[1]); });
              done (comp.timelineState());
          } },
        { "resizeTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().resizeClip ((int) a[0], (double) a[1]); });
              done (comp.timelineState());
          } },
        { "setTimelineClipChannel", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().setClipChannel ((int) a[0], (int) a[1]); });
              done (comp.timelineState());
          } },
        { "setTimelineClipMuted", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().setClipMuted ((int) a[0], (bool) a[1]); });
              done (comp.timelineState());
          } },
        { "deleteTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  editTimeline ([&] { return comp.timeline().removeClip ((int) a[0]); });
              done (comp.timelineState());
          } },
        { "addTimelineNote", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 5)
                  editTimeline ([&]
                  {
                      cs::ClipNote n;
                      n.startBeat = (double) a[1];
                      n.durationBeats = (double) a[2];
                      n.midi = (int) a[3];
                      n.velocity = (int) a[4];
                      return comp.timeline().addNote ((int) a[0], n);
                  });
              done (comp.timelineState());
          } },
        { "removeTimelineNote", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().removeNote ((int) a[0], (int) a[1]); });
              done (comp.timelineState());
          } },
        { "updateTimelineNote", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 6)
                  editTimeline ([&]
                  {
                      cs::ClipNote n;
                      n.startBeat = (double) a[2];
                      n.durationBeats = (double) a[3];
                      n.midi = (int) a[4];
                      n.velocity = (int) a[5];
                      return comp.timeline().setNote ((int) a[0], (int) a[1], n) >= 0;
                  });
              done (comp.timelineState());
          } },
        { "duplicateTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  editTimeline ([&] { return comp.timeline().duplicateClip ((int) a[0]) != 0; });
              done (comp.timelineState());
          } },
        { "splitTimelineClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
              {
                  const double tempo = juce::jlimit (20.0, 400.0, comp.sequence().tempo);
                  editTimeline ([&] { return comp.timeline().splitClip ((int) a[0], (double) a[1], tempo) != 0; });
              }
              done (comp.timelineState());
          } },
        { "addTimelineDrumClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  editTimeline ([&] { return comp.timeline().addDrumClip ((int) a[0], (double) a[1], (double) a[2]) != 0; });
              done (comp.timelineState());
          } },
        { "setTimelineDrumPattern", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([&] { return comp.timeline().setDrumClipPattern ((int) a[0], (int) a[1]); });
              done (comp.timelineState());
          } },
        // Audio clips. Picks a file, decodes it (cached by path) and places it
        // at the beat on the channel, as long as the file at the song tempo.
        // Answers once the chooser closes.
        { "addTimelineAudioClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              const int channel = a.size() >= 1 ? juce::jlimit (0, cs::kTimelineChannels - 1, (int) a[0]) : 0;
              const double startBeat = a.size() >= 2 ? juce::jmax (0.0, (double) a[1]) : 0.0;
              auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
              juce::ignoreUnused (publishTimeline);
              chooser = std::make_unique<juce::FileChooser> ("Add audio to channel " + juce::String (channel + 1),
                                                             start, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
              juce::Component::SafePointer<MainComponent> self (this);

              chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                    [self, channel, startBeat, editTimeline, done] (const juce::FileChooser& fc)
                                    {
                                        if (self == nullptr)
                                            return;

                                        auto& me = *self;
                                        const auto file = fc.getResult();

                                        if (file != juce::File())
                                        {
                                            juce::String error;
                                            const auto path = file.getFullPathName();
                                            const auto opened = me.audio.openAudioClipFile (path, error);

                                            if (opened == nullptr)
                                            {
                                                me.notify (false, "Audio clip not added: " + error);
                                            }
                                            else
                                            {
                                                // Warped (stretch) at the current tempo: it stays in
                                                // time if the song tempo changes later.
                                                const double tempo = juce::jlimit (20.0, 400.0, me.comp.sequence().tempo);
                                                const double beats = juce::jmax (0.01, opened->lengthSeconds() * tempo / 60.0);
                                                const std::string p = path.toStdString();
                                                editTimeline ([&] { return me.comp.timeline().addAudioClip (channel, startBeat, beats, p, 0.0,
                                                                                                            cs::kAudioWarpStretch, tempo) != 0; });
                                                me.notify (true, file.getFileName() + " on channel " + juce::String (channel + 1));
                                            }
                                        }

                                        done (me.comp.timelineState());
                                    });
          } },
        { "setTimelineAudioClip", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 4)
                  editTimeline ([&] { return comp.timeline().setAudioClipParams ((int) a[0], (double) a[1], (double) a[2], (double) a[3]); });
              done (comp.timelineState());
          } },
        { "trimTimelineAudioStart", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
              {
                  const double tempo = juce::jlimit (20.0, 400.0, comp.sequence().tempo);
                  editTimeline ([&] { return comp.timeline().trimAudioClipStart ((int) a[0], (double) a[1], tempo); });
              }
              done (comp.timelineState());
          } },
        // { seconds, peaks[] } over the whole file of an audio clip. Computed
        // on a worker thread the first time (a long file takes a moment).
        { "getTimelineAudioPeaks", [this] (const Args& a, Completion done)
          {
              const auto* clip = a.size() >= 1 ? comp.timeline().findAudioClip ((int) a[0]) : nullptr;
              const int buckets = a.size() >= 2 ? juce::jlimit (16, 8192, (int) a[1]) : 1024;

              if (clip == nullptr)
              {
                  done (juce::var (new juce::DynamicObject()));
                  return;
              }

              audio.requestAudioPeaks (juce::String (juce::CharPointer_UTF8 (clip->path.c_str())), buckets,
                                       [done] (double seconds, const std::vector<float>& peaks)
                                       {
                                           auto* o = new juce::DynamicObject();

                                           if (seconds > 0.0)
                                           {
                                               o->setProperty ("seconds", seconds);
                                               juce::Array<juce::var> list;

                                               for (float p : peaks)
                                                   list.add (std::round (p * 1000.0f) / 1000.0f);

                                               o->setProperty ("peaks", list);
                                           }

                                           done (juce::var (o));
                                       });
          } },
        // Warp mode (0 off, 1 repitch, 2 stretch) and the clip's source tempo
        // (0 = the current song tempo).
        { "setTimelineAudioWarp", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
              {
                  const double bpm = a.size() >= 3 && (double) a[2] > 0.0 ? (double) a[2]
                                                                          : juce::jlimit (20.0, 400.0, comp.sequence().tempo);
                  editTimeline ([&] { return comp.timeline().setAudioClipWarp ((int) a[0], (int) a[1], bpm); });
              }
              done (comp.timelineState());
          } },
        // Arms the audio input for timeline recording: [armed, firstInput, stereo].
        { "setTimelineAudioArm", [this] (const Args& a, Completion done)
          {
              audio.setTimelineAudioArm (a.size() >= 1 && (bool) a[0],
                                         a.size() >= 2 ? (int) a[1] : 0,
                                         a.size() < 3 || (bool) a[2]);
              done (comp.timelineState());
          } },
        // Drag-and-drop: the UI streams a dropped file in base64 chunks into
        // the project's Audio folder, then places it.
        { "beginTimelineAudioUpload", [this] (const Args& a, Completion done)
          {
              const auto raw = a.size() >= 1 ? a[0].toString() : juce::String ("Dropped audio.wav");
              const auto name = juce::File::createLegalFileName (raw.substring (0, 120));
              const auto ext = juce::File (name).getFileExtension().toLowerCase();

              if (! juce::StringArray { ".wav", ".aif", ".aiff", ".flac", ".ogg", ".mp3" }.contains (ext))
              {
                  done (juce::var());
                  notify (false, "Not an audio file: " + raw);
                  return;
              }

              const auto folder = projectIo.projectAssetRoot().getChildFile ("Audio");
              folder.createDirectory();
              TimelineUpload up;
              up.file = folder.getNonexistentChildFile (juce::File (name).getFileNameWithoutExtension(), ext, false);
              up.out = std::make_unique<juce::FileOutputStream> (up.file);

              if (! up.out->openedOk())
              {
                  done (juce::var());
                  notify (false, "Cannot write " + up.file.getFullPathName());
                  return;
              }

              const auto token = juce::Uuid().toString();
              timelineUploads[token] = std::move (up);
              done (token);
          } },
        { "appendTimelineAudioUpload", [this] (const Args& a, Completion done)
          {
              const auto it = a.size() >= 2 ? timelineUploads.find (a[0].toString()) : timelineUploads.end();
              const auto chunk = a.size() >= 2 ? a[1].toString() : juce::String();
              juce::MemoryOutputStream decoded;

              // Chunks are bounded (the UI sends a few MB at a time); the file
              // is capped at 4 GB.
              if (it == timelineUploads.end() || chunk.length() > 32 * 1024 * 1024
                  || ! juce::Base64::convertFromBase64 (decoded, chunk)
                  || it->second.bytes + (juce::int64) decoded.getDataSize() > ((juce::int64) 4 << 30)
                  || ! it->second.out->write (decoded.getData(), decoded.getDataSize()))
              {
                  if (it != timelineUploads.end())
                  {
                      it->second.out.reset();
                      it->second.file.deleteFile();
                      timelineUploads.erase (it);
                  }

                  done (false);
                  return;
              }

              it->second.bytes += (juce::int64) decoded.getDataSize();
              done (true);
          } },
        { "finishTimelineAudioUpload", [this, publishTimeline, editTimeline] (const Args& a, Completion done)
          {
              const auto it = a.size() >= 3 ? timelineUploads.find (a[0].toString()) : timelineUploads.end();

              if (it == timelineUploads.end())
              {
                  done (comp.timelineState());
                  return;
              }

              auto up = std::move (it->second);
              timelineUploads.erase (it);
              up.out.reset();   // flush + close
              const int channel = juce::jlimit (0, cs::kTimelineChannels - 1, (int) a[1]);
              const double startBeat = juce::jmax (0.0, (double) a[2]);
              juce::String error;
              const auto opened = audio.openAudioClipFile (up.file.getFullPathName(), error);

              if (opened == nullptr)
              {
                  up.file.deleteFile();
                  notify (false, "Dropped file not added: " + error);
                  done (comp.timelineState());
                  return;
              }

              const double tempo = juce::jlimit (20.0, 400.0, comp.sequence().tempo);
              const double beats = juce::jmax (0.01, opened->lengthSeconds() * tempo / 60.0);
              const std::string path = up.file.getFullPathName().toStdString();
              editTimeline ([&] { return comp.timeline().addAudioClip (channel, startBeat, beats, path, 0.0,
                                                                       cs::kAudioWarpStretch, tempo) != 0; });
              notify (true, up.file.getFileName() + " on channel " + juce::String (channel + 1));
              done (comp.timelineState());
          } },
        { "cancelTimelineAudioUpload", [this] (const Args& a, Completion done)
          {
              const auto it = a.size() >= 1 ? timelineUploads.find (a[0].toString()) : timelineUploads.end();

              if (it != timelineUploads.end())
              {
                  it->second.out.reset();
                  it->second.file.deleteFile();
                  timelineUploads.erase (it);
              }

              done (juce::var());
          } },
        { "addTimelineMarker", [this, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 1)
                  editTimeline ([this, &a] { return comp.timeline().addMarker ((double) a[0],
                               a.size() >= 2 ? a[1].toString().toStdString() : std::string()) != 0; });
              done (comp.timelineState());
          } },
        { "moveTimelineMarker", [this, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([this, &a] { return comp.timeline().moveMarker ((int) a[0], (double) a[1]); });
              done (comp.timelineState());
          } },
        { "renameTimelineMarker", [this, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  editTimeline ([this, &a] { return comp.timeline().renameMarker ((int) a[0], a[1].toString().toStdString()); });
              done (comp.timelineState());
          } },
        { "removeTimelineMarker", [this, editTimeline] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  editTimeline ([this, &a] { return comp.timeline().removeMarker ((int) a[0]); });
              done (comp.timelineState());
          } },
        { "addTimelineSongStep", [this, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 1)
                  editTimeline ([this, &a] { return comp.timeline().addSongStep ((int) a[0], a.size() >= 2 ? (int) a[1] : 1); });
              done (comp.timelineState());
          } },
        { "setTimelineSongStep", [this, editTimeline] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  editTimeline ([this, &a] { return comp.timeline().setSongStep ((int) a[0], (int) a[1], (int) a[2]); });
              done (comp.timelineState());
          } },
        { "removeTimelineSongStep", [this, editTimeline] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  editTimeline ([this, &a] { return comp.timeline().removeSongStep ((int) a[0]); });
              done (comp.timelineState());
          } },
        { "clearTimelineSong", [this, editTimeline] (const Args&, Completion done)
          {
              editTimeline ([this] { comp.timeline().clearSong(); return true; });
              done (comp.timelineState());
          } },
        { "setSongMode", [this, publishTimeline] (const Args& a, Completion done)
          {
              audio.setSongMode (! a.isEmpty() && (bool) a[0]);
              publishTimeline();
              done (buildState());
          } },
        { "undoTimeline", [this, publishTimeline, editTimeline] (const Args&, Completion done)
          {
              if (comp.timelineUndo())
                  publishTimeline();
              done (comp.timelineState());
          } },
        { "redoTimeline", [this, publishTimeline, editTimeline] (const Args&, Completion done)
          {
              if (comp.timelineRedo())
                  publishTimeline();
              done (comp.timelineState());
          } },
        { "drumRecord", [this] (const Args& a, Completion done)
          {
              drums.record (! a.isEmpty() && (bool) a[0]);
              done (drums.state());
          } },
        { "toggleDrumStep", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  drums.toggleStep ((int) a[0], (int) a[1]);
              done (drums.state());
          } },
        { "clearDrumPattern", [this] (const Args&, Completion done)
          {
              drums.clearPattern();
              done (drums.state());
          } },
        { "setDrumSwing", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setSwing ((double) a[0]);
              done (drums.state());
          } },
        { "setDrumPatternGrid", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setPatternGrid ((int) a[0]);
              done (drums.state());
          } },
        { "setDrumSwingDivision", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setSwingDivision ((int) a[0]);
              done (drums.state());
          } },
        { "setDrumBeatsPerBar", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setBeatsPerBar ((int) a[0]);
              done (drums.state());
          } },
        { "setDrumRowMute", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  drums.setRowMute ((int) a[0], (bool) a[1]);
              done (drums.state());
          } },
        { "setDrumChainRepeats", [this] (const Args& a, Completion done)
          {
              drums.setChainRepeats (a.isEmpty() ? juce::var() : a[0]);
              done (drums.state());
          } },
        { "setDrumStepNudge", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.setStepNudge ((int) a[0], (int) a[1], (int) a[2]);
              done (drums.state());
          } },
        { "setSixteenLevelsMode", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  hw.setSixteenLevelsMode ((int) a[0]);
              done (buildState());
          } },
        { "setDrumPatternLength", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setPatternLength ((int) a[0]);
              done (drums.state());
          } },
        { "setDrumStep", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.setStep ((int) a[0], (int) a[1], (bool) a[2],
                                 a.size() >= 4 ? (float) (double) a[3] : 0.85f);
              done (drums.state());
          } },
        { "selectDrumPattern", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.selectPattern ((int) a[0]);
              done (drums.state());
          } },
        { "setDrumChain", [this] (const Args& a, Completion done)
          {
              drums.setChain (a.isEmpty() ? juce::var() : a[0]);
              done (drums.state());
          } },
        { "setDrumChainMode", [this] (const Args& a, Completion done)
          {
              drums.setChainMode (! a.isEmpty() && (bool) a[0]);
              done (drums.state());
          } },
        { "setDrumQuantize", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  drums.setQuantize ((int) a[0]);
              done (drums.state());
          } },
        { "editDrumSample", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  drums.editSample ((int) a[0], a[1]);
              done (drums.state());
          } },
        { "undoDrumEdit", [this] (const Args&, Completion done)
          {
              drums.undoEdit();
              done (drums.state());
          } },
        { "chopDrumSampleWith", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  done (drums.chopDrumSampleWith ((int) a[0], a[1]));
              else
                  done (juce::var());
          } },
        { "assignDrumSlicesWith", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  drums.assignDrumSlicesWith ((int) a[0], (int) a[1], a[2]);
              done (drums.state());
          } },
        { "chopDrumSample", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  done (drums.chopDrumSample ((int) a[0],
                                              (float) (double) a[1],
                                              (int) a[2]));
              else
                  done (juce::var());
          } },
        { "assignDrumSlices", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 4)
                  drums.assignDrumSlices ((int) a[0], (int) a[1],
                                          (float) (double) a[2], (int) a[3]);
              done (drums.state());
          } },
        { "addSampleFolder", [this] (const Args&, Completion done)
          {
              progressionLib.addSampleFolder();
              done (juce::var());
          } },
        { "removeSampleFolder", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.removeSampleFolder ((int) a[0]);
              done (progressionLib.libraryState());
          } },
        { "getSampleLibrary", [this] (const Args&, Completion done)
          { done (progressionLib.libraryState()); } },
        { "loadLibrarySample", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  progressionLib.loadLibrarySample ((int) a[0], a[1].toString(),
                                                    a.size() >= 3 ? (int) a[2] : 0);
              done (drums.state());
          } },
        { "resolveKitSamples", [this] (const Args&, Completion done)
          {
              drums.resolveKitSamples();
              done (drums.state());
          } },
        { "saveDrumKit", [this] (const Args&, Completion done)
          {
              drums.saveKitFile();
              done (juce::var());
          } },
        { "loadDrumKit", [this] (const Args&, Completion done)
          {
              drums.loadKitFile();
              done (juce::var());
          } },
        { "importProgression", [this] (const Args&, Completion done)
          {
              progressionLib.importProgression();
              done (juce::var());
          } },
        { "importProgressionFromMidi", [this] (const Args&, Completion done)
          {
              progressionLib.importProgressionFromMidi();
              done (juce::var());
          } },
        { "exportProgression", [this] (const Args&, Completion done)
          {
              progressionLib.exportProgression();
              done (juce::var());
          } },
        { "importDrumMidi", [this] (const Args&, Completion done)
          {
              drums.importMidi();
              done (juce::var());
          } },
        { "importMpcProject", [this] (const Args&, Completion done)
          {
              projectIo.importMpcProject();
              done (juce::var());
          } },
        { "setPadPerformMode", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformMode ((int) a[0]);
              hw.refreshFastPath();
              done (buildState());
          } },
        { "setPadPerformChordType", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformChordType ((int) a[0]);
              done (buildState());
          } },
        { "setPadPerformOctave", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformOctave ((int) a[0]);
              done (buildState());
          } },
        { "setPadPerform", [this] (const Args& a, Completion done)
          {
              progressionLib.setPadPerform (! a.isEmpty() && (bool) a[0]);
              hw.refreshFastPath();
              done (buildState());
          } },
        { "setPadPerformScale", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformScale (a[0].toString());
              done (buildState());
          } },
        { "setPadPerformBaseNote", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformBaseNote (a[0].toString());
              done (buildState());
          } },
        { "setPadPerformChromaticChord", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformChromaticChord (a[0].toString());
              done (buildState());
          } },
        { "setPadPerformConstrainToScale", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformConstrainToScale ((bool) a[0]);
              done (buildState());
          } },
        { "setPadPerformBankBehaviour", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformBankBehaviour ((int) a[0]);
              done (buildState());
          } },
        { "setPadPerformVelocity", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setPadPerformVelocity ((int) a[0]);
              done (buildState());
          } },
        { "savePadPerformSettings", [this] (const Args&, Completion done)
          {
              progressionLib.savePadPerformSettings();
              done (buildState());
          } },
        { "setProgression", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  progressionLib.setProgression ((int) a[0]);
              done (buildState());
          } },
        { "generateRandomProgression", [this] (const Args& a, Completion done)
          {
              done (progressionLib.generateRandomProgression (a.isEmpty() ? juce::var() : a[0]));
          } },
        { "exportDrumMidi", [this] (const Args&, Completion done)
          {
              drums.exportMidi();
              done (juce::var());
          } },
        { "getMidiMap", [this] (const Args&, Completion done)
          { done (hw.buildMidiMap()); } },
        { "setMidiMap", [this] (const Args& a, Completion done)
          {
              hw.applyMidiMapPatch (a.isEmpty() ? juce::var() : a[0]);
              done (hw.buildMidiMap());
          } },
        { "startMidiLearn", [this] (const Args& a, Completion done)
          {
              hw.beginLearn (a.isEmpty() ? juce::String() : a[0].toString());
              done (hw.buildMidiMap());
          } },
        { "cancelMidiLearn", [this] (const Args&, Completion done)
          {
              hw.cancelLearn();
              done (hw.buildMidiMap());
          } },
        { "setMidiInputEnabled", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  hw.setInputEnabled (a[0].toString(), (bool) a[1]);
              done (hw.buildMidiMap());
          } },
        { "resetMidiMap", [this] (const Args& a, Completion done)
          {
              hw.resetMidiMap (a.isEmpty() ? juce::String ("defaults") : a[0].toString());
              done (hw.buildMidiMap());
          } },
        { "setMidiOutput", [this] (const Args& a, Completion done)
          {
              hw.setMidiOutput (a.isEmpty() ? juce::String() : a[0].toString());
              done (hw.buildMidiMap());
          } },
        { "setLedFeedback", [this] (const Args& a, Completion done)
          {
              hw.setLedFeedback (! a.isEmpty() && (bool) a[0]);
              done (hw.buildMidiMap());
          } },
        { "setTrackMix", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  comp.setTrackMix ((int) a[0], a[1]);

              done (buildState());
          } },
        { "setGlobalPitch", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  comp.setGlobalPitch (a[0]);

              done (buildState());
          } },
        { "setTrackPitch", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  comp.setTrackPitch ((int) a[0], a[1]);

              done (buildState());
          } },
        { "setInstrumentPitch", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  comp.setInstrumentPitch ((int) a[0], a[1]);

              done (buildState());
          } },
        { "setMasterLevel", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  comp.setMasterLevel ((double) a[0]);

              done (buildState());
          } },
        { "setRoleParam", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  comp.applyRoleParam ((int) a[0], a[1].toString(), a[2]);

              done (buildState());
          } },
        { "interpretPrompt", [this] (const Args& a, Completion done)
          {
              llm.interpret (a.isEmpty() ? juce::String() : a[0].toString(), done);
          } },
        { "getLlmStatus", [this] (const Args&, Completion done)
          { done (llm.buildStatus()); } },
        { "setKnobBank", [this] (const Args& a, Completion done)
          {
              hw.setKnobBank (a.isEmpty() ? hw.knobBank() + 1 : (int) a[0]);
              done (buildState());
          } },
        { "previewChord", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  previewChord (a[0].toString(),
                                a.size() >= 2 ? (int) a[1] : 1200);
              done (juce::var());
          } },
        { "exportSketch", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  if (const auto* arr = a[0].getArray())
                      exportSketch (*arr,
                                    a.size() >= 2 ? (int) a[1] : 92,
                                    a.size() >= 3 ? (int) a[2] : 2);
              done (juce::var());
          } },
        { "recourseRequest", [this] (const Args& a, Completion done)
          {
              const auto method = a.size() >= 1 ? a[0].toString()
                                                : juce::String ("GET");
              const auto path = a.size() >= 2 ? a[1].toString()
                                              : juce::String();
              const auto body = a.size() >= 3 ? a[2].toString()
                                              : juce::String();
              recourse.request (method, path, body, done);
          } },
        { "restoreAutosave", [this] (const Args&, Completion done)
          {
              projectIo.restoreAutosave();
              done (buildState());
          } },
        { "dismissRecovery", [this] (const Args&, Completion done)
          {
              projectIo.dismissRecovery();
              done (buildState());
          } },
        { "getPluginCatalog", [this] (const Args&, Completion done)
          {
              done (audio.plugins() != nullptr
                        ? audio.plugins()->catalogToVar()
                        : juce::var());
          } },
        { "scanPlugins", [this] (const Args&, Completion done)
          {
              pluginChain.scan();
              done (juce::var());
          } },
        { "getChainState", [this] (const Args&, Completion done)
          { done (pluginChain.chainState()); } },
        { "loadInstrument", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  pluginChain.loadInstrumentFromCatalog ((int) a[0], a[1].toString());
              done (juce::var());
          } },
        { "addInsert", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  pluginChain.addInsertFromCatalog ((int) a[0], a[1].toString());
              done (juce::var());
          } },
        { "addMasterInsert", [this] (const Args& a, Completion done)
          {
              if (! a.isEmpty())
                  pluginChain.addMasterInsertFromCatalog (a[0].toString());
              done (juce::var());
          } },
        { "removeSlot", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  pluginChain.removeSlot (a[0].toString(), (int) a[1], (int) a[2]);
              done (pluginChain.chainState());
          } },
        { "moveSlot", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 4)
                  pluginChain.moveSlot (a[0].toString(), (int) a[1], (int) a[2], (int) a[3]);
              done (pluginChain.chainState());
          } },
        { "setSlotBypass", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 4)
                  pluginChain.setSlotBypass (a[0].toString(), (int) a[1], (int) a[2],
                                             (bool) a[3]);
              done (pluginChain.chainState());
          } },
        { "showSlotUI", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  pluginChain.showSlotUI (a[0].toString(), (int) a[1], (int) a[2]);
              done (juce::var());
          } },
        { "setChannelRouting", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 4)
                  pluginChain.setChannelRouting ((int) a[0], (int) a[1], (int) a[2], (int) a[3]);
              done (pluginChain.chainState());
          } },
        { "addSubmixInsert", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  pluginChain.addSubmixInsertFromCatalog ((int) a[0], a[1].toString());
              done (juce::var());
          } },
        { "removeSubmixSlot", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 2)
                  pluginChain.removeSubmixSlot ((int) a[0], (int) a[1]);
              done (pluginChain.chainState());
          } },
        { "setSubmixLevel", [this] (const Args& a, Completion done)
          {
              if (a.size() >= 3)
                  pluginChain.setSubmixLevel ((int) a[0], (double) a[1], (double) a[2]);
              done (pluginChain.chainState());
          } },
        { "automixApplySession", [this] (const Args& a, Completion done)
          {
              automixApplySession (a.isEmpty() ? juce::String() : a[0].toString(),
                                   a.size() > 1 ? a[1] : juce::var(),
                                   std::move (done));
          } },
        { "automixCaptureStems", [this] (const Args& a, Completion done)
          {
              const double seconds = a.isEmpty() ? 60.0 : (double) a[0];
              automixCaptureStems (std::isfinite (seconds) ? juce::jlimit (10.0, 180.0, seconds) : 60.0,
                                   std::move (done));
          } },
        { "automixCancelCapture", [this] (const Args&, Completion done)
          {
              automixCancelCapture (std::move (done));
          } },
        { "automixMeasure", [this] (const Args&, Completion done)
          {
              automixMeasure (std::move (done));
          } },
        { "automixRevert", [this] (const Args&, Completion done)
          {
              automixRevert (std::move (done));
          } },
        { "getSynthState", [this] (const Args& a, Completion done)
          {
              const int t = a.isEmpty() ? hw.selectedTrack() : (int) a[0];
              done (cs::synthbridge::buildState (audio, t));
          } },
        { "getSynthMeter", [this] (const Args& a, Completion done)
          {
              const int t = a.isEmpty() ? hw.selectedTrack() : (int) a[0];

              const double peak = juce::isPositiveAndBelow (t, cs::AudioEngine::kNumTracks)
                                      ? (double) audio.tracks[(size_t) t].synthOutputPeak()
                                      : 0.0;
              done (peak);
          } },
        { "setSynthParam", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();

              bool ok = true;

              if (a.size() >= 3)
                  ok = cs::synthbridge::applyParam (audio, t, a[1].toString(), a[2]);

              auto state = cs::synthbridge::buildState (audio, t);

              if (! ok)
                  if (auto* o = state.getDynamicObject())
                      o->setProperty ("error", "Unknown parameter: " + a[1].toString());

              // A live edit supersedes a pending audition restore.
              synth.markEdited();

              done (state);
          } },
        { "loadSynthPatch", [this] (const Args& a, Completion done)
          {
              synth.loadPatch (a.isEmpty() ? hw.selectedTrack() : (int) a[0]);
              done (juce::var());
          } },
        { "saveSynthPatch", [this] (const Args& a, Completion done)
          {
              synth.savePatch (a.isEmpty() ? hw.selectedTrack() : (int) a[0]);
              done (juce::var());
          } },
        { "setSynthModConfig", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();

              if (a.size() >= 2)
              {
                  if (a[1].isObject())
                      cs::synthbridge::applyModConfigVar (audio, t, a[1]);
                  else
                      cs::synthbridge::applyModConfig (audio, t, a[1].toString());
              }

              synth.push (t);
              done (cs::synthbridge::buildState (audio, t));
          } },
        { "initSynthPatch", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();
              const int engine = (a.size() >= 2) ? (int) a[1] : 0;
              const auto state = cs::synthbridge::initPatch (audio, t, engine);
              synth.push (t);
              done (state);
          } },
        { "undoSynth", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();
              const auto state = cs::synthbridge::undoSynth (audio, t);
              synth.push (t);
              done (state);
          } },
        { "redoSynth", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();
              const auto state = cs::synthbridge::redoSynth (audio, t);
              synth.push (t);
              done (state);
          } },
        { "getPatchLibrary", [this] (const Args&, Completion done)
          { done (synth.libraryState()); } },
        { "rescanPatchLibrary", [this] (const Args&, Completion done)
          { done (synth.rescanLibrary()); } },
        { "loadLibraryPatch", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();
              const int index = (a.size() >= 2) ? (int) a[1] : -1;
              done (synth.loadLibrary (t, index));
          } },
        { "auditionLibraryPatch", [this] (const Args& a, Completion done)
          {
              const int t = (a.size() >= 1) ? (int) a[0] : hw.selectedTrack();
              const int index = (a.size() >= 2) ? (int) a[1] : -1;
              synth.audition (t, index);
              done (juce::var());
          } },
        { "saveProject", [this] (const Args&, Completion done)
          {
              projectIo.saveProject();
              done (juce::var());
          } },
        { "loadProject", [this] (const Args&, Completion done)
          {
              projectIo.loadProject();
              done (juce::var());
          } },
        { "dismissFirstRun", [this] (const Args&, Completion done)
          {
              firstRun = false;

              if (auto* props = appProperties.getUserSettings())
              {
                  props->setValue ("firstRunDone", true);
                  props->saveIfNeeded();
              }

              done (buildState());
          } },
    };

    // Calls that only read state, audition, export or drive the transport do
    // not change the song; everything else marks the project dirty (for the
    // unsaved-changes prompt and autosave).
    static const std::set<std::string> nonMutating = {
        "getState", "getTimeline", "getTimelineAudioPeaks", "playPad", "showPluginUI", "showAudioSettings", "exportMidi", "renderWav",
        "exportStems", "exportSamples", "exportMp3", "exportAac", "exportDrumProgram",
        "triggerDrumPad", "getDrumPeaks", "drumPlay", "drumStop", "chopDrumSample",
        "chopDrumSampleWith", "getSampleLibrary", "saveDrumKit", "exportProgression",
        "transportPlay", "transportStop", "transportLocate", "transportSetLoop",
        "setMetronome", "setCountIn", "setPunch", "setSongMode",
        "exportDrumMidi", "getMidiMap", "startMidiLearn", "cancelMidiLearn", "getLlmStatus",
        "previewChord", "exportSketch", "recourseRequest", "getPluginCatalog", "scanPlugins",
        "getChainState", "showSlotUI", "getSynthState", "getSynthMeter", "saveSynthPatch",
        "getPatchLibrary", "rescanPatchLibrary", "auditionLibraryPatch", "saveProject",
        "loadProject", "dismissFirstRun", "restoreAutosave", "dismissRecovery", "setPadMode",
        "setNoteRepeatDivision", "setSixteenLevelsMode", "setKnobBank", "setLedFeedback",
        "setMidiOutput", "setMidiInputEnabled", "automixMeasure", "releaseDrumPad", "holdDrumRepeat",
        "releaseDrumRepeat", "setHardwarePadPage"
    };

    for (const auto& route : routes)
    {
        if (nonMutating.count (route.first) != 0)
        {
            opts = opts.withNativeFunction (route.first, route.second);
            continue;
        }

        auto fn = route.second;
        opts = opts.withNativeFunction (route.first, [this, fn] (const Args& a, Completion done)
        {
            projectIo.markDirty();
            fn (a, std::move (done));
        });
    }

    return opts;
}

std::optional<juce::WebBrowserComponent::Resource>
MainComponent::getWebResource (const juce::String& path)
{
    auto name = path;

    if (name.isEmpty() || name == "/")
        name = "index.html";
    else
        name = name.fromLastOccurrenceOf ("/", false, false);

    for (int i = 0; i < ChordStudioWeb::namedResourceListSize; ++i)
    {
        if (juce::String (ChordStudioWeb::originalFilenames[i]).equalsIgnoreCase (name))
        {
            int size = 0;
            const char* data = ChordStudioWeb::getNamedResource (ChordStudioWeb::namedResourceList[i], size);

            if (data == nullptr)
                break;

            std::vector<std::byte> bytes ((size_t) size);
            std::memcpy (bytes.data(), data, (size_t) size);

            return juce::WebBrowserComponent::Resource { std::move (bytes), mimeFor (name) };
        }
    }

    return std::nullopt;
}
