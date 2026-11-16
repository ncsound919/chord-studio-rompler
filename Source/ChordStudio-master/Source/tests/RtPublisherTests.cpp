// Standalone tests for the real-time snapshot handoff. No JUCE required.
//
// These cover the invariant the audio thread depends on: a snapshot it is
// rendering from is never freed underneath it, and it never has to run a
// destructor itself.
#include "audio/RtPublisher.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace
{
    int failures = 0;
    int checks = 0;

    void check (bool condition, const std::string& label)
    {
        ++checks;

        if (! condition)
        {
            ++failures;
            std::printf ("  FAIL: %s\n", label.c_str());
        }
    }

    // Stands in for a plugin chain: records which thread destroyed it, which is
    // the thing we actually care about.
    std::atomic<std::thread::id> lastDestructorThread {};
    std::atomic<int> liveChains { 0 };

    struct FakeChain
    {
        explicit FakeChain (int identifier) : id (identifier) { liveChains.fetch_add (1); }

        ~FakeChain()
        {
            lastDestructorThread.store (std::this_thread::get_id());
            liveChains.fetch_sub (1);
        }

        int id = 0;
    };
}

int main()
{
    using namespace cs;

    {
        // A publisher using its own clock, with nothing rendering from it, is
        // usable and reclaims immediately.
        RtPublisher<FakeChain> standalone;
        standalone.publish (std::make_shared<FakeChain> (1));
        standalone.publish (std::make_shared<FakeChain> (2));
        check (standalone.live()->id == 2, "standalone publisher serves the render");
        check (standalone.pendingRelease() == 0, "idle standalone publisher reclaims eagerly");
    }

    {
        // Publishing swaps what the audio thread sees.
        RenderClock clock;
        RtPublisher<FakeChain> pub (clock);

        check (pub.live() == nullptr, "starts empty");

        pub.publish (std::make_shared<FakeChain> (1));
        check (pub.live() != nullptr && pub.live()->id == 1, "publish is visible to the render");

        pub.publish (std::make_shared<FakeChain> (2));
        check (pub.live()->id == 2, "second publish replaces the first");
    }

    {
        // With no render running, retired snapshots are freed straight away
        // rather than accumulating behind a clock that never ticks.
        RenderClock clock;
        clock.setRendering (false);
        RtPublisher<FakeChain> pub (clock);

        pub.publish (std::make_shared<FakeChain> (1));
        pub.publish (std::make_shared<FakeChain> (2));
        pub.publish (std::make_shared<FakeChain> (3));

        check (pub.pendingRelease() == 0, "idle engine releases retired snapshots immediately");
    }

    {
        // While a render is running, a retired snapshot is held until the clock
        // has advanced twice -- i.e. the block that may already have loaded the
        // old pointer has provably finished.
        RenderClock clock;
        clock.setRendering (true);
        RtPublisher<FakeChain> pub (clock);

        pub.publish (std::make_shared<FakeChain> (1));
        pub.publish (std::make_shared<FakeChain> (2));
        check (pub.pendingRelease() == 1, "retired snapshot is parked while rendering");

        clock.blockCompleted();
        pub.collect();
        check (pub.pendingRelease() == 1, "one tick is not enough to release");

        clock.blockCompleted();
        pub.collect();
        check (pub.pendingRelease() == 0, "two ticks release the retired snapshot");
    }

    {
        // The headline invariant. A writer swaps chains as fast as it can while
        // a reader renders from them; no chain may be destroyed on the reader.
        lastDestructorThread.store (std::thread::id{});
        liveChains.store (0);

        RenderClock clock;
        clock.setRendering (true);
        RtPublisher<FakeChain> pub (clock);
        pub.publish (std::make_shared<FakeChain> (0));

        std::atomic<bool> stop { false };
        std::atomic<long> blocksRendered { 0 };
        std::atomic<int> torn { 0 };

        std::thread reader ([&]
        {
            while (! stop.load())
            {
                // Exactly what the audio callback does: borrow once, use it for
                // the whole block, bump the clock on the way out.
                if (const auto* chain = pub.live())
                {
                    const int first = chain->id;

                    for (int i = 0; i < 64; ++i)
                        if (chain->id != first)
                            torn.fetch_add (1);
                }

                clock.blockCompleted();
                blocksRendered.fetch_add (1);
            }
        });

        const auto renderThread = reader.get_id();

        for (int i = 1; i <= 2000; ++i)
        {
            pub.publish (std::make_shared<FakeChain> (i));
            std::this_thread::yield();
        }

        stop.store (true);
        reader.join();

        check (blocksRendered.load() > 0, "reader actually rendered blocks");
        check (torn.load() == 0, "a borrowed snapshot never changed mid-block");
        check (lastDestructorThread.load() != renderThread,
               "no chain was destroyed on the render thread");

        // Drain whatever is still parked, then confirm nothing leaked.
        clock.setRendering (false);
        pub.collect();
        pub.publish (nullptr);
        pub.collect();
    }

    check (liveChains.load() == 0, "every chain was released");

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
