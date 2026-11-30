#include <JuceHeader.h>
#include "ChordProgression.h"
#include <cstdio>
#include <fstream>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <cmath>

static void writeVarLen (std::vector<uint8_t>& b, uint32_t v) {
    uint32_t buf = v & 0x7F;
    while ((v >>= 7)) { buf <<= 8; buf |= ((v & 0x7F) | 0x80); }
    while (true) { b.push_back ((uint8_t)(buf & 0xFF)); if (buf & 0x80) buf >>= 8; else break; }
}
static void push16 (std::vector<uint8_t>& b, uint16_t v) { b.push_back(v>>8); b.push_back(v&0xFF); }
static void push32 (std::vector<uint8_t>& b, uint32_t v) { b.push_back(v>>24); b.push_back((v>>16)&0xFF); b.push_back((v>>8)&0xFF); b.push_back(v&0xFF); }

struct Ev { uint32_t tick; std::vector<uint8_t> data; int order; };
static void writeMidi (const juce::File& f, const std::vector<std::pair<int,int>>& notes, int tpq=480, int bpm=90) {
    // notes: (midi, startTick), ( -midi-1, endTick) encoded as pairs? easier: struct
}
struct NoteEv { int note; int vel; uint32_t start; uint32_t end; };

static bool writeMidiNotes (const juce::File& f, const std::vector<NoteEv>& notes, int tpq=480, int bpm=90) {
    std::vector<Ev> evs;
    // tempo
    int mpq = 60000000 / std::max(1,bpm);
    Ev tempo; tempo.tick=0; tempo.order=0; tempo.data={0xFF,0x51,0x03,(uint8_t)((mpq>>16)&0xFF),(uint8_t)((mpq>>8)&0xFF),(uint8_t)(mpq&0xFF)}; evs.push_back(tempo);
    for (auto& n : notes) {
        Ev on; on.tick=n.start; on.order=1; on.data={0x90,(uint8_t)juce::jlimit(0,127,n.note),(uint8_t)juce::jlimit(1,127,n.vel)}; evs.push_back(on);
        Ev off; off.tick=n.end; off.order=0; off.data={0x80,(uint8_t)juce::jlimit(0,127,n.note),0}; evs.push_back(off);
    }
    std::sort(evs.begin(), evs.end(), [](auto& a, auto& b){ if(a.tick!=b.tick) return a.tick<b.tick; return a.order<b.order; });
    std::vector<uint8_t> trk;
    uint32_t last=0;
    for (auto& e: evs) { uint32_t d=e.tick-last; last=e.tick; writeVarLen(trk,d); trk.insert(trk.end(), e.data.begin(), e.data.end()); }
    writeVarLen(trk,0); trk.insert(trk.end(), {0xFF,0x2F,0x00});
    std::vector<uint8_t> out;
    out.insert(out.end(), {'M','T','h','d'}); push32(out,6); push16(out,0); push16(out,1); push16(out,(uint16_t)tpq);
    out.insert(out.end(), {'M','T','r','k'}); push32(out,(uint32_t)trk.size()); out.insert(out.end(), trk.begin(), trk.end());
    return f.replaceWithData(out.data(), out.size());
}

static void addStep (std::vector<NoteEv>& out, const romp::ChordStep& step, uint32_t startTick, uint32_t endTick, int baseVel, int strumTicks) {
    auto notes = romp::ChordProgression::notesForStep(step);
    for (size_t i=0;i<notes.size();++i) {
        int v = juce::jlimit(1,127, baseVel + (i==0?8:0) - (int)i*2 + (int)std::round(4.0 * std::sin(i*2.3)));
        uint32_t s = startTick;
        if (strumTicks > 0 && notes.size() > 1)
            s += (uint32_t)((i * (size_t)strumTicks) / (notes.size()-1));
        uint32_t e = endTick > 20 ? endTick - 20 : endTick;
        if (e <= s+10) e = s+10;
        out.push_back({notes[i], v, s, e});
    }
}

int main() {
    const auto outDir = juce::File("C:/Users/Asus/AppData/Local/Temp/opencode/midi-ref/our-engine");
    outDir.createDirectory();
    auto& styles = romp::chordStyles();
    struct Case { const char* style; int root; int scale; const char* name; } cases[] = {
        {"soul",0,0,"soul-C-maj"}, {"gospel",0,0,"gospel-C-maj"}, {"rnb",8,1,"rnb-Ab-min"},
        {"neo-soul",2,1,"neosoul-D-min"}, {"hip-hop",10,1,"hiphop-Bb-min"}, {"trap",1,1,"trap-Db-min"},
        {"trap-soul",6,1,"trapsoul-Fs-min"}, {"lofi",9,1,"lofi-A-min"},
    };
    for (auto& c : cases) {
        romp::ChordProgression p;
        int si = romp::chordStyleIndex(c.style);
        p.generateProgression(si, c.root, c.scale, 42, 8);
        auto snap = p.getSnapshot();
        std::vector<NoteEv> notes;
        const uint32_t stepTicks = 480 * 2; // 2 beats
        for (int i=0;i<snap.length;++i) {
            auto& s = snap.steps[(size_t)i];
            if (!s.enabled) continue;
            int vel = styles[(size_t)si].velAccent;
            int strumTicks = (int) (480.0 * (styles[(size_t)si].strumMs / 1000.0) * 2.0); // rough at 120bpm; 480tpq
            strumTicks = juce::jlimit(0, 60, strumTicks);
            addStep(notes, s, (uint32_t)i*stepTicks, (uint32_t)(i+1)*stepTicks, vel, strumTicks);
        }
        auto f = outDir.getChildFile(juce::String(c.name) + ".mid");
        writeMidiNotes(f, notes, 480, 90);
        // print metrics
        double avgNotes=0; int ext=0, seventh=0, triads=0;
        for (int i=0;i<snap.length;++i){ auto n=romp::ChordProgression::notesForStep(snap.steps[(size_t)i]); avgNotes+=n.size(); if(n.size()>=4) ext++; if(n.size()==4) seventh++; if(n.size()==3) triads++; }
        avgNotes/=std::max(1,snap.length);
        std::printf("%s\tsteps=%d\tavgNotes=%.2f\text=%d\ttriads=%d\n", c.name, snap.length, avgNotes, ext, triads);
    }
    std::printf("wrote to %s\n", outDir.getFullPathName().toRawUTF8());
    return 0;
}