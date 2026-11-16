#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace cs
{
    // Counts completed audio blocks. The audio thread bumps it once at the end
    // of every callback; the message thread reads it to work out when a retired
    // object can no longer be reachable from a render in flight.
    class RenderClock
    {
    public:
        // --- audio thread ---
        void blockCompleted() noexcept { ticks.fetch_add (1, std::memory_order_release); }

        // --- any thread ---
        std::uint64_t now() const noexcept { return ticks.load (std::memory_order_acquire); }

        // While false, no render can be in flight, so retired objects are freed
        // immediately instead of waiting for a clock that will never advance.
        void setRendering (bool shouldRender) noexcept
        {
            rendering.store (shouldRender, std::memory_order_release);
        }

        bool isRendering() const noexcept { return rendering.load (std::memory_order_acquire); }

    private:
        std::atomic<std::uint64_t> ticks { 0 };
        std::atomic<bool> rendering { false };
    };

    // Publishes an immutable snapshot of some graph state to the audio thread.
    //
    // The audio thread reads a plain raw pointer: no lock, no atomic_load on a
    // shared_ptr (which is a global spinlock table on libstdc++ and MSVC, not
    // lock-free), and no refcount it could drive to zero. That last point is the
    // one that matters most here: if the audio thread held the last reference to
    // a chain, dropping it would run AudioProcessor destructors -- file I/O,
    // large frees, thread joins -- on a thread with a hard deadline.
    //
    // Ownership therefore stays entirely on the message thread. Retired
    // snapshots are parked until the render clock proves the audio thread has
    // finished a whole block since the swap, and only then released.
    //
    // Usage contract:
    //   audio thread   -- live() once per block; never cache it across blocks.
    //   message thread -- publish(), current(), collect().
    template <typename T>
    class RtPublisher
    {
    public:
        // Every publisher always has a clock -- its own by default -- so there is
        // no "detached" state in which reclamation rules differ. The invariant
        // is simply: whoever renders from this publisher must mark the clock as
        // rendering and tick it once per block. A publisher nobody renders from
        // reports "not rendering" and reclaims immediately, which is correct.
        RtPublisher() = default;
        explicit RtPublisher (RenderClock& renderClock) : clock (&renderClock) {}

        // Share an owner's clock instead of the built-in one. Call once during
        // construction, before anything can render.
        void attach (RenderClock& renderClock) noexcept { clock = &renderClock; }

        ~RtPublisher()
        {
            livePtr.store (nullptr, std::memory_order_release);
            retired.clear();
            active.reset();
        }

        RtPublisher (const RtPublisher&) = delete;
        RtPublisher& operator= (const RtPublisher&) = delete;

        // --- audio thread -------------------------------------------------
        // Borrowed for the duration of one render block. Guaranteed to stay
        // valid for that block because nothing is freed until the clock has
        // advanced twice past the swap.
        const T* live() const noexcept { return livePtr.load (std::memory_order_acquire); }

        // --- message thread -----------------------------------------------
        std::shared_ptr<const T> current() const { return active; }

        void publish (std::shared_ptr<const T> next)
        {
            auto previous = std::move (active);
            active = std::move (next);
            livePtr.store (active.get(), std::memory_order_release);

            if (previous != nullptr)
                retired.push_back ({ std::move (previous), clock->now() });

            collect();
        }

        // Releases retired snapshots the render can no longer reach. Cheap; call
        // it from a message-thread timer so edits made while the transport is
        // stopped do not pile up.
        void collect()
        {
            const bool rendering = clock->isRendering();
            const std::uint64_t nowTicks = clock->now();

            for (auto it = retired.begin(); it != retired.end();)
            {
                // +2, not +1: the block that was already in flight when we
                // retired this snapshot may have loaded the old pointer before
                // the swap, and it only bumps the clock on its way out. Waiting
                // for two ticks means that block has provably finished.
                const bool unreachable = ! rendering || nowTicks >= it->retiredAt + 2;

                if (unreachable)
                    it = retired.erase (it);
                else
                    ++it;
            }
        }

        // Number of snapshots still waiting to be released (tests/diagnostics).
        std::size_t pendingRelease() const { return retired.size(); }

    private:
        struct Retired
        {
            std::shared_ptr<const T> snapshot;
            std::uint64_t retiredAt = 0;
        };

        RenderClock ownClock;
        RenderClock* clock = &ownClock;
        std::shared_ptr<const T> active;
        std::atomic<const T*> livePtr { nullptr };
        std::vector<Retired> retired;
    };
}
