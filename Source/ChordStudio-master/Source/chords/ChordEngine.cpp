#include "ChordEngine.h"
#include "Reharm.h"

#include <algorithm>
#include <cmath>

namespace cs
{
    namespace
    {
        int positiveMod (int v, int m) { return ((v % m) + m) % m; }

bool isChromatic (const ChordNode& n)
        {
            return n.isSecondaryDominant || n.roman.rfind ("sub(", 0) == 0;
        }

        // Exclusions are roman substrings: "sub(" bans tritone subs, "V7/ii"
        // bans that secondary dominant, "bVII" bans that borrowed degree.
        bool isExcluded (const std::string& roman,
                         const std::vector<std::string>& patterns)
        {
            for (const auto& p : patterns)
                if (! p.empty() && roman.find (p) != std::string::npos)
                    return true;

            return false;
        }
    }

    // Where a dominant-function / chromatic chord wants to go.
    //   V7/x, V13/x  -> x
    //   sub(anything) -> down a semitone (tritone-sub resolution)
    //   plain dominant -> down a fifth (falling back to down a semitone)
    const ChordNode* resolveTarget (const ChordNode& n,
                                    const std::map<std::string, ChordNode>& nodes)
        {
            std::string inner = n.roman;

            if (n.roman.rfind ("sub(", 0) == 0 && n.roman.size() > 5 && n.roman.back() == ')')
                inner = n.roman.substr (4, n.roman.size() - 5);

            if (const auto slash = inner.find ('/'); slash != std::string::npos)
                if (const auto* t = findNodeIn (nodes, inner.substr (slash + 1)))
                    return t;

            const bool isSub = n.roman.rfind ("sub(", 0) == 0;
            const int fifthDown = positiveMod (n.rootOffset + 5, 12);
            const int semiDown = positiveMod (n.rootOffset + 11, 12);
            const int primary = isSub ? semiDown : fifthDown;
            const int secondary = isSub ? fifthDown : semiDown;

            auto bestAtOffset = [&nodes] (int targetOffset) -> const ChordNode*
            {
                if (const auto* tonic = tonicNode (nodes))
                    if (tonic->rootOffset == targetOffset)
                        return tonic;

                const ChordNode* best = nullptr;

                for (const auto& kv : nodes)
                {
                    const auto& c = kv.second;

                    if (c.rootOffset != targetOffset || c.isSecondaryDominant)
                        continue;

                    if (best == nullptr || c.extensionLevel < best->extensionLevel)
                        best = &c;
                }

                return best;
            };

            if (const auto* p = bestAtOffset (primary))
                return p;

            return bestAtOffset (secondary);
        }

    namespace
    {
        const ChordNode* pendingAfter (const ChordNode& chosen,
                                       const std::map<std::string, ChordNode>& nodes)
        {
            if (! isChromatic (chosen) && ! isDominantQuality (chosen.quality))
                return nullptr;

            return resolveTarget (chosen, nodes);
        }

        // Tuning for the selection heuristics below. The damping array is indexed
        // by how far back the matching root was: the immediately preceding root
        // is discouraged hardest, older ones progressively less.
        constexpr int kRecentWindow = 3;
        constexpr double kRootRepeatDamping[kRecentWindow] = { 0.15, 0.45, 0.70 };
        constexpr double kLookaheadWeight = 0.35;

        // The pool filter rejects a candidate that repeats the current *roman*,
        // which still allows I -> Imaj7 or V7 -> V13: different romans, same
        // root. Those produced the runs of repeated roots in generated output,
        // so weight by recent root as well. Static-vamp voices (>1.0) soften
        // the damping so two-chord loops can sit still; anything below 1.0
        // tightens it. Built-ins all use 1.0, so default behavior is unchanged.
        double repetitionDamping (int rootPc, const std::vector<int>& recentRoots,
                                  double staticVamp = 1.0)
        {
            double damping = 1.0;
            int back = 0;

            const double favor = staticVamp > 0.0 ? staticVamp : 1.0;

            for (auto it = recentRoots.rbegin(); it != recentRoots.rend() && back < kRecentWindow; ++it, ++back)
                if (*it == rootPc)
                {
                    const double base = kRootRepeatDamping[back];
                    damping *= 1.0 - (1.0 - base) / favor;
                }

            return damping;
        }

        // One-step lookahead: the strongest continuation each pool entry leaves
        // available. Without it the walk weighs only the step it is taking and
        // can move somewhere with nothing good to follow.
        //
        // Computed once per section rather than per chord: the pool and the
        // style profile are fixed for a section, so this is O(pool^2) per
        // section instead of per chord. scoreTransition does string work, and
        // per-chord recomputation was too expensive to justify.
        std::vector<double> buildLookahead (const std::vector<const ChordNode*>& pool,
                                            const StyleProfile& profile)
        {
            std::vector<double> best (pool.size(), 0.0);

            for (size_t i = 0; i < pool.size(); ++i)
                for (const auto* other : pool)
                    if (other->roman != pool[i]->roman)
                        best[i] = std::max (best[i], scoreTransition (*pool[i], *other, profile));

            const double peak = *std::max_element (best.begin(), best.end());

            // Normalize to a multiplier around 1.0 so the immediate transition
            // weight stays the dominant term.
            for (auto& value : best)
                value = peak > 0.0
                          ? (1.0 - kLookaheadWeight) + kLookaheadWeight * (value / peak)
                          : 1.0;

            return best;
        }

        // Choose the next chord. A pending resolution dominates; chromatic chords
        // are only offered when there is a following chord for them to resolve into.
        // positionT is 0..1 through the section: early bars lean tonic (setup),
        // late bars lean dominant (peak) so long sections arc instead of drift.
const ChordNode* chooseNext (const ChordNode& current,
                                     const ChordNode* pending,
                                     bool pendingStrict,
                                     const std::vector<const ChordNode*>& pool,
                                     const std::vector<double>& poolLookahead,
                                     const std::vector<int>& recentRoots,
                                     const std::map<std::string, ChordNode>& nodes,
                                     const StyleProfile& profile,
                                     const std::vector<std::string>& excludePatterns,
                                     double positionT,
                                     std::mt19937& rng,
                                     bool hasNext)
        {
if (pending != nullptr && pending->roman != current.roman
                && ! isExcluded (pending->roman, excludePatterns))
            {
                if (pendingStrict)
                    return pending;

                std::uniform_real_distribution<double> coin (0.0, 1.0);

                if (coin (rng) < 0.85)
                    return pending;
            }

            std::vector<const ChordNode*> items;
            std::vector<double> weights;

for (size_t i = 0; i < pool.size(); ++i)
            {
                const auto* n = pool[i];

                // Same roman repeats are normally forbidden (a walk should
                // move), but vamp styles with a high staticVamp lean are
                // allowed to sit on the same chord - the scoreTransition
                // same-roman penalty and softened root damping shape how long.
                if (n->roman == current.roman && profile.favorsStaticVamp < 1.5)
                    continue;

                if (isExcluded (n->roman, excludePatterns))
                    continue;

                if (isChromatic (*n) || isDominantQuality (n->quality))
                {
                    // A dominant may only appear if it has somewhere to resolve.
                    if (! hasNext || resolveTarget (*n, nodes) == nullptr)
                        continue;
                }

double weight = scoreTransition (current, *n, profile);

                // A true vamp repeat (same chord) is a deliberate sit, not the
                // "same root, different chord" accident root-damping exists to
                // discourage - exempt it so vamp styles can actually hold.
                if (n->roman != current.roman)
                    weight *= repetitionDamping (n->rootOffset, recentRoots, profile.favorsStaticVamp);

                // Tension arc: setup early, peak late. Cadence enforcement owns
                // the final two slots, so this shapes the approach into them.
                if (positionT < 0.33
                    && (n->fn == HarmonicFunction::Tonic
                        || n->fn == HarmonicFunction::TonicSubstitute))
                    weight *= 1.4;
                else if (positionT > 0.66)
                {
                    if (n->fn == HarmonicFunction::Dominant)
                        weight *= 1.5;
                    else if (n->fn == HarmonicFunction::Tonic)
                        weight *= 0.7;
                }

                if (i < poolLookahead.size())
                    weight *= poolLookahead[i];

                items.push_back (n);
                weights.push_back (std::max (weight, 1.0e-6));
            }

            if (items.empty())
                return &current;

            std::discrete_distribution<size_t> dist (weights.begin(), weights.end());
            return items[dist (rng)];
        }

        // A chord that resolves into `target` (a dominant, secondary dominant
        // or tritone sub whose resolveTarget lands on target's root), chosen
        // with the style's device weights. preferSub biases toward subs.
        const ChordNode* dominantInto (const ChordNode& target,
                                       const std::map<std::string, ChordNode>& nodes,
                                       const StyleProfile& style,
                                       const std::vector<std::string>& excludePatterns,
                                       std::mt19937& rng,
                                       bool preferSub = false,
                                       bool exactTarget = false,
                                       bool plainOnly = false)
        {
            std::vector<const ChordNode*> items;
            std::vector<double> weights;

            for (const auto& kv : nodes)
            {
                const auto& n = kv.second;

                if (n.rootOffset == target.rootOffset || isExcluded (n.roman, excludePatterns))
                    continue;

                if (! isChromatic (n) && ! isDominantQuality (n.quality))
                    continue;

                if (plainOnly && isChromatic (n))
                    continue;

                const auto* t = resolveTarget (n, nodes);

                if (t == nullptr || t->rootOffset != target.rootOffset
                    || (exactTarget && t->roman != target.roman))
                    continue;

                const bool isSub = n.roman.rfind ("sub(", 0) == 0;
                double w = 1.0;

                if (isSub)
                    w *= style.favorsTritoneSubs * (preferSub ? 4.0 : 1.0);
                else if (n.isSecondaryDominant)
                    w *= style.favorsSecondaryDominants;
                else
                    w *= 1.5;

                // Prefer plainer colours (V7 over V13) unless the style likes extensions.
                w *= n.extensionLevel <= 2 ? 1.0 : style.favorsExtensions * 0.5;

                items.push_back (&n);
                weights.push_back (std::max (1.0e-3, w));
            }

            if (items.empty())
                return nullptr;

            std::discrete_distribution<size_t> dist (weights.begin(), weights.end());
            return items[dist (rng)];
        }

        // Last resort for a turnaround: a diatonic chord a fifth above the
        // target (ii -> V style) or a half step above it (planing down).
        const ChordNode* approachInto (const ChordNode& target,
                                       const std::map<std::string, ChordNode>& nodes,
                                       const std::vector<std::string>& excludePatterns,
                                       std::mt19937& rng)
        {
            std::vector<const ChordNode*> items;
            std::vector<double> weights;

            for (const auto& kv : nodes)
            {
                const auto& n = kv.second;

                if (isChromatic (n) || isExcluded (n.roman, excludePatterns))
                    continue;

                const int up = ((n.rootOffset - target.rootOffset) % 12 + 12) % 12;

                if (up == 7 || up == 1)
                {
                    items.push_back (&n);
                    weights.push_back (up == 7 ? 3.0 : 1.0);
                }
            }

            if (items.empty())
                return nullptr;

            std::discrete_distribution<size_t> dist (weights.begin(), weights.end());
            return items[dist (rng)];
        }

        // Every secondary dominant / tritone sub must be followed by the chord
        // it resolves to. Later passes (cadence, turnaround, hook recall) can
        // overwrite the resolution the walk planned -- 46% of jazz tritone subs
        // came out as bII7 -> V7. Walk backwards and re-aim each broken one at
        // the chord that actually follows it.
        void repairResolutions (std::vector<ChordNode>& seq,
                                const std::map<std::string, ChordNode>& nodes,
                                const StyleProfile& style,
                                const std::vector<std::string>& excludePatterns,
                                std::mt19937& rng)
        {
            if (seq.size() < 2)
                return;

            for (int i = (int) seq.size() - 2; i >= 0; --i)
            {
                if (! isChromatic (seq[(size_t) i]))
                    continue;

                const auto* t = resolveTarget (seq[(size_t) i], nodes);
                const auto& next = seq[(size_t) (i + 1)];

                // A held chord repeats its slot; the obligation belongs to the
                // last repetition.
                if (t != nullptr && (t->roman == next.roman || next.roman == seq[(size_t) i].roman))
                    continue;

                const bool wasSub = seq[(size_t) i].roman.rfind ("sub(", 0) == 0;

                // A chromatic chord aimed exactly at what follows; failing
                // that, a plain (diatonic) dominant of it, which carries no
                // obligation; failing that, the tonic.
                if (const auto* fix = dominantInto (next, nodes, style, excludePatterns, rng, wasSub, true))
                    seq[(size_t) i] = *fix;
                else if (const auto* plain = dominantInto (next, nodes, style, excludePatterns, rng, false, false, true))
                    seq[(size_t) i] = *plain;
                else if (const auto* tonic = tonicNode (nodes))
                    seq[(size_t) i] = *tonic;
            }
        }

        enum class SectionEnding { Cadence, HalfCadence, Loop };

        // Where a section's harmony should land. The old engine forced the
        // style cadence onto every section, so every intro, verse, hook and
        // outro of a song ended on the same two chords and no section looped
        // back into its own bar 1. Now: the song's last section, choruses and
        // bridges cadence; a pre-chorus ends on the dominant; loop sections
        // (intro, verse, breakdown, interlude, vamp) turn around into their own
        // first chord so they can repeat.
        SectionEnding endingFor (SectionRole role, bool lastSection)
        {
            if (lastSection || role == SectionRole::Chorus || role == SectionRole::Bridge)
                return SectionEnding::Cadence;

            if (role == SectionRole::PreChorus)
                return SectionEnding::HalfCadence;

            return SectionEnding::Loop;
        }

void enforceCadence (std::vector<ChordNode>& sequence,
                             Cadence cadence,
                             const std::vector<std::string>& excludePatterns,
                             const std::map<std::string, ChordNode>& nodes)
        {
            if (sequence.size() < 4)
                return;

            auto setAt = [&nodes, &excludePatterns] (std::vector<ChordNode>& seq, size_t idx,
                                   std::initializer_list<const char*> romans)
            {
                for (const auto* r : romans)
                {
                    if (isExcluded (r, excludePatterns))
                        continue;

                    if (const auto* n = findNodeIn (nodes, r))
                    {
                        seq[idx] = *n;
                        return;
                    }
                }
            };

            const size_t last = sequence.size() - 1;
            const size_t penult = sequence.size() - 2;

            switch (cadence)
            {
                case Cadence::Authentic:
                    setAt (sequence, penult, { "V7", "V", "v7", "v" });
                    setAt (sequence, last,   { "Imaj7", "I", "i7", "i" });
                    break;
                case Cadence::Plagal:
                    setAt (sequence, penult, { "IVmaj7", "IV", "iv7", "iv" });
                    setAt (sequence, last,   { "Imaj7", "I", "i7", "i" });
                    break;
                case Cadence::Backdoor:
                    setAt (sequence, penult, { "bVII13", "bVII7", "IV", "iv" });
                    setAt (sequence, last,   { "Imaj7", "I", "i7", "i" });
                    break;
                case Cadence::Deceptive:
                    // Major: V -> vi. Minor: V -> bVI (the diatonic VI).
                    setAt (sequence, penult, { "V7", "V", "v7", "v" });
                    setAt (sequence, last,   { "vi7", "vi", "bVImaj7", "bVI", "bVImaj9" });
                    break;
            }
        }

        // Turnaround: the two slots feeding the final cadence get their own
        // vocabulary (ii-V / sub-V / chromatic approach) instead of whatever
        // the walk happened to leave there. Runs before enforceCadence, which
        // owns the final two slots. An archetype's turnaround pair wins when
        // both romans resolve; otherwise the style's device prefs choose.
void applyTurnaround (std::vector<ChordNode>& sequence,
                              const StyleProfile& profile,
                              const Archetype* archetype,
                              const std::vector<std::string>& excludePatterns,
                              const std::map<std::string, ChordNode>& nodes)
        {
            if (sequence.size() < 6)
                return;

            const size_t first = sequence.size() - 4;
            const size_t second = sequence.size() - 3;

            auto tryPair = [&nodes, &sequence, &excludePatterns, first, second] (const std::string& a,
                                                               const std::string& b)
            {
                if (isExcluded (a, excludePatterns) || isExcluded (b, excludePatterns))
                    return false;

                const auto* na = findNodeIn (nodes, a);
                const auto* nb = findNodeIn (nodes, b);

                if (na == nullptr || nb == nullptr)
                    return false;

                sequence[first] = *na;
                sequence[second] = *nb;
                return true;
            };

            // Obligations attach to chromatic chords present in the final
            // sequence: a secondary dominant or sub() must be followed by its
            // resolveTarget. The walk guarantees this, so the zone we rewrite
            // must re-establish it:
            //   R1: if the chord before the zone is chromatic, the zone opens
            //       with its target;
            //   R2: if the zone's first slot ends up chromatic, the second
            //       slot carries its target;
            //   (a chromatic second slot is exempt: the cadence owns the tail.)
            auto owedTarget = [&nodes] (const ChordNode& n) -> const ChordNode*
            {
                if (! (n.isSecondaryDominant || n.roman.rfind ("sub(", 0) == 0))
                    return nullptr;

                return resolveTarget (n, nodes);
            };

            const ChordNode before = sequence[first - 1];
            bool pairInstalled = false;

            if (archetype != nullptr && archetype->turnaround.size() >= 2)
            {
                const auto& t = archetype->turnaround;
                pairInstalled = tryPair (t[t.size() - 2], t[t.size() - 1]);
            }
            else if (profile.favorsTritoneSubs >= 1.2)
            {
                pairInstalled = tryPair ("ii7", "sub(V7)");
            }
            else if (profile.favorsSecondaryDominants >= 1.2)
            {
                pairInstalled = tryPair ("V7/ii", "ii7");
            }
            else if (profile.favorsBorrowed >= 1.3)
            {
                pairInstalled = tryPair ("iv7", "bVII7");
            }
            else
            {
                pairInstalled = tryPair ("ii7", "V7");
            }

            if (! pairInstalled)
                return;

            if (const auto* owed = owedTarget (before))
                sequence[first] = *owed;

            if (const auto* owed = owedTarget (sequence[first]))
                sequence[second] = *owed;
        }

        // The reharmonization a section should use: its role's override when one
        // is listed, otherwise the song-wide setting.
        int strategyForRole (const EngineSettings& settings, SectionRole role)
        {
            const std::string name = roleName (role);

            for (const auto& entry : settings.reharmByRole)
                if (entry.first == name)
                    return entry.second;

            return settings.reharmStrategy;
        }

        // Apply a reharmonization and carry the bar/beat grid with it.
        //
        // Expansion strategies emit several chords for one original slot; those
        // chords subdivide that slot's beats. Where a slot is too coarse to hold
        // its whole group at distinct integer beats, the strategy's inserted
        // chords are dropped from the back until the group fits - every origin
        // slot keeps exactly one primary chord, so a tight grid degrades the
        // reharmonization instead of discarding it wholesale.
void applyReharm (std::vector<ChordNode>& seq,
                          std::vector<int>& bars,
                          std::vector<int>& beats,
                          const SectionDef& def,
                          ReharmStrategy strategy,
                          const std::vector<std::string>& excludePatterns,
                          const std::string& scaleId)
        {
            if (seq.empty() || bars.size() != seq.size() || beats.size() != seq.size())
                return;

            auto reharmed = reharmonizeMapped (seq, strategy, scaleId);

            if (reharmed.empty())
                return;

            // Exclusions win over reharm: a device the user banned must not
            // sneak back through an overlay. Drop excluded chords entirely;
            // if that empties an origin slot, drop the group's remaining
            // members too (the primary is gone).
            if (! excludePatterns.empty())
            {
                std::vector<ReharmedChord> kept;

                for (const auto& rc : reharmed)
                    if (! isExcluded (rc.chord.roman, excludePatterns))
                        kept.push_back (rc);

                if (kept.empty())
                    return;

                reharmed = std::move (kept);
            }

            const int beatsPerBar = std::max (1, def.beatsPerBar);
            const int sectionBeats = std::max (1, def.lengthBars * beatsPerBar);

            auto absoluteBeat = [beatsPerBar] (int bar, int beat)
            {
                return (bar - 1) * beatsPerBar + (beat - 1);
            };

            // Start and end of every original slot, in beats from the section start.
            const size_t slotCount = seq.size();
            std::vector<int> slotStart (slotCount), slotEnd (slotCount);

            for (size_t i = 0; i < slotCount; ++i)
            {
                slotStart[i] = absoluteBeat (bars[i], beats[i]);
                slotEnd[i] = (i + 1 < slotCount) ? absoluteBeat (bars[i + 1], beats[i + 1])
                                                 : sectionBeats;

                if (slotEnd[i] <= slotStart[i])
                    slotEnd[i] = slotStart[i] + 1;
            }

            std::vector<ChordNode> newSeq;
            std::vector<int> newBars, newBeats;

            for (size_t i = 0; i < reharmed.size(); )
            {
                const size_t origin = reharmed[i].originIndex;
                size_t groupEnd = i;

                while (groupEnd < reharmed.size() && reharmed[groupEnd].originIndex == origin)
                    ++groupEnd;

                if (origin >= slotCount)
                {
                    i = groupEnd;
                    continue;
                }

                // Drop inserted chords from the back until the group fits the slot.
                std::vector<const ReharmedChord*> group;

                for (size_t k = i; k < groupEnd; ++k)
                    group.push_back (&reharmed[k]);

                const size_t span = (size_t) std::max (1, slotEnd[origin] - slotStart[origin]);

                for (size_t k = group.size(); k-- > 0 && group.size() > span; )
                    if (group[k]->inserted)
                        group.erase (group.begin() + (long) k);

                // A pathological strategy could still leave more primaries than
                // beats; keep the earliest that fit rather than stacking chords.
                if (group.size() > span)
                    group.resize (span);

                for (size_t k = 0; k < group.size(); ++k)
                {
                    const int offset = (int) ((k * span) / group.size());
                    const int position = slotStart[origin] + offset;

                    newSeq.push_back (group[k]->chord);
                    newBars.push_back (position / beatsPerBar + 1);
                    newBeats.push_back (position % beatsPerBar + 1);
                }

                i = groupEnd;
            }

            if (newSeq.empty())
                return;

            seq = std::move (newSeq);
            bars = std::move (newBars);
            beats = std::move (newBeats);
        }
    }

    GeneratedComposition ChordEngine::generate (const EngineSettings& settings)
    {
        GeneratedComposition out;
        out.settings = settings;

        std::mt19937 rng (settings.seed != 0 ? settings.seed : std::random_device{}());

        const WriterProfile writer = resolveWriter (settings.writerId, settings.writerBlend);
        const StyleProfile style = resolveStyle (settings.styleId, settings.styleBlend);

        // Mix-and-match facets. All optional; null means "style/writer default".
        const Archetype* archetype = settings.archetypeId.empty()
            ? nullptr : findArchetype (settings.archetypeId);
        const PlayerPersona* keysPersona = settings.keysPersonaId.empty()
            ? nullptr : findPersona (settings.keysPersonaId);
        const PlayerPersona* bassPersona = settings.bassPersonaId.empty()
            ? nullptr : findPersona (settings.bassPersonaId);
        const PlayerPersona* guitarPersona = settings.guitarPersonaId.empty()
            ? nullptr : findPersona (settings.guitarPersonaId);

        if (keysPersona != nullptr && keysPersona->instrument != "keys")
            keysPersona = nullptr;
        if (bassPersona != nullptr && bassPersona->instrument != "bass")
            bassPersona = nullptr;
        if (guitarPersona != nullptr && guitarPersona->instrument != "guitar")
            guitarPersona = nullptr;

const BassMotion bassMotion = bassPersona != nullptr
            ? bassMotionFromId (bassPersona->motion) : BassMotion::Pocket;
        const VoicingStyle keysStyle = keysPersona != nullptr
            ? keysPersona->voicing : style.defaultVoicing;
        const bool guitarColors = guitarPersona != nullptr
            && guitarPersona->voicing != keysStyle;

        // Persona density becomes a real musical tilt: sparse hands voice with
        // fewer notes, dense hands stack more, neutral keeps the style default.
        double keysDensity = 0.0;

        if (keysPersona != nullptr)
        {
            if (keysPersona->density == "sparse")       keysDensity = -1.0;
            else if (keysPersona->density == "dense")   keysDensity =  1.0;
        }

        const FramedSong framed = frameSong (writer, settings.sections);

        const int complexity = settings.complexity > 0 ? settings.complexity : 2;
        const auto& nodes = nodeSetForScale (settings.scale);
        const auto pool = nodesForComplexityForScale (complexity, settings.scale);

        const ChordNode* current = tonicNode (nodes);
        const ChordNode* pending = nullptr;
        bool pendingStrict = false;

        // Pool and style are fixed for the whole composition, so the lookahead
        // table is built once rather than per section or per chord.
        const std::vector<double> poolLookahead = buildLookahead (pool, style);

        // Rolling window of recently used roots, carried across sections so a
        // new section does not immediately restate the root the last one ended on.
        std::vector<int> recentRoots;

        Voicing previousVoicing;
        bool hasPreviousVoicing = false;

        // Motivic recall: the first Verse donates its opening two-chord hook;
        // later Choruses restate it so sections feel like one song.
        std::vector<std::string> hookRomans;
        bool haveHook = false;

        for (size_t s = 0; s < framed.sections.size(); ++s)
        {
            SectionDef def = framed.sections[s];

            if (settings.barsPerSection > 0)
                def.lengthBars = settings.barsPerSection;

            const int keyPc = positiveMod (settings.keyPc + def.keyShift, 12);

            if (s > 0 && current != nullptr && current->fn == HarmonicFunction::Dominant)
            {
                current = tonicNode (nodes);
                pending = nullptr;
            }

            if (current == nullptr)
                current = tonicNode (nodes);

            // Archetype seed: start the section on the loop's first chord so
            // the familiar shape sounds immediately, then let the walk vary it.
            // (The first two slots are stated verbatim in the fill loop below.)

            const int changeEvery = def.chordsPerBar >= 1.0
                                        ? 1
                                        : std::max (1, (int) std::round (1.0 / def.chordsPerBar));

            std::vector<int> positions;

            if (def.chordsPerBar <= 1.0)
                positions = { 1 };
            else
            {
                const int perBar = std::min (4, (int) std::round (def.chordsPerBar));
                positions = perBar == 2 ? std::vector<int> { 1, 3 }
                                        : std::vector<int> { 1, 2, 3, 4 };
            }

            std::vector<int> bars, beats;
            std::vector<ChordNode> seq;
            size_t slotIndex = 0;

            for (int bar = 1; bar <= def.lengthBars; ++bar)
            {
                const bool newChord = ((bar - 1) % changeEvery == 0);
                const double positionT = def.lengthBars > 1
                    ? (double) (bar - 1) / (double) (def.lengthBars - 1) : 0.5;

                for (size_t p = 0; p < positions.size(); ++p)
                {
                    if (p == 0 && ! newChord)
                    {
                        // Hold the previous chord across the bar.
                    }
else if (archetype != nullptr && slotIndex < 2
                             && slotIndex < archetype->romans.size())
                    {
                        // First two slots state the seed loop verbatim - unless
                        // the seed is excluded, in which case the walk fills it.
                        if (const auto* seed = findNodeIn (nodes, archetype->romans[slotIndex]);
                            seed != nullptr && ! isExcluded (seed->roman, settings.excludePatterns))
                        {
                            current = seed;
                            pendingStrict = isChromatic (*current);
                            pending = pendingAfter (*current, nodes);
                        }
                        else
                        {
                            current = chooseNext (*current, pending, pendingStrict,
                                                   pool, poolLookahead, recentRoots,
                                                   nodes, style, settings.excludePatterns, positionT, rng, true);
                            pendingStrict = isChromatic (*current);
                            pending = pendingAfter (*current, nodes);
                        }
                    }
                    else
                    {
                        current = chooseNext (*current, pending, pendingStrict,
                                               pool, poolLookahead, recentRoots,
                                               nodes, style, settings.excludePatterns, positionT, rng, true);
                        pendingStrict = isChromatic (*current);
                        pending = pendingAfter (*current, nodes);
                    }

                    recentRoots.push_back (current->rootOffset);

                    if (recentRoots.size() > (size_t) kRecentWindow)
                        recentRoots.erase (recentRoots.begin());

                    bars.push_back (bar);
                    beats.push_back (positions[p]);
                    seq.push_back (*current);
                    ++slotIndex;
                }
            }

            const SectionEnding ending = endingFor (def.role, s + 1 == framed.sections.size());

            if (ending == SectionEnding::Cadence)
            {
                applyTurnaround (seq, style, archetype, settings.excludePatterns, nodes);
                enforceCadence (seq, style.preferredCadence, settings.excludePatterns, nodes);
            }

            // Motivic recall: capture the hook from the first Verse, restate
            // it at the top of later Choruses.
            if (def.role == SectionRole::Verse && ! haveHook && seq.size() >= 2)
            {
                hookRomans = { seq[0].roman, seq[1].roman };
                haveHook = true;
            }
            else if (def.role == SectionRole::Chorus && haveHook && seq.size() >= 2)
            {
                for (size_t h = 0; h < 2 && h < hookRomans.size(); ++h)
                    if (const auto* hook = findNodeIn (nodes, hookRomans[h]))
                        seq[h] = *hook;

                // The pasted hook's second chord may carry a strict pending
                // resolution the walk did not plan for; honor it in slot 2.
                if (seq.size() >= 3)
                {
                    const auto& pasted = seq[1];

                    if (pasted.isSecondaryDominant || pasted.roman.rfind ("sub(", 0) == 0)
                        if (const auto* owed = resolveTarget (pasted, nodes))
                            seq[2] = *owed;
                }
            }

            if (ending != SectionEnding::Cadence && seq.size() >= 2)
            {
                if (ending == SectionEnding::HalfCadence)
                {
                    for (const char* r : { "V7", "V", "v7", "v" })
                        if (const auto* n = findNodeIn (nodes, r); n != nullptr && ! isExcluded (n->roman, settings.excludePatterns))
                        {
                            seq.back() = *n;
                            break;
                        }
                }
                else if (const auto* into = dominantInto (seq.front(), nodes, style, settings.excludePatterns, rng))
                {
                    seq.back() = *into;
                }
                else if (const auto* approach = approachInto (seq.front(), nodes, settings.excludePatterns, rng))
                {
                    seq.back() = *approach;
                }
            }

            repairResolutions (seq, nodes, style, settings.excludePatterns, rng);

            // Optional reharmonization. Expansion strategies are supported: the
            // bar/beat grid is redistributed to match (see applyReharm). A role
            // listed in reharmByRole overrides the global choice for its
            // sections, so a song can reharmonize its turnarounds without
            // touching the intro (or the reverse).
            const int sectionStrategy = strategyForRole (settings, def.role);

            if (sectionStrategy > 0)
                applyReharm (seq, bars, beats, def, (ReharmStrategy) sectionStrategy, settings.excludePatterns, settings.scale);

            GeneratedSection section;
            section.def = def;

            for (size_t i = 0; i < seq.size(); ++i)
            {
                const ChordNode& node = seq[i];

                GeneratedChord gc;
                gc.bar = bars[i];
                gc.beat = beats[i];
                gc.roman = node.roman;
                gc.chord = chordForNode (keyPc, node);

                const auto candidates = generateVoicingCandidates (gc.chord, 4);

                // Keys persona sets the home voicing; the guitar persona
                // colors alternate chords so the mix-and-match is audible in a
                // single comp track. The blend weights still override both.
                VoicingStyle homeStyle = keysStyle;

                if (guitarColors && (i % 2 == 1) && guitarPersona != nullptr)
                    homeStyle = guitarPersona->voicing;

                const VoicingStyle targetStyle =
                    pickVoicingStyle (settings.voicingBlend, homeStyle, rng);

                std::vector<Voicing> preferred;

                for (const auto& v : candidates)
                    if (v.style == targetStyle)
                        preferred.push_back (v);

const auto& use = preferred.empty() ? candidates : preferred;
                gc.voicing = pickBestVoicing (use, hasPreviousVoicing ? &previousVoicing : nullptr,
                                              keysDensity);
                previousVoicing = gc.voicing;
                hasPreviousVoicing = true;

                const int bassRootPc = gc.chord.slashBassPc >= 0 ? gc.chord.slashBassPc : gc.chord.rootPc;
                int nextRootPc = bassRootPc;

                if (i + 1 < seq.size())
                {
                    nextRootPc = positiveMod (keyPc + seq[i + 1].rootOffset, 12);

                    if (seq[i + 1].bassOffset >= 0)
                        nextRootPc = positiveMod (keyPc + seq[i + 1].bassOffset, 12);
                }

                gc.bass = generateBassNoteWithMotion (bassRootPc, nextRootPc, i + 1 < seq.size(),
                                                       bassMotion);

                section.chords.push_back (gc);
                out.flat.push_back (gc);
            }

            out.sections.push_back (section);

            current = findNodeIn (nodes, seq.back().roman);

            if (current == nullptr)
                current = tonicNode (nodes);

            pending = nullptr;
            pendingStrict = false;
        }

        return out;
    }

    GeneratedComposition ChordEngine::revoice (const GeneratedComposition& source,
                                               const EngineSettings& settings)
    {
        GeneratedComposition out;
        out.settings = settings;

        std::mt19937 rng (settings.seed != 0 ? settings.seed : std::random_device{}());

        const StyleProfile style = resolveStyle (settings.styleId, settings.styleBlend);

        const PlayerPersona* keysPersona = settings.keysPersonaId.empty()
            ? nullptr : findPersona (settings.keysPersonaId);
        const PlayerPersona* bassPersona = settings.bassPersonaId.empty()
            ? nullptr : findPersona (settings.bassPersonaId);
        const PlayerPersona* guitarPersona = settings.guitarPersonaId.empty()
            ? nullptr : findPersona (settings.guitarPersonaId);

        if (keysPersona != nullptr && keysPersona->instrument != "keys")
            keysPersona = nullptr;
        if (bassPersona != nullptr && bassPersona->instrument != "bass")
            bassPersona = nullptr;
        if (guitarPersona != nullptr && guitarPersona->instrument != "guitar")
            guitarPersona = nullptr;

        const BassMotion bassMotion = bassPersona != nullptr
            ? bassMotionFromId (bassPersona->motion) : BassMotion::Pocket;
        const VoicingStyle keysStyle = keysPersona != nullptr
            ? keysPersona->voicing : style.defaultVoicing;
        const bool guitarColors = guitarPersona != nullptr
            && guitarPersona->voicing != keysStyle;

        double keysDensity = 0.0;

        if (keysPersona != nullptr)
        {
            if (keysPersona->density == "sparse")       keysDensity = -1.0;
            else if (keysPersona->density == "dense")   keysDensity =  1.0;
        }

        // Voice-leading carries across sections, exactly as in generate().
        Voicing previousVoicing;
        bool hasPreviousVoicing = false;

        for (const auto& srcSection : source.sections)
        {
            GeneratedSection section;
            section.def = srcSection.def;

            for (size_t i = 0; i < srcSection.chords.size(); ++i)
            {
                // Keep the chord, roman, bar and beat untouched; only the
                // voicing and bass are re-drawn.
                GeneratedChord gc = srcSection.chords[i];

                const auto candidates = generateVoicingCandidates (gc.chord, 4);

                VoicingStyle homeStyle = keysStyle;

                if (guitarColors && (i % 2 == 1) && guitarPersona != nullptr)
                    homeStyle = guitarPersona->voicing;

                const VoicingStyle targetStyle =
                    pickVoicingStyle (settings.voicingBlend, homeStyle, rng);

                std::vector<Voicing> preferred;

                for (const auto& v : candidates)
                    if (v.style == targetStyle)
                        preferred.push_back (v);

                const auto& use = preferred.empty() ? candidates : preferred;
                gc.voicing = pickBestVoicing (use, hasPreviousVoicing ? &previousVoicing : nullptr,
                                              keysDensity);
                previousVoicing = gc.voicing;
                hasPreviousVoicing = true;

                const int bassRootPc = gc.chord.slashBassPc >= 0 ? gc.chord.slashBassPc
                                                                 : gc.chord.rootPc;
                int nextRootPc = bassRootPc;

                if (i + 1 < srcSection.chords.size())
                {
                    const auto& next = srcSection.chords[i + 1].chord;
                    nextRootPc = next.slashBassPc >= 0 ? next.slashBassPc : next.rootPc;
                }

                gc.bass = generateBassNoteWithMotion (bassRootPc, nextRootPc,
                                                       i + 1 < srcSection.chords.size(), bassMotion);

                section.chords.push_back (gc);
                out.flat.push_back (gc);
            }

            out.sections.push_back (section);
        }

        return out;
    }
}

