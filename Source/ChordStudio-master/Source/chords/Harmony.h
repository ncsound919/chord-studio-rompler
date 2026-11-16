#pragma once

#include "Chord.h"
#include "Voicing.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

// GCC 13+ emits -Wdangling-reference (enabled by -Wextra) for any function that
// returns a reference and takes a reference argument, because the result might
// alias the argument. nodeSetForScale returns a reference into a function-local
// static cache, never into `scaleId`, so this is a documented false positive;
// GCC's recommended remedy is the gnu::no_dangling attribute. The macro is empty
// on compilers that do not understand the attribute.
#if defined(__has_attribute)
#  if __has_attribute(no_dangling)
#    define CS_NO_DANGLING __attribute__((no_dangling))
#  endif
#endif
#ifndef CS_NO_DANGLING
#  define CS_NO_DANGLING
#endif

namespace cs
{
    enum class HarmonicFunction
    {
        Tonic,
        Subdominant,
        Dominant,
        TonicSubstitute,
        SubdominantMinor
    };

    enum class Cadence { Authentic, Plagal, Backdoor, Deceptive };

    struct ChordNode
    {
        std::string roman;
        int rootOffset = 0;
        std::string quality = "maj7";
        HarmonicFunction fn = HarmonicFunction::Tonic;
        bool isSecondaryDominant = false;
        bool isBorrowed = false;
        int extensionLevel = 2;   // 1 triad, 2 seventh, 3 ninth, 4 eleventh/thirteenth/altered
        int bassOffset = -1;
    };

    // Every available chord in a key, derived from function (diatonic + extensions
    // + modal interchange + computed secondary dominants + computed tritone subs).
    const std::map<std::string, ChordNode>& nodeSet();

    std::vector<const ChordNode*> nodesForComplexity (int complexity);

    // Scale-aware: derive the functional chord set from a scale's intervals
    // (stack scale-thirds, detect quality, assign function). "major" returns
    // the hand-tuned set above; minor-family scales also merge harmonic minor.
    const std::map<std::string, ChordNode>& nodeSetForScale (const std::string& scaleId) CS_NO_DANGLING;
    std::vector<const ChordNode*> nodesForComplexityForScale (int complexity,
                                                              const std::string& scaleId);

    const ChordNode* findNodeIn (const std::map<std::string, ChordNode>& nodes,
                                 const std::string& roman);
    const ChordNode* tonicNode (const std::map<std::string, ChordNode>& nodes);

    struct StyleProfile
    {
        std::string id;
        std::string name;
        double favorsSecondaryDominants = 1.0;
        double favorsTritoneSubs = 1.0;
        double favorsBorrowed = 1.0;
        double favorsExtensions = 1.0;
        double favorsPlaning = 1.0;     // parallel chromatic slides (same family, root +/-1-2)
        double favorsStaticVamp = 1.0;  // lean: >1 softens root-repeat damping so vamps sit still
        Cadence preferredCadence = Cadence::Authentic;
        VoicingStyle defaultVoicing = VoicingStyle::Close;
        double swing = 0.0;
        int defaultTempo = 92;
    };

    const std::vector<StyleProfile>& styleProfiles();
    const StyleProfile* findStyleProfile (const std::string& id);

    // Append style profiles from a CSV file, so a harmonic personality can be
    // added without a rebuild. Mirrors loadScalesFromCsv(). Row format:
    //   id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo[,planing,staticVamp]
    // cadence is authentic|plagal|backdoor|deceptive and voicing is one of the
    // voicingStyleId() values. The trailing planing/staticVamp weights are
    // optional and default to 1.0, so existing 10-field rows keep loading.
    // Lines beginning with # are comments. A row whose
    // id already exists is skipped, so loading twice is a no-op.
    // Returns the number of profiles added.
    int loadStyleProfilesFromCsv (const std::string& path);

    // Weighted blend of several harmonic sensibilities. Enum-ish fields
    // (preferred cadence, default voicing) come from the heaviest contributor;
    // the continuous "favors" weights are averaged. Empty input falls back to
    // the given id, then to "soul".
    StyleProfile blendStyles (const std::vector<std::pair<std::string, double>>& styles);
    StyleProfile resolveStyle (const std::string& styleId,
                               const std::vector<std::pair<std::string, double>>& blend);

    double functionTransitionWeight (HarmonicFunction from, HarmonicFunction to);
    double scoreTransition (const ChordNode& from, const ChordNode& to, const StyleProfile& profile);

    ChordNode tritoneSubOf (const ChordNode& node);
    ChordNode secondaryDominantOf (const ChordNode& target, bool extended);

    // Resolve a node to a concrete chord in the given key.
    Chord chordForNode (int keyPc, const ChordNode& node);
    std::string chordNameFor (int keyPc, const ChordNode& node);

    const ChordNode* findNode (const std::string& roman);
    const ChordNode* findNodeByOffsetQuality (int rootOffset, const std::string& quality);
}

#undef CS_NO_DANGLING
