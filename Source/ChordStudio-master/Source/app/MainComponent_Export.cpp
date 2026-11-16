// MainComponent: ChordSeqAI preview and sketch export. Project/file I/O and
// the multi-file exports live in ProjectIoController.
#include "MainComponent.h"
#include "app/MainComponentInternal.h"

#include "chords/Scale.h"
#include "audio/SampleEdit.h"
#include "drums/DrumKitFile.h"
#include "drums/XpmFile.h"
#include "chords/Randomizer.h"
#include "chords/Voicing.h"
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

void MainComponent::previewChord (const juce::String& symbol, int durationMs)
{
    const auto chord = parseChordSymbol (symbol);

    if (! chord.has_value())
    {
        notify (false, "Couldn't read chord symbol: " + symbol);
        return;
    }

    // The sketch honours the same blend + groove as the generated arrangement:
    // voicing style comes from the voicing weights, and - matching the engine -
    // the keys persona overrides the style default when no blend is set.
    const auto style = cs::resolveStyle (comp.settings().styleId, comp.settings().styleBlend);
    cs::VoicingStyle fallback = style.defaultVoicing;

    if (comp.settings().voicingBlend.empty())
        if (const auto* persona = cs::findPersona (comp.settings().keysPersonaId))
            if (persona->instrument == "keys")
                fallback = persona->voicing;

    const auto voicing = voicingFor (*chord, nullptr, comp.settings().voicingBlend, fallback);
    const auto bass = cs::generateBassNote (chord->rootPc, chord->rootPc, false);

    const int base = juce::jlimit (120, 8000, durationMs);
    const double sustain = juce::jlimit (0.0, 1.0, (double) comp.groove().sustain);
    const double density = juce::jlimit (0.0, 1.0, (double) comp.groove().density);
    const int dur = juce::jlimit (80, 8000, (int) std::lround ((double) base * (0.5 + sustain)));
    const int strumMs = (int) std::lround (juce::jlimit (0.0, 1.0, (double) comp.groove().strum) * 60.0);

    const int track = hw.selectedTrack();
    juce::Component::SafePointer<MainComponent> safeThis (this);

    auto on = [this, safeThis, track] (int note, float velocity)
    {
        if (auto* self = safeThis.getComponent())
            self->audio.noteOnTrack (track, note, velocity);
    };

    auto off = [this, safeThis, track] (int note)
    {
        if (auto* self = safeThis.getComponent())
            self->audio.noteOffTrack (track, note);
    };

    // Density drives an arpeggio, but neutral (0.5) is a block chord: the whole
    // lower half of the slider stays block, then 0.5-0.7/0.85/1.0 give 2/3/4
    // subdivisions per beat, walking the voicing up and back down.
    const int rate = density <= 0.5  ? 1
                     : density <= 0.7  ? 2
                     : density <= 0.85 ? 3
                                       : 4;

    if (rate > 1 && voicing.notes.size() >= 2)
    {
        const int steps = juce::jlimit (1, 64, (int) std::lround ((double) base / 60000.0
                                                                  * (double) comp.settings().tempo * rate));
        const int slot = juce::jmax (40, dur / steps);
        const int gateDur = juce::jlimit (30, 4000, (int) std::lround ((double) slot * (0.5 + sustain)));
        const auto& notes = voicing.notes;
        const int n = (int) notes.size();

        on (bass.midi, 0.8f);
        juce::Timer::callAfterDelay (base, [off, note = bass.midi] { off (note); });

        for (int s = 0; s < steps; ++s)
        {
            const int cycle = juce::jmax (1, 2 * n - 1);
            int idx = s % cycle;

            if (idx >= n)
                idx = 2 * n - 2 - idx;   // reflect: up then down

            const int note = notes[(size_t) juce::jlimit (0, n - 1, idx)];
            const int at = (int) ((double) s * (double) slot);

            juce::Timer::callAfterDelay (at, [on, note] { on (note, 0.8f); });
            juce::Timer::callAfterDelay (at + gateDur, [off, note] { off (note); });
        }

        return;
    }

    if (strumMs <= 3 || voicing.notes.size() < 2)
    {
        audio.playChordOnTrack (hw.selectedTrack(), voicing.notes, bass.midi, 0.85f, dur);
        return;
    }

    // Strummed: roll the notes in, then release everything together.
    on (bass.midi, 0.8f);
    juce::Timer::callAfterDelay (dur, [off, note = bass.midi] { off (note); });

    for (size_t k = 0; k < voicing.notes.size(); ++k)
    {
        const int note = voicing.notes[k];
        const int delay = (int) (k * (size_t) strumMs);

        juce::Timer::callAfterDelay (delay, [on, note] { on (note, 0.82f); });
        juce::Timer::callAfterDelay (delay + dur, [off, note] { off (note); });
    }
}

void MainComponent::exportSketch (const juce::Array<juce::var>& symbols, int tempo, int beatsPerChord)
{
    if (symbols.isEmpty())
    {
        notify (false, "The ChordSeqAI sketch is empty.");
        return;
    }

    juce::StringArray chords;

    for (const auto& s : symbols)
        chords.add (s.toString());

    auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                     .getChildFile ("ChordStudio_Sketch.mid");

    const auto blend = comp.settings().voicingBlend;
    cs::VoicingStyle fallbackVoicing = cs::resolveStyle (comp.settings().styleId, comp.settings().styleBlend).defaultVoicing;

    if (blend.empty())
        if (const auto* persona = cs::findPersona (comp.settings().keysPersonaId))
            if (persona->instrument == "keys")
                fallbackVoicing = persona->voicing;
    const double sustain = juce::jlimit (0.0, 1.0, (double) comp.groove().sustain);
    const int strumMs = (int) std::lround (juce::jlimit (0.0, 1.0, (double) comp.groove().strum) * 60.0);

    chooser = std::make_unique<juce::FileChooser> ("Export ChordSeqAI sketch", start, "*.mid");

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, chords, tempo, beatsPerChord, blend, fallbackVoicing, sustain, strumMs]
                          (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              if (! file.hasFileExtension ("mid"))
                                  file = file.withFileExtension ("mid");

                              constexpr int beatsPerBar = 4;
                              const int perChord = juce::jlimit (1, 8, beatsPerChord);
                              const double noteDur = juce::jlimit (0.2, (double) perChord * 1.5,
                                                                   (double) perChord * (0.5 + sustain));
                              const double strumBeats = (double) strumMs * (double) tempo / 60000.0;

                              cs::Sequence seq;
                              seq.name = "ChordSeqAI Sketch";
                              seq.tempo = (double) juce::jlimit (30, 300, tempo);
                              seq.beatsPerBar = beatsPerBar;
                              seq.totalBars = juce::jmax (1, (int) std::ceil ((double) chords.size() * perChord / beatsPerBar));

                              cs::Voicing previous;
                              bool hasPrevious = false;

                              for (int i = 0; i < chords.size(); ++i)
                              {
                                  const auto chord = parseChordSymbol (chords[i]);

                                  if (! chord.has_value())
                                      continue;

                                  const auto voicing = voicingFor (*chord, hasPrevious ? &previous : nullptr,
                                                                   blend, fallbackVoicing);
                                  previous = voicing;
                                  hasPrevious = true;

                                  const double positionBeats = (double) i * perChord;
                                  const int bar = (int) (positionBeats / beatsPerBar) + 1;
                                  const double beat = std::fmod (positionBeats, (double) beatsPerBar) + 1.0;

                                  for (size_t k = 0; k < voicing.notes.size(); ++k)
                                  {
                                      cs::NoteEvent e;
                                      e.track = 0;
                                      e.bar = bar;
                                      e.beat = beat + (double) k * strumBeats;
                                      e.midi = voicing.notes[k];
                                      e.velocity = 92;
                                      e.durationBeats = noteDur;
                                      seq.events.push_back (e);
                                  }

                                  const auto bass = cs::generateBassNote (chord->rootPc, chord->rootPc, false);
                                  cs::NoteEvent b;
                                  b.track = 1;
                                  b.bar = bar;
                                  b.beat = beat;
                                  b.midi = bass.midi;
                                  b.velocity = 100;
                                  b.durationBeats = perChord;
                                  seq.events.push_back (b);
                              }

                              const bool ok = cs::writeMidiFile (seq, file.getFullPathName().toStdString());

                              notify (ok, ok ? "Sketch MIDI exported: " + file.getFileName()
                                             : juce::String ("Sketch MIDI export failed."));
                          });
}
