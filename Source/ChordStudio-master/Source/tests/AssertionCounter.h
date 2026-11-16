// Makes JUCE assertions visible to the test suites. The test targets build
// with JUCE_LOG_ASSERTIONS=1, so every jassert that fails -- in Debug and in
// RelWithDebInfo -- goes through Logger::writeToLog. On Windows that would
// otherwise vanish into OutputDebugString; this logger prints it and counts
// it, and each suite fails if any fired. (A Debug ChordProjectTests once hit
// 252 assertions while every release-mode check passed.)
#pragma once

#include <JuceHeader.h>

#include <atomic>
#include <cstdio>

#if JUCE_LINUX
 #include <sys/stat.h>
#endif

namespace cs::test
{
    class AssertionCounter final : public juce::Logger
    {
    public:
        AssertionCounter() { juce::Logger::setCurrentLogger (this); }
        ~AssertionCounter() override { juce::Logger::setCurrentLogger (nullptr); }

        int count() const noexcept { return fired.load(); }

        /** Assertions dismissed as "this machine has no such hardware", not product bugs. */
        int environmentSkips() const noexcept { return skipped.load(); }

        /** JUCE-internal assertions tolerated inside a HostileInputScope (see below). */
        int toleratedLibraryAssertions() const noexcept { return tolerated.load(); }

        /**
         * RAII scope for malformed-input sweeps. JUCE's own parsers (JSON, XML, MIDI) jassert on
         * junk by design -- in the shipped Release build those are compiled out. While a scope is
         * alive, an assertion raised inside a JUCE source file (juce_*.cpp) is counted apart
         * instead of failing the suite. An assertion in ChordStudio's own code still counts.
         */
        class HostileInputScope
        {
        public:
            HostileInputScope() { depth().fetch_add (1); }
            ~HostileInputScope() { depth().fetch_sub (1); }
            HostileInputScope (const HostileInputScope&) = delete;
            HostileInputScope& operator= (const HostileInputScope&) = delete;
        };

        static bool isLibraryAssertion (const juce::String& message)
        {
            // JUCE reports "in <subdir>/juce_Xxx.cpp:<line>", so the file name
            // is preceded by a path segment: matching on " in juce_" alone
            // never fires and every library assertion was counted as ours.
            return message.contains ("/juce_") || message.contains (" in juce_");
        }

        /**
         * True for the one assertion a headless Linux box raises by itself: JUCE's ALSA MIDI
         * client asserts in juce_Midi_linux.cpp when /dev/snd/seq is missing (containers, CI
         * runners), and AudioEngine::start() enumerates MIDI inputs. Windows, the only shipped
         * platform, never reaches this. Every other assertion still counts, everywhere.
         */
        static bool isMissingAlsaSequencer (const juce::String& message)
        {
           #if JUCE_LINUX
            // The device set cannot change under a running test binary; probe
            // once so an assertion raised on the audio thread never blocks in
            // stat().
            static const bool seqMissing = []
            {
                struct stat st {};
                return ::stat ("/dev/snd/seq", &st) != 0;
            }();
            return message.contains ("juce_Midi_linux.cpp") && seqMissing;
           #else
            juce::ignoreUnused (message);
            return false;
           #endif
        }

    private:
        void logMessage (const juce::String& message) override
        {
            if (message.startsWith ("JUCE Assertion failure"))
            {
                // A dismissed assertion is not printed. The Debug CI leg greps
                // the raw output for "JUCE Assertion failure" and fails on any
                // hit, so printing the tolerated/skipped ones made every
                // malformed-input suite fail that leg even though the suite's
                // own count (fired) stayed at zero. Only a real assertion -- the
                // ones `count()` also fails on -- is echoed now.
                if (isMissingAlsaSequencer (message))
                {
                    ++skipped;
                    return;
                }

                if (depth().load() > 0 && isLibraryAssertion (message))
                {
                    ++tolerated;
                    return;
                }

                ++fired;
            }

            std::printf ("%s\n", message.toRawUTF8());
            std::fflush (stdout);
        }

        static std::atomic<int>& depth() noexcept
        {
            static std::atomic<int> d { 0 };
            return d;
        }

        std::atomic<int> fired { 0 };
        std::atomic<int> skipped { 0 };
        std::atomic<int> tolerated { 0 };
    };
}
