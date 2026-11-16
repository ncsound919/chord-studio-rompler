# ChordStudio plugin suite. Each plugin is its own juce_add_plugin target so it
# can be built, validated, packaged and versioned independently of the host app.
# Gated behind CHORDSTUDIO_BUILD_PLUGINS (defined in the root CMakeLists.txt) so
# the main app build isn't forced to also build the suite.

if(NOT CHORDSTUDIO_BUILD_PLUGINS)
    return()
endif()

# Rompler is written to be add_subdirectory'd (no project()), so it goes first
# and standalone wrappers must not re-declare it.
add_subdirectory(Rompler)
add_subdirectory(aero-amp)
add_subdirectory(mixology)
add_subdirectory(supalevel)
add_subdirectory(chop-station)
add_subdirectory(percussion)
add_subdirectory(temporal-delay)
add_subdirectory(nexus-reverb)
add_subdirectory(orchestra-synth)
add_subdirectory(overlay-fx)
