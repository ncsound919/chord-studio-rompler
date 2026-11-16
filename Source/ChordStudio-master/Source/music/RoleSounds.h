#pragma once

#include "audio/fm/FMPatch.h"
#include "music/TrackRole.h"

#include <string>

namespace cs
{
    // Produced default sounds for the eight arrangement roles.
    //
    // Why this exists: the generator used to copy only gain and pan onto the
    // mixer (CompositionController::syncArrangementToMixer), so every track kept
    // the default fm::FMPatch() -- a single sine carrier -- and an eight-role
    // chord progression came out as eight identical sine waves. This module is
    // the sound-design layer the generator was missing: one distinct, fit-for-
    // purpose patch per role, flavoured by the harmonic style's genre family.
    //
    // Pure C++ (no JUCE): it is unit-tested headlessly against the same FMSynth
    // the app renders with.

    // The genre family a harmonic style id belongs to. One of
    // "vintage" | "modern" | "pop". Unknown ids return "modern".
    const char* genreFamilyFor (const std::string& styleId);

    // A human name for the resolved family's sound set, for the UI and tests.
    const char* soundSetName (const std::string& styleId);

    // The default patch for one role, flavoured by the style's genre family.
    fm::FMPatch rolePatch (TrackRole role, const std::string& styleId);

    // The whole kit for a style, in role order (Bass, Piano, ... Rhythm).
    void roleSoundSet (const std::string& styleId, fm::FMPatch (&out)[kRoleCount]);
}
