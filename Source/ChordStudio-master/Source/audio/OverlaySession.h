#pragma once

#include <JuceHeader.h>

#include "audio/Ducker.h"

#include <cstdint>
#include <map>
#include <vector>

namespace cs::automix
{
    // Bridge between the TypeScript automix adapter
    // (packages/automix/src/adapters/overlay/overlay.ts, schema
    // "chordstudio.overlay-session/v1") and the host.
    //
    // The adapter already resolves every decision to real Overlay FX parameter
    // ids and values, so the host needs no plugin-specific logic: it parses the
    // session, then applies each instance's full APVTS state through the generic
    // AudioProcessor::setStateInformation path. This is the parameter-write path
    // the host was missing.

    // One Overlay FX instance's complete settings.
    struct OverlayInstance
    {
        juce::String plugin;   // catalog display name, e.g. "OverlayChannelStrip"
        juce::String purpose;  // human-readable role, for the audit log
        // Parameter id -> value in the plugin's own (denormalised) units:
        // float params in natural units (dB/Hz/ms), choice params as the index,
        // bool params as 0/1. Matches AudioProcessorValueTreeState's "value".
        std::map<juce::String, double> params;
        // Non-parameter state properties persisted on the APVTS root ValueTree
        // (Overlay Channel Strip "chainOrder", Overlay Reverb "irPath").
        std::map<juce::String, juce::String> state;
    };

    struct OverlayChannel
    {
        juce::String trackId;
        double gainLinear = 1.0;   // host Track::gain, clamped 0..1.5
        double pan01 = 0.5;        // host Track::pan, 0..1, 0.5 = centre
        int outputSubmix = -1;     // -1 = master, else submix index
        std::vector<OverlayInstance> inserts;
        // Sidechain ducking: keyChannel names a drum-machine output channel
        // (the 808 under the kick), keyTrack a host mixer track. -1 = none;
        // when both are set the track key wins (see Ducker.h).
        DuckSettings duck;
    };

    // A drum-machine output channel the session sets. The channel itself still
    // has no inserts -- but it can render into a submix (outputSubmix >= 0),
    // whose inserts the session carries as a normal submix entry. That is how
    // drum-channel EQ/compression is applied rather than reported.
    struct OverlayDrumChannel
    {
        int channel = 0;           // 0..kDrumChannelCount-1
        double gainLinear = 1.0;   // DrumChannel::volume, 0..2
        double pan01 = 0.5;
        int outputSubmix = -1;     // -1 = drum bus, else submix index
    };

    struct OverlaySubmix
    {
        int index = 0;
        juce::String name;
        double gainLinear = 1.0;
        double pan01 = 0.5;
        std::vector<OverlayInstance> inserts;
    };

    struct OverlayFile
    {
        juce::String path;   // bare file name; the host picks the folder
        juce::String kind;   // "impulse-response"
        double sampleRate = 48000.0;
        // Interleaved signed 16-bit little-endian PCM. The host has no way to
        // resolve a path the TypeScript side invented -- it never saw the
        // adapter's working directory -- so the audio travels inside the
        // session and the host writes it out itself.
        std::vector<std::uint8_t> pcm16;
        int numChannels = 0;
    };

    struct OverlaySession
    {
        juce::String schema;
        juce::String planProfile;
        double sampleRate = 48000.0;
        std::vector<OverlayChannel> channels;
        std::vector<OverlaySubmix> submixes;
        std::vector<OverlayInstance> masterInserts;
        std::vector<OverlayFile> files;
        std::vector<OverlayDrumChannel> drumChannels;
        double hostMasterGain = 1.0;
    };

    // Parses the adapter's session JSON. Untrusted input: returns false and fills
    // `error` on a malformed or wrong-schema document, never throws.
    bool parseOverlaySession (const juce::String& json, OverlaySession& out, juce::String& error);

    // Writes every file in the session under `projectRoot`/Automix/IR, and
    // repoints each instance's Overlay Reverb irPath at where its IR landed.
    //
    // This runs before anything is applied, because a reverb with no readable IR
    // passes 100% dry while its mix parameter has already attenuated the signal:
    // the failure is audible, so an unusable IR fails the whole apply rather
    // than degrading quietly. Returns an empty string on success, or why not.
    // Message thread only (it touches the filesystem).
    juce::String materialiseOverlayFiles (OverlaySession& session,
                                          const juce::File& projectRoot,
                                          juce::StringArray& written);

    // The plugin state as an APVTS tree: root <PARAMETERS> carrying any state
    // properties, with one <PARAM id=".." value=".."/> child per parameter.
    juce::XmlElement overlayStateXml (const OverlayInstance& instance);

    // The binary blob a hosted instance's setStateInformation() expects.
    juce::MemoryBlock overlayStateBlob (const OverlayInstance& instance);

    // Applies an instance's state to a hosted processor, then reads the state
    // back and checks every parameter landed. Returns an empty string on
    // success, or a description of the mismatch — which catches the realistic
    // failure of the wrong plugin being resolved for a session entry.
    juce::String applyAndVerifyInstanceState (juce::AudioProcessor& processor,
                                              const OverlayInstance& instance);

    // ------------------------------------------------------------------------
    // Track identity. A session's channels are identified by the opaque
    // `trackId` the adapter received from the host, never by display name:
    // names are user-editable and not unique. The host therefore supplies the
    // binding explicitly before applying, which keeps the mapping auditable and
    // stable across renames (the same reason Ardour identifies routes by a
    // PBD::ID and persists it, rather than matching names).
    struct HostTrackBinding
    {
        juce::String trackId;      // matches OverlayChannel::trackId
        int hostTrackIndex = -1;   // 0..hostTrackCount-1
        juce::String hostName;     // shown in the rack; pushed to the plugin
    };

    // Resolves every session channel to exactly one host track. `resolved` is
    // returned in session channel order so the applier can zip the two.
    // Returns an empty string on success, or why the mapping is unusable:
    // an unbound or duplicated trackId, or an out-of-range host index.
    juce::String bindSessionToHost (const OverlaySession& session,
                                    const std::vector<HostTrackBinding>& bindings,
                                    int hostTrackCount,
                                    std::vector<HostTrackBinding>& resolved);

    // Delivers the track identity to a hosted plugin. This is the portable
    // channel: VST3 ChannelContext (IInfoListener) arrives at the plugin as
    // AudioProcessor::updateTrackProperties, and JUCE forwards it for us on
    // both sides. Message thread only.
    void pushTrackIdentity (juce::AudioProcessor& processor,
                            const HostTrackBinding& binding,
                            juce::uint32 colourARGB = 0);

    // ------------------------------------------------------------------------
    // Apply. Split into a pure plan (validated before anything is touched) and
    // an executor behind a host-ops seam, so the ordering/state/identity logic
    // is testable without real plugins. Nothing in the project is mutated until
    // the plan passes: an unusable session hard-fails up front.

    // One ordered host operation.
    struct OverlayOp
    {
        enum class Kind { LoadTrackInsert, SetTrackGainPan, SetTrackRouting, SetTrackDuck,
                          LoadSubmixInsert, SetSubmixGainPan, LoadMasterInsert, SetMasterGain,
                          SetDrumChannels };

        Kind kind = Kind::LoadTrackInsert;
        int trackIndex = -1;    // track ops: index into plan.trackInserts
        int submix = -1;        // submix ops: index into plan.submixInserts
        int slot = -1;          // insert index within its chain (load ops)
        // Resolved host plugin identifier for load ops, frozen at plan time so
        // execution cannot disagree with validation.
        juce::String pluginId;
        juce::String trackId;   // session channel, for the audit log
    };

    struct OverlayApplyPlan
    {
        std::vector<OverlayOp> ops;
        std::vector<HostTrackBinding> bindings;              // session channel order
        std::vector<std::vector<OverlayInstance>> trackInserts;
        std::vector<std::vector<OverlayInstance>> submixInserts;
        std::vector<OverlayInstance> masterInserts;
        // Channel/submix values frozen at plan time, so execution needs no live
        // session and a plan can be stored and replayed on its own.
        std::vector<double> channelGain;
        std::vector<double> channelPan;
        std::vector<int> channelOutput;
        std::vector<DuckSettings> channelDuck;
        std::vector<OverlayDrumChannel> drumChannels;
        std::vector<double> submixGain;
        std::vector<double> submixPan;
        /** Host submix index for each entry in submixInserts (session order). */
        std::vector<int> submixHostIndex;
        /** Master output gain the session asks for (loudness correction). */
        double hostMasterGain = 1.0;
    };

    // Resolves a session plugin display name to a host plugin identifier.
    // Return an empty string for "not installed".
    using OverlayPluginResolver = std::function<juce::String (const juce::String& pluginName)>;

    // Matches a session plugin name against scanned plugin names for the
    // resolver above. Spaceless ("OverlayReverb" finds "Overlay Reverb"), with
    // an alias for the renamed RetroColor ("Overlay Lo-Fi"). Returns the
    // matched scanned name, or empty. Pure and unit-tested: a mismatch here is
    // a silent "not installed" on real binaries.
    juce::String matchOverlayPluginName (const juce::String& sessionName,
                                         const juce::StringArray& scannedNames);

    // Validates the session against the host and produces the operation list.
    // Returns an empty string on success, or the blocking error (hard fail):
    // an invalid/duplicate/out-of-range binding, an unbound channel, an
    // unresolvable or unknown-category plugin, an out-of-range submix, or a
    // chain longer than the host allows.
    juce::String planOverlayApply (const OverlaySession& session,
                                   const std::vector<HostTrackBinding>& bindings,
                                   int hostTrackCount,
                                   int hostSubmixCount,
                                   int maxInsertsPerChain,
                                   const OverlayPluginResolver& resolvePluginId,
                                   OverlayApplyPlan& plan);

    struct OverlayApplyReport
    {
        juce::StringArray applied;   // one line per successful operation
        juce::StringArray failed;    // one line per failure, with the reason
        juce::StringArray warnings;  // non-fatal, e.g. "not revertible"
        // Host snapshot taken before the first mutation, when the host provides
        // captureState/restoreState. Void means the apply is not revertible.
        juce::var priorState;
        bool ok() const { return failed.isEmpty(); }
        bool revertible() const { return ! priorState.isVoid(); }
    };

    // The host operations the executor performs. Production wires these to
    // AudioEngine; tests wire them to in-memory fakes.
    struct OverlayHostOps
    {
        // Adds an insert (by its resolved host id) and hands back the loaded
        // processor. Return an error string; empty means success.
        //
        // `configure` applies the instance's settings and track identity. The
        // host MUST call it on the loaded processor BEFORE publishing it to the
        // audio thread: setStateInformation on a live plugin races its
        // processBlock (an Overlay Reverb IR load mid-block). A host that cannot
        // (no pre-publish seam) may skip it; the executor then applies state
        // after publish and reports a warning. `processor` may be null when the
        // host cannot expose it.
        using ConfigureInsert = std::function<void (juce::AudioProcessor&)>;
        std::function<juce::String (int trackIndex, const juce::String& pluginId, const OverlayInstance&, const ConfigureInsert&, juce::AudioProcessor*&)> addTrackInsert;
        std::function<juce::String (int submix, const juce::String& pluginId, const OverlayInstance&, const ConfigureInsert&, juce::AudioProcessor*&)> addSubmixInsert;
        std::function<juce::String (const juce::String& pluginId, const OverlayInstance&, const ConfigureInsert&, juce::AudioProcessor*&)> addMasterInsert;
        std::function<void (int trackIndex, double gainLinear, double pan01)> setTrackGainPan;
        std::function<void (int trackIndex, int outputSubmix)> setTrackRouting;
        std::function<void (int submix, double gainLinear, double pan01)> setSubmixGainPan;
        std::function<void (int trackIndex, const DuckSettings&)> setTrackDuck;
        // All drum-machine channel levels in one edit (one drum undo step).
        std::function<void (const std::vector<OverlayDrumChannel>&)> setDrumChannels;
        std::function<void (double gainLinear)> setMasterGain;
        // Removes every insert this host added (reverse order). Optional: a
        // revert without it restores levels/routing but leaves the plugins.
        std::function<juce::String()> removeAddedInserts;

        // Optional snapshot/restore so an apply can be reverted as one unit (the
        // "one transaction" property). When absent, apply still runs but is not
        // revertible, and the report says so.
        std::function<juce::var()> captureState;
        std::function<void (const juce::var&)> restoreState;
    };

    // Runs the plan. Applies each instance's state (verifying it landed), pushes
    // the track identity to every insert on the track, then sets gain/pan/routing.
    // Reports every step; never throws. Reads only the plan, never a live session,
    // so a plan can be stored, inspected and replayed on its own.
    OverlayApplyReport executeOverlayApply (const OverlayApplyPlan& plan,
                                            const OverlayHostOps& ops);

    // Undoes an apply from its captured snapshot. Returns an empty string on
    // success, or why it could not revert.
    juce::String revertOverlayApply (const OverlayApplyReport& report,
                                     const OverlayHostOps& ops);

    // The plugin ids to instantiate, in the exact order executeOverlayApply
    // consumes them (one per load op). The caller instantiates these off the
    // message thread, then hands the instances to the host ops in this order.
    std::vector<juce::String> planLoadOrder (const OverlayApplyPlan& plan);
}
