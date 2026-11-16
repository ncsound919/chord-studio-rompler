#include "audio/OverlaySession.h"

#include "util/SafePath.h"
#include "drums/DrumTypes.h"

#include <cmath>
#include <set>

namespace cs::automix
{
    namespace
    {
        constexpr const char* kExpectedSchema = "chordstudio.overlay-session/v1";
        constexpr const char* kParamsTag = "PARAMETERS";

        double readNumber (const juce::var& v, double fallback)
        {
            if (v.isBool())
                return (bool) v ? 1.0 : 0.0;

            if (v.isDouble() || v.isInt() || v.isInt64())
            {
                const double d = (double) v;
                return std::isfinite (d) ? d : fallback;
            }

            return fallback;
        }

        bool readInstance (const juce::var& v, OverlayInstance& out)
        {
            auto* o = v.getDynamicObject();

            if (o == nullptr)
                return false;

            out.plugin = o->getProperty ("plugin").toString();
            out.purpose = o->getProperty ("purpose").toString();

            if (out.plugin.isEmpty())
                return false;

            if (auto* params = o->getProperty ("params").getDynamicObject())
                for (const auto& prop : params->getProperties())
                {
                    // Only numeric/bool parameters belong in the state tree;
                    // strings are state properties, never parameters.
                    const auto& value = prop.value;

                    if (value.isBool() || value.isDouble() || value.isInt() || value.isInt64())
                        out.params[prop.name.toString()] = readNumber (value, 0.0);
                }

            if (auto* state = o->getProperty ("state").getDynamicObject())
                for (const auto& prop : state->getProperties())
                    out.state[prop.name.toString()] = prop.value.toString();

            return true;
        }

        bool readInstanceArray (const juce::var& v, std::vector<OverlayInstance>& out)
        {
            if (v.isVoid())
                return true;

            if (! v.isArray())
                return false;

            for (const auto& item : *v.getArray())
            {
                OverlayInstance inst;

                if (! readInstance (item, inst))
                    return false;

                out.push_back (std::move (inst));
            }

            return true;
        }
    }

    bool parseOverlaySession (const juce::String& json, OverlaySession& out, juce::String& error)
    {
        const auto parsed = juce::JSON::parse (json);
        auto* root = parsed.getDynamicObject();

        if (root == nullptr)
        {
            error = "session is not a JSON object";
            return false;
        }

        const auto schema = root->getProperty ("schema").toString();

        if (schema != kExpectedSchema)
        {
            error = "unexpected schema \"" + schema + "\" (want " + kExpectedSchema + ")";
            return false;
        }

        out = OverlaySession {};
        out.schema = schema;
        out.planProfile = root->getProperty ("planProfile").toString();
        out.sampleRate = readNumber (root->getProperty ("sampleRate"), 48000.0);
        out.hostMasterGain = readNumber (root->getProperty ("hostMasterGain"), 1.0);

        if (out.sampleRate <= 0.0)
        {
            error = "session sampleRate must be positive";
            return false;
        }

        const auto channels = root->getProperty ("channels");

        if (! channels.isArray())
        {
            error = "session has no channels array";
            return false;
        }

        for (const auto& item : *channels.getArray())
        {
            auto* o = item.getDynamicObject();

            if (o == nullptr)
            {
                error = "channel entry is not an object";
                return false;
            }

            OverlayChannel ch;
            ch.trackId = o->getProperty ("trackId").toString();
            ch.gainLinear = readNumber (o->getProperty ("gainLinear"), 1.0);
            ch.pan01 = readNumber (o->getProperty ("pan01"), 0.5);
            ch.outputSubmix = (int) readNumber (o->getProperty ("outputSubmix"), -1.0);

            if (ch.trackId.isEmpty())
            {
                error = "channel entry missing trackId";
                return false;
            }

            if (! readInstanceArray (o->getProperty ("inserts"), ch.inserts))
            {
                error = "channel \"" + ch.trackId + "\" has malformed inserts";
                return false;
            }

            if (const auto duck = o->getProperty ("duck"); ! duck.isVoid())
            {
                auto* d = duck.getDynamicObject();
                const double drumKey = d != nullptr ? readNumber (d->getProperty ("keyDrumChannel"), -1.0) : -1.0;
                const double trackKey = d != nullptr ? readNumber (d->getProperty ("keyTrack"), -1.0) : -1.0;
                const bool hasDrum = drumKey >= 0.0;
                const bool hasTrack = trackKey >= 0.0;

                // A track key is a host track index, whose range only the plan
                // knows (hostTrackCount); the integer check happens here so a
                // fractional key never reaches it.
                if (d == nullptr || (! hasDrum && ! hasTrack)
                    || (hasDrum && (! (drumKey < (double) kDrumChannelCount) || drumKey != std::floor (drumKey)))
                    || (hasTrack && trackKey != std::floor (trackKey))
                    || (hasDrum && hasTrack))
                {
                    error = "channel \"" + ch.trackId + "\" has a duck with no valid key "
                            "(keyDrumChannel 0.." + juce::String (kDrumChannelCount - 1)
                            + " or one keyTrack host index, never both)";
                    return false;
                }

                ch.duck.keyChannel = hasDrum ? (int) drumKey : -1;
                // Bound before narrowing: absurd values (1e300) are undefined
                // behaviour as int, and the plan rejects anything past the
                // host's track count anyway.
                ch.duck.keyTrack = hasTrack ? (int) juce::jmin (trackKey, 1e9) : -1;
                ch.duck.depthDb = (float) juce::jlimit (0.0, 24.0, readNumber (d->getProperty ("depthDb"), 0.0));
                ch.duck.thresholdDb = (float) juce::jlimit (-90.0, 0.0, readNumber (d->getProperty ("thresholdDb"), -30.0));
                ch.duck.attackMs = (float) juce::jlimit (0.1, 200.0, readNumber (d->getProperty ("attackMs"), 5.0));
                ch.duck.releaseMs = (float) juce::jlimit (5.0, 2000.0, readNumber (d->getProperty ("releaseMs"), 100.0));
            }

            out.channels.push_back (std::move (ch));
        }

        const auto submixes = root->getProperty ("submixes");

        if (! submixes.isVoid())
        {
            if (! submixes.isArray())
            {
                error = "submixes is not an array";
                return false;
            }

            for (const auto& item : *submixes.getArray())
            {
                auto* o = item.getDynamicObject();

                if (o == nullptr)
                {
                    error = "submix entry is not an object";
                    return false;
                }

                OverlaySubmix sm;
                sm.index = (int) readNumber (o->getProperty ("index"), 0.0);
                sm.name = o->getProperty ("name").toString();
                sm.gainLinear = readNumber (o->getProperty ("gainLinear"), 1.0);
                sm.pan01 = readNumber (o->getProperty ("pan01"), 0.5);

                if (sm.index < 0)
                {
                    error = "submix \"" + sm.name + "\" has a negative index";
                    return false;
                }

                if (! readInstanceArray (o->getProperty ("inserts"), sm.inserts))
                {
                    error = "submix \"" + sm.name + "\" has malformed inserts";
                    return false;
                }

                out.submixes.push_back (std::move (sm));
            }
        }

        if (const auto master = root->getProperty ("master"); ! master.isVoid())
        {
            if (auto* o = master.getDynamicObject())
            {
                if (! readInstanceArray (o->getProperty ("inserts"), out.masterInserts))
                {
                    error = "master has malformed inserts";
                    return false;
                }

                // The adapter writes it here (overlay.ts: master.hostMasterGain);
                // a root-level value from older documents is the fallback.
                if (o->hasProperty ("hostMasterGain"))
                    out.hostMasterGain = readNumber (o->getProperty ("hostMasterGain"), out.hostMasterGain);
            }
            else
            {
                error = "master is not an object";
                return false;
            }
        }

        if (const auto drums = root->getProperty ("drumChannels"); ! drums.isVoid())
        {
            if (! drums.isArray())
            {
                error = "drumChannels is not an array";
                return false;
            }

            std::set<int> seen;

            for (const auto& item : *drums.getArray())
            {
                auto* o = item.getDynamicObject();
                const double c = o != nullptr ? readNumber (o->getProperty ("channel"), -1.0) : -1.0;

                if (o == nullptr || ! (c >= 0.0 && c < (double) kDrumChannelCount) || c != std::floor (c))
                {
                    error = "drumChannels entry has no valid channel (0.." + juce::String (kDrumChannelCount - 1) + ")";
                    return false;
                }

                if (! seen.insert ((int) c).second)
                {
                    error = "drum channel " + juce::String ((int) c) + " appears twice";
                    return false;
                }

                OverlayDrumChannel dc;
                dc.channel = (int) c;
                dc.gainLinear = juce::jlimit (0.0, 2.0, readNumber (o->getProperty ("gainLinear"), 1.0));
                dc.pan01 = juce::jlimit (0.0, 1.0, readNumber (o->getProperty ("pan01"), 0.5));

                // The submix range needs the host count, so only the integer
                // check happens here; planOverlayApply rejects out-of-range.
                const double route = readNumber (o->getProperty ("outputSubmix"), -1.0);

                if (route < -1.0 || route != std::floor (route))
                {
                    error = "drum channel " + juce::String ((int) c) + " has no valid outputSubmix";
                    return false;
                }

                dc.outputSubmix = (int) juce::jmin (route, 1e9);
                out.drumChannels.push_back (dc);
            }
        }

        if (const auto files = root->getProperty ("files"); ! files.isVoid())
        {
            if (! files.isArray())
            {
                error = "files is not an array";
                return false;
            }

            for (const auto& item : *files.getArray())
            {
                auto* o = item.getDynamicObject();

                if (o == nullptr)
                    continue;

                OverlayFile f;
                f.path = o->getProperty ("path").toString();
                f.kind = o->getProperty ("kind").toString();

                if (f.path.isEmpty())
                    continue;

                if (f.kind != "impulse-response")
                {
                    error = "file \"" + f.path + "\" has unsupported kind \"" + f.kind + "\"";
                    return false;
                }

                f.sampleRate = readNumber (o->getProperty ("sampleRate"), 0.0);
                f.numChannels = (int) readNumber (o->getProperty ("channels"), 0.0);

                // Overlay Reverb takes a mono or stereo IR, and a WAV header
                // stores the rate as a 32-bit integer: bound both here rather
                // than hand the writer a value it silently truncates.
                if (! (f.sampleRate >= 8000.0 && f.sampleRate <= 384000.0)
                    || f.numChannels < 1 || f.numChannels > 2)
                {
                    error = "file \"" + f.path + "\" needs a sampleRate of 8-384 kHz and 1 or 2 channels";
                    return false;
                }

                const auto payload = o->getProperty ("pcm16").toString();

                if (payload.isEmpty())
                {
                    error = "file \"" + f.path + "\" has no audio payload; the host cannot "
                            "resolve a path it did not create";
                    return false;
                }

                // convertFromBase64 reports failure and leaves partial output
                // behind, so decode into a scratch block and only keep it whole.
                juce::MemoryOutputStream decoded;

                if (! juce::Base64::convertFromBase64 (decoded, payload))
                {
                    error = "file \"" + f.path + "\" has a malformed base64 audio payload";
                    return false;
                }

                f.pcm16.assign (static_cast<const std::uint8_t*> (decoded.getData()),
                                static_cast<const std::uint8_t*> (decoded.getData()) + decoded.getDataSize());

                if (f.pcm16.empty() || f.pcm16.size() % (2 * (size_t) f.numChannels) != 0)
                {
                    error = "file \"" + f.path + "\" is not a whole number of "
                            + juce::String (f.numChannels) + "-channel 16-bit frames";
                    return false;
                }

                out.files.push_back (std::move (f));
            }
        }

        return true;
    }

    namespace
    {
        // Walks every instance in the session, so a rewrite reaches a track
        // insert, a submix insert and a master insert alike.
        template <typename Fn>
        void forEachInstance (OverlaySession& session, Fn&& fn)
        {
            const auto visitChain = [&fn] (std::vector<OverlayInstance>& chain)
            {
                for (auto& inst : chain)
                    fn (inst);
            };

            for (auto& ch : session.channels)
                visitChain (ch.inserts);

            for (auto& sm : session.submixes)
                visitChain (sm.inserts);

            visitChain (session.masterInserts);
        }

        // A 16-bit WAV, written atomically: the plugin is about to read this
        // path, so a half-written file must never be visible at it. Returns the
        // path, or empty with `error` set.
        juce::String writeIrFile (const OverlayFile& f, const juce::File& target, juce::String& error)
        {
            juce::WavAudioFormat wav;
            const auto frames = (int) (f.pcm16.size() / (2 * (size_t) f.numChannels));

            if (frames < 1)
            {
                error = "IR \"" + f.path + "\" has no audio";
                return {};
            }

            const auto toFloat = [] (juce::int16 s) { return (float) s / 32768.0f; };

            const auto writeTo = [&] (const juce::File& file) -> juce::String
            {
                std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

                if (stream == nullptr)
                    return file.getFullPathName();

                auto options = juce::AudioFormatWriterOptions {}
                                   .withSampleRate (f.sampleRate)
                                   .withNumChannels (f.numChannels)
                                   .withBitsPerSample (16);

                auto writer = wav.createWriterFor (stream, options);

                if (writer == nullptr)
                    return file.getFullPathName();

                juce::AudioBuffer<float> buffer (f.numChannels, frames);

                for (int c = 0; c < f.numChannels; ++c)
                    for (int n = 0; n < frames; ++n)
                        buffer.setSample (c, n, toFloat ((juce::int16) (((const juce::uint16*) f.pcm16.data())[(size_t) n * (size_t) f.numChannels + (size_t) c])));

                writer->writeFromAudioSampleBuffer (buffer, 0, frames);
                // Destroy before the temp file is moved into place: the writer
                // patches the RIFF and data chunk sizes as it closes.
                writer.reset();
                return {};
            };

            // A temp file in the same directory, so the swap is a rename and
            // cannot leave a half-written IR where the plugin is about to read.
            juce::TemporaryFile temp (target);
            juce::File tempFile (temp.getFile());

            if (const auto failed = writeTo (tempFile); failed.isNotEmpty())
            {
                error = "could not write " + failed;
                return {};
            }

            if (! temp.overwriteTargetFileWithTemporary())
            {
                error = "could not write " + target.getFullPathName();
                return {};
            }

            // Read the file back with the same reader the plugin uses. Size on
            // disk cannot be predicted (the WAV writer adds its own metadata
            // chunks), but frames, channels and rate can: a mismatch means the
            // file at this name is not the audio this session asked for, and
            // the plugin would convolve with the wrong tail. This is the check
            // Ableton's OriginalFileSize/OriginalCrc exist to make possible.
            {
                juce::AudioFormatManager formats;
                formats.registerBasicFormats();
                std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (target));

                if (reader == nullptr)
                {
                    error = "the IR written to " + target.getFullPathName() + " is not readable audio";
                    return {};
                }

                const auto wanted = (juce::int64) (f.pcm16.size() / (2 * (size_t) f.numChannels));

                if (reader->lengthInSamples != wanted
                    || (int) reader->numChannels != f.numChannels
                    || reader->sampleRate != f.sampleRate)
                {
                    error = "the IR written to " + target.getFullPathName() + " reads back as "
                            + juce::String (reader->lengthInSamples) + " frames / "
                            + juce::String (reader->numChannels) + "ch / "
                            + juce::String (reader->sampleRate, 0) + " Hz, the session sent "
                            + juce::String (wanted) + " / " + juce::String (f.numChannels) + " / "
                            + juce::String (f.sampleRate, 0);
                    return {};
                }
            }

            return target.getFullPathName();
        }
    }

    juce::String materialiseOverlayFiles (OverlaySession& session,
                                          const juce::File& projectRoot,
                                          juce::StringArray& written)
    {
        written.clear();

        // Checked before anything is written: an irPath that is neither an
        // absolute path (a file the caller manages) nor one of the session's own
        // files is a relative name the plugin cannot open, and the reverb would
        // pass dry with its mix already applied.
        {
            juce::String dangling;

            forEachInstance (session, [&session, &dangling] (OverlayInstance& inst)
            {
                const auto found = inst.state.find ("irPath");

                if (! dangling.isEmpty() || found == inst.state.end() || found->second.isEmpty()
                    || juce::File::isAbsolutePath (found->second))
                    return;

                for (const auto& f : session.files)
                    if (f.path == found->second)
                        return;

                dangling = found->second;
            });

            if (dangling.isNotEmpty())
                return "the session asks for IR \"" + dangling + "\" but does not carry it";
        }

        if (session.files.empty())
            return {};

        // Mirrors ProjectIoController::projectDataDir's intent: the IRs live
        // beside the project so they travel with it, rather than in an
        // app-data folder a reinstall can delete.
        const auto irDir = projectRoot.getChildFile ("Automix").getChildFile ("IR");

        if (irDir.createDirectory().failed())
            return "could not create " + irDir.getFullPathName();

        // Session-relative name -> absolute path on disk.
        std::map<juce::String, juce::String> resolved;

        for (const auto& f : session.files)
        {
            // The name comes from an untrusted document, so it has to be a plain
            // relative path with no directory part at all: "ir/plate.wav" and
            // "../../plate.wav" are both rejected rather than sanitised, because
            // the only name this should ever be is one the adapter chose.
            if (! cs::isSafeRelativePath (f.path) || f.path.contains ("/") || f.path.contains ("\\"))
                return "IR \"" + f.path + "\" is not a plain file name";

            const auto name = f.path;

            juce::String error;
            const auto path = writeIrFile (f, irDir.getChildFile (name), error);

            if (path.isEmpty())
                return error;

            resolved[f.path] = path;
            written.add (juce::File (path).getFileName());
        }

        // Every instance that asked for an IR now points at the copy that
        // exists. An unrecognised path is left alone: a caller may legitimately
        // send an absolute path to a file it manages itself.
        forEachInstance (session, [&resolved] (OverlayInstance& inst)
        {
            const auto found = inst.state.find ("irPath");

            if (found == inst.state.end() || found->second.isEmpty())
                return;

            const auto it = resolved.find (found->second);

            if (it != resolved.end())
                found->second = it->second;
        });

        return {};
    }

    juce::XmlElement overlayStateXml (const OverlayInstance& instance)
    {
        juce::XmlElement root (kParamsTag);

        for (const auto& [key, value] : instance.state)
            root.setAttribute (key, value);

        for (const auto& [id, value] : instance.params)
        {
            auto* param = root.createNewChildElement ("PARAM");
            param->setAttribute ("id", id);
            param->setAttribute ("value", value);
        }

        return root;
    }

    juce::MemoryBlock overlayStateBlob (const OverlayInstance& instance)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (overlayStateXml (instance), block);
        return block;
    }

    namespace
    {
        // A hosted VST3 does not expose the plugin's own state tree: JUCE's
        // wrapper returns <VST3PluginState><IComponent>base64(state)</...>
        // and silently ignores a bare PARAMETERS blob. It also exposes its
        // parameters as plain AudioProcessorParameter objects, not
        // RangedAudioParameter, so the plugin's state tree is the only
        // id -> unit-value source that works for both hosting routes.
        std::unique_ptr<juce::XmlElement> overlayPluginState (juce::XmlElement& outer)
        {
            if (! outer.hasTagName ("VST3PluginState"))
                return std::make_unique<juce::XmlElement> (outer);

            auto* component = outer.getChildByName ("IComponent");

            if (component == nullptr)
                return {};

            juce::MemoryBlock inner;

            if (! inner.fromBase64Encoding (component->getAllSubText()))
                return {};

            return juce::AudioProcessor::getXmlFromBinary (inner.getData(), (int) inner.getSize());
        }

        void overlayWriteComponentState (juce::XmlElement& outer, const juce::XmlElement& pluginState)
        {
            auto* component = outer.getChildByName ("IComponent");

            if (component == nullptr)
                return;

            juce::MemoryBlock inner;
            juce::AudioProcessor::copyXmlToBinary (pluginState, inner);
            component->deleteAllChildElements();
            component->addTextElement (inner.toBase64Encoding());
        }

        juce::XmlElement* overlayParamChild (juce::XmlElement& state, const juce::String& id)
        {
            for (auto* child : state.getChildIterator())
                if (child->hasTagName ("PARAM") && child->getStringAttribute ("id") == id)
                    return child;

            return nullptr;
        }
    }

    juce::String applyAndVerifyInstanceState (juce::AudioProcessor& processor,
                                              const OverlayInstance& instance)
    {
        juce::MemoryBlock currentBlob;

        try
        {
            processor.getStateInformation (currentBlob);
        }
        catch (...)
        {
            return instance.plugin + ": the plugin threw while serialising its state";
        }

        auto outer = juce::AudioProcessor::getXmlFromBinary (currentBlob.getData(),
                                                             (int) currentBlob.getSize());

        if (outer == nullptr)
            return instance.plugin + ": the plugin did not expose a readable state";

        const bool wrapped = outer->hasTagName ("VST3PluginState");
        auto current = overlayPluginState (*outer);

        if (current == nullptr || ! current->hasTagName ("PARAMETERS"))
            return instance.plugin + ": state is not a readable PARAMETERS tree";

        juce::StringArray unknown;
        int unknownCount = 0;

        for (const auto& [id, wanted] : instance.params)
        {
            juce::ignoreUnused (wanted);

            if (overlayParamChild (*current, id) == nullptr)
            {
                if (unknownCount < 4)
                    unknown.add ("\"" + id + "\"");

                ++unknownCount;
            }
        }

        if (unknownCount > 0)
        {
            if (unknownCount > 4)
                unknown.add ("and " + juce::String (unknownCount - 4) + " more");

            return instance.plugin + ": " + juce::String (unknownCount)
                   + " parameter(s) the plugin does not have (wrong plugin?): "
                   + unknown.joinIntoString (", ");
        }

        // Merge into the state the plugin returned rather than replacing it:
        // every parameter the session does not name, and every plugin setting
        // that is not a parameter, survives the apply. This is also the only
        // shape a VST3 wrapper accepts.
        for (const auto& [id, wanted] : instance.params)
            if (auto* child = overlayParamChild (*current, id))
                child->setAttribute ("value", wanted);

        for (const auto& [key, wanted] : instance.state)
            current->setAttribute (key, wanted);

        juce::MemoryBlock blob;

        if (wrapped)
        {
            overlayWriteComponentState (*outer, *current);
            juce::AudioProcessor::copyXmlToBinary (*outer, blob);
        }
        else
        {
            juce::AudioProcessor::copyXmlToBinary (*current, blob);
        }

        processor.setStateInformation (blob.getData(), (int) blob.getSize());

        // Read the plugin's own state back. For a VST3 this has to be unwrapped
        // again: the wrapper root itself carries no plugin attributes.
        juce::MemoryBlock readBack;

        try
        {
            processor.getStateInformation (readBack);
        }
        catch (...)
        {
            return instance.plugin + ": the plugin threw while serialising its state";
        }

        auto readOuter = juce::AudioProcessor::getXmlFromBinary (readBack.getData(),
                                                                 (int) readBack.getSize());
        auto readState = readOuter != nullptr ? overlayPluginState (*readOuter) : nullptr;

        if (readState == nullptr)
            return instance.plugin + ": state properties were dropped (nothing came back to verify)";

        juce::StringArray lost;

        for (const auto& [key, wanted] : instance.state)
        {
            const auto actual = readState->getStringAttribute (key);

            if (actual != wanted && lost.size() < 4)
                lost.add ("\"" + key + "\" wanted \"" + wanted + "\" got \"" + actual + "\"");
        }

        if (! lost.isEmpty())
            return instance.plugin + ": state did not stick: " + lost.joinIntoString ("; ");

        // Verify the values in the plugin's own state: this works for both a
        // direct APVTS processor and a hosted VST3, whose wrapper parameters
        // do not expose a NormalisableRange to convert.
        juce::StringArray problems;

        for (const auto& [id, wanted] : instance.params)
        {
            const auto* child = overlayParamChild (*readState, id);
            const bool found = child != nullptr;
            const auto actual = found ? child->getDoubleAttribute ("value") : 0.0;

            if (! found || std::abs (actual - wanted) > 1.5e-3)
                if (problems.size() < 4)
                    problems.add ("\"" + id + "\" wanted " + juce::String (wanted, 4)
                                  + " got " + (found ? juce::String (actual, 4) : juce::String ("missing")));
        }

        if (problems.isEmpty())
            return {};

        return instance.plugin + ": " + problems.joinIntoString ("; ");
    }

    juce::String matchOverlayPluginName (const juce::String& sessionName,
                                           const juce::StringArray& scannedNames)
    {
        const auto spaceless = [] (juce::String s)
        {
            return s.removeCharacters (" ").toLowerCase();
        };
        const auto want = spaceless (sessionName);

        if (want.isEmpty())
            return {};

        for (const auto& scanned : scannedNames)
        {
            const auto have = spaceless (scanned);

            if (have == want || have.startsWith (want))
                return scanned;

            if (want == "overlayretrocolor" && (have == "overlaylo-fi" || have == "overlaylofi"))
                return scanned;
        }

        return {};
    }

    juce::String bindSessionToHost (const OverlaySession& session,
                                    const std::vector<HostTrackBinding>& bindings,
                                    int hostTrackCount,
                                    std::vector<HostTrackBinding>& resolved)
    {
        resolved.clear();

        if (hostTrackCount <= 0)
            return "host track count must be positive";

        std::map<juce::String, const HostTrackBinding*> byId;

        for (const auto& b : bindings)
        {
            if (b.trackId.isEmpty())
                return "binding with empty trackId";

            if (byId.find (b.trackId) != byId.end())
                return "duplicate binding for \"" + b.trackId + "\"";

            if (b.hostTrackIndex < 0 || b.hostTrackIndex >= hostTrackCount)
                return "binding \"" + b.trackId + "\" host index "
                       + juce::String (b.hostTrackIndex) + " out of range 0.."
                       + juce::String (hostTrackCount - 1);

            byId[b.trackId] = &b;
        }

        std::set<int> usedHostTracks;

        for (const auto& ch : session.channels)
        {
            const auto found = byId.find (ch.trackId);

            if (found == byId.end())
                return "session channel \"" + ch.trackId + "\" is not bound to a host track";

            if (! usedHostTracks.insert (found->second->hostTrackIndex).second)
                return "host track " + juce::String (found->second->hostTrackIndex)
                       + " is bound to more than one channel";

            resolved.push_back (*found->second);
        }

        return {};
    }

    void pushTrackIdentity (juce::AudioProcessor& processor,
                            const HostTrackBinding& binding,
                            juce::uint32 colourARGB)
    {
        juce::AudioProcessor::TrackProperties props;

        if (binding.hostName.isNotEmpty())
            props.name = binding.hostName;

        if (colourARGB != 0)
            props.colourARGB = colourARGB;

        processor.updateTrackProperties (props);
    }

    juce::String planOverlayApply (const OverlaySession& session,
                                   const std::vector<HostTrackBinding>& bindings,
                                   int hostTrackCount,
                                   int hostSubmixCount,
                                   int maxInsertsPerChain,
                                   const OverlayPluginResolver& resolvePluginId,
                                   OverlayApplyPlan& plan)
    {
        plan = OverlayApplyPlan {};

        if (resolvePluginId == nullptr)
            return "no plugin resolver supplied";

        if (maxInsertsPerChain <= 0)
            return "maxInsertsPerChain must be positive";

        std::vector<HostTrackBinding> resolved;

        if (const auto err = bindSessionToHost (session, bindings, hostTrackCount, resolved);
            err.isNotEmpty())
            return err;

        plan.bindings = resolved;

        const auto checkChain = [&] (const std::vector<OverlayInstance>& chain,
                                     const juce::String& where) -> juce::String
        {
            if ((int) chain.size() > maxInsertsPerChain)
                return where + " has " + juce::String ((int) chain.size())
                       + " inserts, the host allows " + juce::String (maxInsertsPerChain);

            for (const auto& inst : chain)
                if (resolvePluginId (inst.plugin).isEmpty())
                    return where + ": plugin \"" + inst.plugin + "\" is not installed";

            return {};
        };

        // Channels: every insert must resolve, and the routing must exist.
        for (size_t i = 0; i < session.channels.size(); ++i)
        {
            const auto& ch = session.channels[i];
            const auto where = "track \"" + ch.trackId + "\"";

            if (const auto err = checkChain (ch.inserts, where); err.isNotEmpty())
                return err;

            if (ch.outputSubmix != -1 && (ch.outputSubmix < 0 || ch.outputSubmix >= hostSubmixCount))
                return where + ": output submix " + juce::String (ch.outputSubmix)
                       + " out of range, the host has " + juce::String (hostSubmixCount);

            if (ch.duck.keyTrack >= hostTrackCount)
                return where + ": duck keyTrack " + juce::String (ch.duck.keyTrack)
                       + " out of range, the host has " + juce::String (hostTrackCount) + " tracks";

            plan.trackInserts.push_back (ch.inserts);
            plan.channelGain.push_back (ch.gainLinear);
            plan.channelPan.push_back (ch.pan01);
            plan.channelOutput.push_back (ch.outputSubmix);
            plan.channelDuck.push_back (ch.duck);
        }

        // Submixes.
        for (const auto& sm : session.submixes)
        {
            const auto where = "submix \"" + sm.name + "\"";

            if (sm.index < 0 || sm.index >= hostSubmixCount)
                return where + ": index " + juce::String (sm.index)
                       + " out of range, the host has " + juce::String (hostSubmixCount);

            if (const auto err = checkChain (sm.inserts, where); err.isNotEmpty())
                return err;

            plan.submixInserts.push_back (sm.inserts);
            plan.submixGain.push_back (sm.gainLinear);
            plan.submixPan.push_back (sm.pan01);
            plan.submixHostIndex.push_back (sm.index);
        }

        if (const auto err = checkChain (session.masterInserts, "master"); err.isNotEmpty())
            return err;

        plan.masterInserts = session.masterInserts;
        plan.hostMasterGain = juce::jlimit (0.0, 2.0, session.hostMasterGain);

        // Order: per channel, load its inserts, then gain/pan, then routing;
        // then each submix; then the master. This mirrors signal order so a
        // partially applied session is still coherent. Each load op freezes the
        // resolved plugin id, so execution cannot disagree with validation.
        const auto makeOp = [] (OverlayOp::Kind kind, int index, int slot,
                                juce::String pluginId, juce::String trackId)
        {
            OverlayOp o;
            o.kind = kind;
            o.slot = slot;
            o.pluginId = std::move (pluginId);
            o.trackId = std::move (trackId);

            if (kind == OverlayOp::Kind::LoadTrackInsert
                || kind == OverlayOp::Kind::SetTrackGainPan
                || kind == OverlayOp::Kind::SetTrackRouting
                || kind == OverlayOp::Kind::SetTrackDuck)
                o.trackIndex = index;

            else if (kind == OverlayOp::Kind::LoadSubmixInsert
                     || kind == OverlayOp::Kind::SetSubmixGainPan)
                o.submix = index;

            return o;
        };

        for (size_t i = 0; i < session.channels.size(); ++i)
        {
            const auto& ch = session.channels[i];

            for (int slot = 0; slot < (int) ch.inserts.size(); ++slot)
                plan.ops.push_back (makeOp (OverlayOp::Kind::LoadTrackInsert, (int) i, slot,
                                            resolvePluginId (ch.inserts[(size_t) slot].plugin), ch.trackId));

            plan.ops.push_back (makeOp (OverlayOp::Kind::SetTrackGainPan, (int) i, -1, {}, ch.trackId));
            plan.ops.push_back (makeOp (OverlayOp::Kind::SetTrackRouting, (int) i, -1, {}, ch.trackId));

            if (ch.duck.active())
                plan.ops.push_back (makeOp (OverlayOp::Kind::SetTrackDuck, (int) i, -1, {}, ch.trackId));
        }

        // Drum-machine channels: levels, pan and submix routing. A routed
        // channel's processing arrives as a normal submix entry elsewhere in
        // the session; the route just selects which submix it renders into.
        for (const auto& dc : session.drumChannels)
        {
            if (dc.outputSubmix != -1 && (dc.outputSubmix < 0 || dc.outputSubmix >= hostSubmixCount))
                return "drum channel " + juce::String (dc.channel) + ": output submix "
                       + juce::String (dc.outputSubmix) + " out of range, the host has "
                       + juce::String (hostSubmixCount);
        }

        plan.drumChannels = session.drumChannels;

        if (! session.drumChannels.empty())
            plan.ops.push_back (makeOp (OverlayOp::Kind::SetDrumChannels, -1, -1, {}, "drum machine"));

        for (size_t i = 0; i < session.submixes.size(); ++i)
        {
            const auto& sm = session.submixes[i];

            for (int slot = 0; slot < (int) sm.inserts.size(); ++slot)
                plan.ops.push_back (makeOp (OverlayOp::Kind::LoadSubmixInsert, (int) i, slot,
                                            resolvePluginId (sm.inserts[(size_t) slot].plugin), sm.name));

            plan.ops.push_back (makeOp (OverlayOp::Kind::SetSubmixGainPan, (int) i, -1, {}, sm.name));
        }

        for (int slot = 0; slot < (int) session.masterInserts.size(); ++slot)
            plan.ops.push_back (makeOp (OverlayOp::Kind::LoadMasterInsert, -1, slot,
                                        resolvePluginId (session.masterInserts[(size_t) slot].plugin), "master"));

        // The loudness loop corrects the level here; always set, so a revert
        // restores the user's master level too.
        plan.ops.push_back (makeOp (OverlayOp::Kind::SetMasterGain, -1, -1, {}, "master"));

        return {};
    }

    OverlayApplyReport executeOverlayApply (const OverlayApplyPlan& plan,
                                            const OverlayHostOps& ops)
    {
        OverlayApplyReport report;

        // Snapshot before the first mutation so the whole apply is one unit.
        if (ops.captureState != nullptr)
            report.priorState = ops.captureState();
        else
            report.warnings.add ("host does not support state capture; apply will not be revertible");

        const auto trackOpOk = [&] (int i)
        {
            return i >= 0 && i < (int) plan.trackInserts.size()
                   && i < (int) plan.bindings.size();
        };

        const auto recordState = [&] (juce::AudioProcessor* processor,
                                      const OverlayInstance& inst,
                                      const juce::String& where)
        {
            if (processor == nullptr)
            {
                report.failed.add (where + ": host did not expose the processor for state application");
                return;
            }

            if (const auto err = applyAndVerifyInstanceState (*processor, inst); err.isNotEmpty())
                report.failed.add (where + ": " + err);
            else
                report.applied.add (where + ": " + inst.plugin + " state applied");
        };

        // Per-insert pre-publish configuration. The host calls `configure` on the
        // loaded processor before the audio thread can see it; `finish` records
        // the outcome, falling back to a post-publish apply (with a warning) for
        // hosts that never called it.
        struct Pending
        {
            bool called = false;
            juce::String stateError;
        };

        const auto makeConfigure = [] (Pending& pending, const OverlayInstance& inst,
                                       const HostTrackBinding* binding)
        {
            return OverlayHostOps::ConfigureInsert ([&pending, &inst, binding] (juce::AudioProcessor& p)
            {
                pending.called = true;

                if (binding != nullptr)
                    pushTrackIdentity (p, *binding);

                pending.stateError = applyAndVerifyInstanceState (p, inst);
            });
        };

        const auto finish = [&] (const Pending& pending, juce::AudioProcessor* processor,
                                 const OverlayInstance& inst, const juce::String& where,
                                 const HostTrackBinding* binding)
        {
            if (pending.called)
            {
                if (pending.stateError.isNotEmpty())
                    report.failed.add (where + ": " + pending.stateError);
                else
                    report.applied.add (where + ": " + inst.plugin + " state applied");
                return;
            }

            report.warnings.add (where + ": host has no pre-publish hook; state applied to a live plugin");

            if (processor != nullptr && binding != nullptr)
                pushTrackIdentity (*processor, *binding);

            recordState (processor, inst, where);
        };

        for (const auto& op : plan.ops)
        {
            switch (op.kind)
            {
                case OverlayOp::Kind::LoadTrackInsert:
                {
                    if (! trackOpOk (op.trackIndex)
                        || op.slot < 0 || op.slot >= (int) plan.trackInserts[(size_t) op.trackIndex].size())
                    {
                        report.failed.add ("track insert op out of range (malformed plan)");
                        break;
                    }

                    const auto& inst = plan.trackInserts[(size_t) op.trackIndex][(size_t) op.slot];
                    // op.trackIndex indexes the plan/session arrays; the host
                    // track is the binding's resolved index.
                    const int host = plan.bindings[(size_t) op.trackIndex].hostTrackIndex;
                    const auto where = "track " + juce::String (host) + " (" + op.trackId
                                       + ") insert " + juce::String (op.slot) + " [" + inst.purpose + "]";
                    juce::AudioProcessor* processor = nullptr;

                    if (ops.addTrackInsert == nullptr)
                    {
                        report.failed.add (where + ": no track-insert host op");
                        break;
                    }

                    const auto* binding = &plan.bindings[(size_t) op.trackIndex];
                    Pending pending;
                    const auto err = ops.addTrackInsert (host, op.pluginId, inst,
                                                         makeConfigure (pending, inst, binding), processor);

                    if (err.isNotEmpty())
                    {
                        report.failed.add (where + ": " + err);
                        break;
                    }

                    finish (pending, processor, inst, where, binding);
                    break;
                }

                case OverlayOp::Kind::SetTrackGainPan:
                {
                    if (! trackOpOk (op.trackIndex))
                    {
                        report.failed.add ("track gain/pan op out of range (malformed plan)");
                        break;
                    }

                    if (ops.setTrackGainPan == nullptr)
                    {
                        report.failed.add ("no track gain/pan host op");
                        break;
                    }

                    const auto gain = plan.channelGain[(size_t) op.trackIndex];
                    const auto pan = plan.channelPan[(size_t) op.trackIndex];
                    const int host = plan.bindings[(size_t) op.trackIndex].hostTrackIndex;

                    ops.setTrackGainPan (host, gain, pan);
                    report.applied.add ("track " + juce::String (host) + " (" + op.trackId
                                        + ") gain/pan set");
                    break;
                }

                case OverlayOp::Kind::SetTrackRouting:
                {
                    if (! trackOpOk (op.trackIndex))
                    {
                        report.failed.add ("track routing op out of range (malformed plan)");
                        break;
                    }

                    if (ops.setTrackRouting == nullptr)
                    {
                        report.failed.add ("no track routing host op");
                        break;
                    }

                    const auto bus = plan.channelOutput[(size_t) op.trackIndex];
                    const int host = plan.bindings[(size_t) op.trackIndex].hostTrackIndex;
                    ops.setTrackRouting (host, bus);
                    report.applied.add ("track " + juce::String (host) + " (" + op.trackId
                                        + ") routed to "
                                        + (bus < 0 ? juce::String ("master")
                                                   : "submix " + juce::String (bus)));
                    break;
                }

                case OverlayOp::Kind::SetTrackDuck:
                {
                    if (! trackOpOk (op.trackIndex) || op.trackIndex >= (int) plan.channelDuck.size())
                    {
                        report.failed.add ("track duck op out of range (malformed plan)");
                        break;
                    }

                    if (ops.setTrackDuck == nullptr)
                    {
                        report.failed.add ("no track ducking host op");
                        break;
                    }

                    const auto& d = plan.channelDuck[(size_t) op.trackIndex];
                    const int host = plan.bindings[(size_t) op.trackIndex].hostTrackIndex;
                    ops.setTrackDuck (host, d);
                    report.applied.add ("track " + juce::String (host) + " (" + op.trackId + ") ducks "
                                        + juce::String (d.depthDb, 1) + " dB under "
                                        + (d.keyTrack >= 0 ? "track " + juce::String (d.keyTrack + 1)
                                                           : "drum channel " + juce::String (d.keyChannel + 1)));
                    break;
                }

                case OverlayOp::Kind::SetDrumChannels:
                {
                    if (ops.setDrumChannels == nullptr)
                    {
                        report.failed.add ("no drum channel host op");
                        break;
                    }

                    ops.setDrumChannels (plan.drumChannels);

                    int routed = 0;

                    for (const auto& dc : plan.drumChannels)
                        if (dc.outputSubmix >= 0)
                            ++routed;

                    report.applied.add ("drum machine: " + juce::String ((int) plan.drumChannels.size())
                                        + " channel level(s)/pan(s) set"
                                        + (routed > 0 ? ", " + juce::String (routed)
                                                           + " routed to submix(es) for processing"
                                                       : ""));
                    break;
                }

                case OverlayOp::Kind::LoadSubmixInsert:
                {
                    if (op.submix < 0 || op.submix >= (int) plan.submixInserts.size()
                        || op.slot < 0 || op.slot >= (int) plan.submixInserts[(size_t) op.submix].size())
                    {
                        report.failed.add ("submix insert op out of range (malformed plan)");
                        break;
                    }

                    const auto& inst = plan.submixInserts[(size_t) op.submix][(size_t) op.slot];
                    // op.submix indexes the plan arrays; the host bus is carried separately.
                    const int host = plan.submixHostIndex[(size_t) op.submix];
                    const auto where = "submix " + juce::String (host) + " (" + op.trackId
                                       + ") insert " + juce::String (op.slot) + " [" + inst.purpose + "]";
                    juce::AudioProcessor* processor = nullptr;

                    if (ops.addSubmixInsert == nullptr)
                    {
                        report.failed.add (where + ": no submix-insert host op");
                        break;
                    }

                    Pending pending;
                    const auto err = ops.addSubmixInsert (host, op.pluginId, inst,
                                                          makeConfigure (pending, inst, nullptr), processor);

                    if (err.isNotEmpty())
                    {
                        report.failed.add (where + ": " + err);
                        break;
                    }

                    finish (pending, processor, inst, where, nullptr);
                    break;
                }

                case OverlayOp::Kind::SetSubmixGainPan:
                {
                    if (op.submix < 0 || op.submix >= (int) plan.submixGain.size()
                        || op.submix >= (int) plan.submixHostIndex.size())
                    {
                        report.failed.add ("submix gain/pan op out of range (malformed plan)");
                        break;
                    }

                    if (ops.setSubmixGainPan == nullptr)
                    {
                        report.failed.add ("no submix gain/pan host op");
                        break;
                    }

                    const int host = plan.submixHostIndex[(size_t) op.submix];
                    ops.setSubmixGainPan (host, plan.submixGain[(size_t) op.submix],
                                          plan.submixPan[(size_t) op.submix]);
                    report.applied.add ("submix " + juce::String (host) + " (" + op.trackId
                                        + ") gain/pan set");
                    break;
                }

                case OverlayOp::Kind::SetMasterGain:
                {
                    if (ops.setMasterGain == nullptr)
                    {
                        report.warnings.add ("host has no master gain op; hostMasterGain not applied");
                        break;
                    }

                    ops.setMasterGain (plan.hostMasterGain);
                    report.applied.add ("master gain set to " + juce::String (juce::Decibels::gainToDecibels (plan.hostMasterGain), 2) + " dB");
                    break;
                }

                case OverlayOp::Kind::LoadMasterInsert:
                {
                    if (op.slot < 0 || op.slot >= (int) plan.masterInserts.size())
                    {
                        report.failed.add ("master insert op out of range (malformed plan)");
                        break;
                    }

                    const auto& inst = plan.masterInserts[(size_t) op.slot];
                    const auto where = "master insert " + juce::String (op.slot)
                                       + " [" + inst.purpose + "]";
                    juce::AudioProcessor* processor = nullptr;

                    if (ops.addMasterInsert == nullptr)
                    {
                        report.failed.add (where + ": no master-insert host op");
                        break;
                    }

                    Pending pending;
                    const auto err = ops.addMasterInsert (op.pluginId, inst,
                                                          makeConfigure (pending, inst, nullptr), processor);

                    if (err.isNotEmpty())
                    {
                        report.failed.add (where + ": " + err);
                        break;
                    }

                    finish (pending, processor, inst, where, nullptr);
                    break;
                }
            }
        }

        return report;
    }

    juce::String revertOverlayApply (const OverlayApplyReport& report,
                                     const OverlayHostOps& ops)
    {
        if (report.priorState.isVoid())
            return "nothing to revert: the apply captured no snapshot";

        if (ops.restoreState == nullptr)
            return "host does not support state restore";

        // Plugins the apply added go first (they sit in the chains the restored
        // routing points at), then levels, routing and master gain.
        juce::String removeError;

        if (ops.removeAddedInserts != nullptr)
            removeError = ops.removeAddedInserts();

        ops.restoreState (report.priorState);
        return removeError;
    }

    std::vector<juce::String> planLoadOrder (const OverlayApplyPlan& plan)
    {
        std::vector<juce::String> out;

        for (const auto& op : plan.ops)
            if (op.kind == OverlayOp::Kind::LoadTrackInsert
                || op.kind == OverlayOp::Kind::LoadSubmixInsert
                || op.kind == OverlayOp::Kind::LoadMasterInsert)
                out.push_back (op.pluginId);

        return out;
    }
}
