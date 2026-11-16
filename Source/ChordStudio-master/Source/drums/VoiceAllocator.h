#pragma once

#include "DrumTypes.h"

namespace cs
{
    // Fixed-pool voice allocator. It prefers a free voice so a retrigger
    // overlaps the previous hit rather than cutting it (avoiding clicks); it
    // only steals when the pool is exhausted, oldest voice of the same pad
    // first, then the globally oldest.
    class VoiceAllocator
    {
    public:
        static constexpr int kMaxVoices = kDrumMaxVoices;

        VoiceAllocator();

        // Returns the voice index to use for a new hit on `pad`.
        int allocate (int pad);

        void freeVoice (int voice);
        void releaseAll();

        bool isActive (int voice) const;
        int padOf (int voice) const;
        int activeCount() const;
        // Monotonic allocation order, for picking the oldest voice to steal.
        // 0 for a slot that is not active.
        unsigned long long orderOf (int voice) const;

    private:
        struct Slot
        {
            int pad = -1;
            bool active = false;
            unsigned long long order = 0;
        };

        void assign (int voice, int pad);

        Slot slots[kMaxVoices];
        unsigned long long counter = 0;
    };
}
