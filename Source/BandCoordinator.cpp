#include "BandCoordinator.h"

namespace romp
{
    BandCoordinator& BandCoordinator::getInstance()
    {
        static BandCoordinator instance;
        return instance;
    }

    void BandCoordinator::registerOrUpdate (const BandMemberState& state)
    {
        const juce::ScopedLock sl (lock);
        members[state.instanceId] = state;
        // Ensure only one leader per band if this one claims leadership.
        if (state.isLeader)
        {
            for (auto& [id, m] : members)
            {
                if (id != state.instanceId && m.bandId == state.bandId)
                    m.isLeader = false;
            }
        }
    }

    void BandCoordinator::unregister (const juce::String& instanceId)
    {
        const juce::ScopedLock sl (lock);
        members.erase (instanceId);
    }

    void BandCoordinator::setLeader (const juce::String& bandId, const juce::String& instanceId)
    {
        const juce::ScopedLock sl (lock);
        for (auto& [id, m] : members)
        {
            if (m.bandId == bandId)
                m.isLeader = (id == instanceId);
        }
    }

    BandMemberState BandCoordinator::getLeaderState (const juce::String& bandId) const
    {
        const juce::ScopedLock sl (lock);
        for (const auto& [id, m] : members)
        {
            if (m.bandId == bandId && m.isLeader)
                return m;
        }
        // Fallback: first member in band.
        for (const auto& [id, m] : members)
        {
            if (m.bandId == bandId)
                return m;
        }
        return {};
    }

    BandSnapshot BandCoordinator::getSnapshot (const juce::String& bandId, const juce::String& selfId) const
    {
        const juce::ScopedLock sl (lock);
        BandSnapshot snap;
        snap.bandId = bandId;
        snap.selfId = selfId;
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (const auto& [id, m] : members)
        {
            if (m.bandId != bandId) continue;
            if ((now - m.lastSeenMs) > 10000.0 && id != selfId) continue; // stale
            snap.members.push_back (m);
            if (m.isLeader)
            {
                snap.hasLeader = true;
                snap.leader = m;
            }
        }
        if (! snap.hasLeader && ! snap.members.empty())
        {
            snap.hasLeader = true;
            snap.leader = snap.members.front();
        }
        return snap;
    }
}