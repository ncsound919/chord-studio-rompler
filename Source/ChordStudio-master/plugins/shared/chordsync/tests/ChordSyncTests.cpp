// ChordSync headless tests. No JUCE, no host: two Bus objects stand in for two
// plugin instances in the same process (which is exactly what shared memory
// gives them), plus a threaded tearing check.

#include "../ChordSync.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace chordsync;

namespace
{
    int failures = 0;
    int checks = 0;

    void check (bool ok, const char* what)
    {
        ++checks;

        if (! ok)
        {
            ++failures;
            std::printf ("FAIL: %s\n", what);
        }
    }

    Transport makeTransport (double bpm, double ppq, bool playing = true)
    {
        Transport t;
        t.bpm = bpm;
        t.ppq = ppq;
        t.playing = playing;
        t.valid = true;
        return t;
    }

    void useFreshGroup (int group)
    {
        // Leave no stale participants behind from an earlier test.
        Bus b;
        if (b.attach (group))
        {
            b.detach();
        }
    }
}

int main()
{
    // --- 1. attach / identity ------------------------------------------------
    {
        useFreshGroup (0);
        Bus a;
        check (a.attach (0), "attach group 0");
        check (a.isAttached(), "bus reports attached");
        check (a.instanceId() != 0, "instance got an id");
        check (a.participantCount() == 1, "single participant after attach");

        // --- 2. two instances see each other --------------------------------
        Bus b;
        check (b.attach (0), "second instance attaches");
        check (a.participantCount() == 2, "two participants");
        check (b.participantCount() == 2, "two participants from the other side");

        const std::uint32_t leader = a.leaderId();
        check (leader != 0, "a leader exists");
        check (leader == b.leaderId(), "both instances agree on the leader");
        check (a.isLeader() == (a.instanceId() == leader), "leader flag matches election");
        check (b.isLeader() == (b.instanceId() == leader), "leader flag matches election (peer)");

        // --- 3. the leader publishes, the follower reads ---------------------
        Bus& lead = a.isLeader() ? a : b;
        Bus& follow = a.isLeader() ? b : a;

        lead.publish (makeTransport (128.0, 96.5, true));

        Transport got;
        follow.read (got);
        check (got.valid, "follower reads a valid transport");
        check (std::abs (got.bpm - 128.0) < 1.0e-9, "follower sees leader bpm");
        check (std::abs (got.ppq - 96.5) < 1.0e-9, "follower sees leader ppq");
        check (got.playing, "follower sees transport running");

        // --- 4. a follower cannot publish over the leader --------------------
        follow.publish (makeTransport (70.0, 1.0, false));

        Transport after;
        follow.read (after);
        check (std::abs (after.bpm - 128.0) < 1.0e-9, "non-leader publish is ignored");

        // --- 5. group isolation ---------------------------------------------
        Bus other;
        check (other.attach (1), "attach a second group");
        other.publish (makeTransport (90.0, 3.0, true));
        check (other.isLeader(), "solo instance leads its own group");

        Transport isolated;
        lead.read (isolated);
        check (std::abs (isolated.bpm - 128.0) < 1.0e-9, "groups do not leak into each other");

        // --- 6. reaping a dead participant ----------------------------------
        // Simulate a peer that stopped beating 5 s ago by reaping far in the
        // future. Deliberately on its own group so it cannot disturb the others.
        {
            useFreshGroup (4);

            Bus x, y;
            check (x.attach (4), "reap test: first instance attaches");
            check (y.attach (4), "reap test: second instance attaches");
            check (x.leaderId() == x.instanceId(), "reap test: first instance leads");
            check (y.participantCount() == 2, "reap test: both counted first");

            x.reap (monotonicMs() + 5000, 1000);

            check (x.participantCount() == 1, "a silent peer is reaped");
            check (x.leaderId() == x.instanceId(), "the live instance keeps leadership");
        }

        // --- 7. phase helpers -----------------------------------------------
        // 4/4 bar: ppq 4 is the start of bar 2; 0.5 of a 1-beat cycle at ppq 2.5
        {
            Transport t = makeTransport (120.0, 6.0, true);
            t.timeSigNum = 4;
            t.timeSigDen = 4;
            check (std::abs (t.phaseFor (2.0) - 0.0) < 1.0e-9, "phaseFor is zero on cycle starts");
            check (std::abs (t.phaseFor (4.0) - 0.5) < 1.0e-9, "phaseFor wraps");
            check (std::abs (t.barPhase() - 0.5) < 1.0e-9, "barPhase at bar 2 of 4/4");

            // 3/4: a bar is 3 quarter notes. ppq 10 -> 10 mod 3 = 1 -> 1/3.
            Transport w = makeTransport (120.0, 10.0, true);
            w.timeSigNum = 3;
            w.timeSigDen = 4;
            check (std::abs (w.barPhase() - (1.0 / 3.0)) < 1.0e-9, "3/4 bar phase");
        }

        // --- 8. clock policy: shared source beats the host's tempo -----------
        {
            Clock followerClock;
            followerClock.prepare (48000.0, 0);
            followerClock.update (makeTransport (100.0, 0.0, true), Source::shared, 120.0);
            followerClock.advance (512);

            check (std::abs (followerClock.bpm() - 128.0) < 1.0e-9,
                   "shared clock overrides the host tempo");
            check (followerClock.linked(), "clock reports the link");
            check (followerClock.group() == 0, "clock reports its group");

            // Extrapolation: one block at 128 bpm / 48 kHz is 512*128/60/48000 beats.
            const double expected = 96.5 + 512.0 * 128.0 / 60.0 / 48000.0;
            check (std::abs (followerClock.ppq() - expected) < 1.0e-9,
                   "follower extrapolates ppq across a block");
        }

        // --- 9. clock policy: internal and host sources ----------------------
        {
            Clock localClock;
            localClock.prepare (48000.0, -1);
            localClock.update (makeTransport (100.0, 4.0, true), Source::host, 120.0);
            check (std::abs (localClock.bpm() - 100.0) < 1.0e-9, "host source uses the host bpm");
            check (! localClock.linked(), "no link with group -1");

            Clock internalClock;
            internalClock.prepare (48000.0, -1);
            internalClock.update (makeTransport (100.0, 4.0, false), Source::internal, 174.0);
            check (std::abs (internalClock.bpm() - 174.0) < 1.0e-9, "internal source uses its tempo");
            check (internalClock.playing(), "internal transport runs");
        }
    }

    // --- 10. seqlock: no torn reads under concurrent writers ----------------
    {
        Bus writer;
        if (writer.attach (3))
        {
            // A leader in its own group.
            check (writer.isLeader(), "stress writer leads its group");

            std::atomic<bool> stop { false };

            std::thread writeThread ([&]
            {
                bool flip = false;
                int burst = 0;

                while (! stop.load (std::memory_order_relaxed))
                {
                    // Two consistent snapshots. A torn read would mix bpm of one
                    // with ppq of the other.
                    writer.publish (flip ? makeTransport (128.0, 20.0, true)
                                         : makeTransport (120.0, 10.0, false));
                    flip = ! flip;

                    // A real publisher writes once per audio block and spends
                    // the rest of the time on DSP. A writer that never leaves the
                    // block would make every read see an in-flight write, which
                    // is not the situation this lock protects.
                    if ((++burst & 15) == 0)
                        std::this_thread::sleep_for (std::chrono::microseconds (100));
                }
            });

            // Windows can take a millisecond or more to start a thread. The
            // reader below finishes faster than that, so wait for the writer to
            // actually publish before measuring: otherwise the test measures its
            // own thread-startup race, not the seqlock.
            {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);

                while (writer.diagnose().publishedAt == 0
                       && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for (std::chrono::milliseconds (1));

                check (writer.diagnose().publishedAt != 0, "writer published before the stress loop");
            }

            int reads = 0, invalid = 0, pairs = 0;

            for (int i = 0; i < 200000; ++i)
            {
                Transport t;
                writer.read (t);
                ++reads;

                if (! t.valid)
                {
                    ++invalid;
                    continue;
                }

                const bool a = std::abs (t.bpm - 120.0) < 1.0e-9 && std::abs (t.ppq - 10.0) < 1.0e-9;
                const bool b = std::abs (t.bpm - 128.0) < 1.0e-9 && std::abs (t.ppq - 20.0) < 1.0e-9;

                if (a || b)
                    ++pairs;
                else
                    check (false, "torn transport read (bpm/ppq from different snapshots)");
            }

            stop.store (true);
            writeThread.join();

            // With the writer quiet, a read must always succeed. If this fails
            // the block itself is poisoned (odd seq, stale leader), not merely
            // contended.
            Transport finalRead;
            writer.read (finalRead);
            const auto d = writer.diagnose();
            std::printf ("  post-stop read: valid=%d bpm=%.1f ppq=%.1f | magic=%08x ver=%u ready=%u seq=%u leader=%u at=%llu parts=%d myId=%u isLeader=%d rawLeader=%u\n",
                         (int) finalRead.valid, finalRead.bpm, finalRead.ppq,
                         d.magic, d.version, d.ready, d.seq, d.leader,
                         (unsigned long long) d.publishedAt, d.participants,
                         d.myId, (int) writer.isLeader(), d.leader);
            check (finalRead.valid, "read is clean once the writer stops");

            check (pairs > 0, "stress test actually read published snapshots");
            check (pairs + invalid == reads, "every read was either clean or refused");
            std::printf ("  seqlock stress: %d reads, %zu%% clean, %d refused\n",
                         reads, (size_t) ((100.0 * pairs) / (reads > 0 ? reads : 1)), invalid);
        }
        else
        {
            check (false, "stress test could not attach");
        }
    }

    std::printf ("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
