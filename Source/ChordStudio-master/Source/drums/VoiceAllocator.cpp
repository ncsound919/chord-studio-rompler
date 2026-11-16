#include "VoiceAllocator.h"

namespace cs
{
    VoiceAllocator::VoiceAllocator()
    {
        releaseAll();
    }

    void VoiceAllocator::assign (int voice, int pad)
    {
        slots[voice].pad = pad;
        slots[voice].active = true;
        slots[voice].order = ++counter;
    }

    int VoiceAllocator::allocate (int pad)
    {
        for (int i = 0; i < kMaxVoices; ++i)
        {
            if (! slots[i].active)
            {
                assign (i, pad);
                return i;
            }
        }

        int best = -1;

        for (int i = 0; i < kMaxVoices; ++i)
            if (slots[i].pad == pad && (best < 0 || slots[i].order < slots[best].order))
                best = i;

        if (best < 0)
            for (int i = 0; i < kMaxVoices; ++i)
                if (best < 0 || slots[i].order < slots[best].order)
                    best = i;

        assign (best, pad);
        return best;
    }

    void VoiceAllocator::freeVoice (int voice)
    {
        if (voice < 0 || voice >= kMaxVoices)
            return;

        slots[voice].active = false;
        slots[voice].pad = -1;
    }

    void VoiceAllocator::releaseAll()
    {
        for (auto& slot : slots)
        {
            slot.active = false;
            slot.pad = -1;
            slot.order = 0;
        }

        counter = 0;
    }

    bool VoiceAllocator::isActive (int voice) const
    {
        return voice >= 0 && voice < kMaxVoices && slots[voice].active;
    }

    int VoiceAllocator::padOf (int voice) const
    {
        if (voice < 0 || voice >= kMaxVoices)
            return -1;

        return slots[voice].pad;
    }

    unsigned long long VoiceAllocator::orderOf (int voice) const
    {
        if (voice < 0 || voice >= kMaxVoices || ! slots[voice].active)
            return 0;

        return slots[voice].order;
    }

    int VoiceAllocator::activeCount() const
    {
        int count = 0;

        for (const auto& slot : slots)
            if (slot.active)
                ++count;

        return count;
    }
}
