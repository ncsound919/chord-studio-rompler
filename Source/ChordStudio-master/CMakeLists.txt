cmake_minimum_required(VERSION 3.22)

# C is enabled alongside C++ so Linux JUCE module/tooling targets that expect
# CMAKE_C_COMPILE_OBJECT configure cleanly (harmless on Windows/macOS).
project(ChordStudio VERSION 0.4.0 LANGUAGES C CXX)

include(CTest)   # enable_testing() unless -DBUILD_TESTING=OFF

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Android needs 16 KB ELF alignment; no effect on desktop VST3 builds.
if(ANDROID)
    add_link_options(-Wl,-z,max-page-size=16384)
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)

# JUCE_DIR must be supplied explicitly. There used to be a fallback to
# "C:/Users/User/Documents/JUCE", which resolved on exactly one machine and
# produced a confusing FATAL_ERROR pointing at a path nobody else has. A clear
# error naming both ways to set it is more useful than a broken default.
if(NOT DEFINED JUCE_DIR AND DEFINED ENV{JUCE_DIR})
    set(JUCE_DIR "$ENV{JUCE_DIR}" CACHE PATH "Path to the JUCE source tree")
endif()

if(NOT DEFINED JUCE_DIR OR NOT EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "JUCE not found (JUCE_DIR='${JUCE_DIR}').\n"
        "Set it one of two ways:\n"
        "  cmake -S . -B build -DJUCE_DIR=C:/path/to/JUCE\n"
        "  $env:JUCE_DIR = 'C:/path/to/JUCE'   (PowerShell)")
endif()

# ---------------------------------------------------------------------------
# Warnings. Applied to our own targets only -- JUCE and other third-party trees
# are added with their own settings and are not ours to clean up.
# ---------------------------------------------------------------------------
function(chordstudio_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Sanitizers for the test targets (checklist 0.3). The pure core is already
# sanitized by the Linux `core` CI job; this covers the JUCE-side modules the
# blockers live in (AudioEngine, Track, DrumEngine, Sampler, PluginHost,
# PluginSlot) which only build where JUCE does.
#
#   -DCHORDSTUDIO_SANITIZE=address            (MSVC, clang, GCC)
#   -DCHORDSTUDIO_SANITIZE=address,undefined  (GCC/clang only)
#
# MSVC implements address only; thread/undefined are rejected here rather than
# silently ignored.
# ---------------------------------------------------------------------------
set(CHORDSTUDIO_SANITIZE "" CACHE STRING
    "Sanitizer list for test targets (address; address,undefined; thread)")

function(chordstudio_set_sanitizers target)
    if(NOT CHORDSTUDIO_SANITIZE OR NOT TARGET ${target})
        return()
    endif()

    if(MSVC)
        if(NOT CHORDSTUDIO_SANITIZE STREQUAL "address")
            message(FATAL_ERROR
                "MSVC supports only -DCHORDSTUDIO_SANITIZE=address (got '${CHORDSTUDIO_SANITIZE}').")
        endif()

        # /Zi is required for symbolized reports; /RTC (Debug) and ASan are
        # mutually exclusive, so use RelWithDebInfo. ASan's frame redzones make
        # large stack objects (an FMSynth in TheoryTests) overflow the 1 MB
        # default test stack, so give the instrumented executables headroom.
        target_compile_options(${target} PRIVATE /fsanitize=address /Zi)
        target_link_options(${target} PRIVATE /fsanitize=address /STACK:16777216)
    else()
        # -O1, not the build type's -O2: sanitizers are ~2x slower to compile at
        # -O2, and the TSan audio-engine job (JUCE's gui/graphics/audio module
        # TUs plus the app) spent >17 min in one TU before the hosted runner was
        # reclaimed mid-build. -O1 is plenty for race detection and matches what
        # the Linux `core` sanitizer job already uses. Appended last so it wins
        # over CMAKE_CXX_FLAGS_RELWITHDEBINFO; the genex keeps a sanitizer+Debug
        # configure at -O0.
        target_compile_options(${target} PRIVATE
            -fsanitize=${CHORDSTUDIO_SANITIZE} -fno-omit-frame-pointer -g
            $<$<NOT:$<CONFIG:Debug>>:-O1>)
        target_link_options(${target} PRIVATE
            -fsanitize=${CHORDSTUDIO_SANITIZE} -fno-omit-frame-pointer -g)
    endif()
endfunction()

# JUCE must be added before any juce_add_* command (including binary data).
add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# Web UI (React + Tailwind, built with Vite) embedded via BinaryData and served
# to the WebBrowserComponent through a ResourceProvider.
# ---------------------------------------------------------------------------
option(CHORDSTUDIO_BUILD_WEBUI "Run npm install/build at configure time if webui/dist is missing" ON)

set(WEBUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/webui")
set(WEBUI_DIST "${WEBUI_DIR}/dist")

if(CHORDSTUDIO_BUILD_WEBUI)
    # Node's install dir ships an extensionless `npm` bash script next to
    # `npm.cmd`. find_program prefers the bare name and execute_process then
    # fails with "inappropriate file type or format", so look for the .cmd
    # first on Windows.
    if(WIN32)
        find_program(NPM_EXECUTABLE NAMES npm.cmd npm)
    else()
        find_program(NPM_EXECUTABLE NAMES npm npm.cmd)
    endif()

    if(NOT NPM_EXECUTABLE)
        message(FATAL_ERROR
            "npm not found, but the ChordStudio web UI is not built yet.\n"
            "Install Node.js, or run 'npm install && npm run build' in ${WEBUI_DIR}, "
            "or configure with -DCHORDSTUDIO_BUILD_WEBUI=OFF.")
    endif()

    file(GLOB_RECURSE WEBUI_SOURCES CONFIGURE_DEPENDS
        "${WEBUI_DIR}/src/*" "${WEBUI_DIR}/index.html"
        "${WEBUI_DIR}/package.json" "${WEBUI_DIR}/vite.config.ts")

    # The embedded asset list below is a configure-time glob, so dist/ has to be
    # up to date *before* the glob runs. Rebuilding it later (as a build step)
    # would leave CMake embedding files that no longer exist -- a build that
    # "succeeds" with an incomplete bundle, or fails on missing BinaryDataN.cpp.
    # Instead: editing any webui source re-runs CMake, which rebuilds dist here,
    # and the glob then always sees the files that are really on disk.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${WEBUI_SOURCES})

    set(WEBUI_DIST_STAMP "${WEBUI_DIR}/.dist-stamp")
    set(webui_needs_build FALSE)

    if(NOT EXISTS "${WEBUI_DIST}/index.html" OR NOT EXISTS "${WEBUI_DIST_STAMP}")
        set(webui_needs_build TRUE)
    else()
        foreach(webui_source IN LISTS WEBUI_SOURCES)
            if("${webui_source}" IS_NEWER_THAN "${WEBUI_DIST_STAMP}")
                set(webui_needs_build TRUE)
                break()
            endif()
        endforeach()
    endif()

    if(webui_needs_build)
        message(STATUS "Building ChordStudio web UI (npm install && npm run build)...")
        execute_process(COMMAND "${NPM_EXECUTABLE}" install --no-audit --no-fund
                        WORKING_DIRECTORY "${WEBUI_DIR}" RESULT_VARIABLE npm_install_result)

        if(NOT npm_install_result EQUAL 0)
            message(FATAL_ERROR "npm install failed in ${WEBUI_DIR}")
        endif()

        execute_process(COMMAND "${NPM_EXECUTABLE}" run build
                        WORKING_DIRECTORY "${WEBUI_DIR}" RESULT_VARIABLE npm_build_result)

        if(NOT npm_build_result EQUAL 0)
            message(FATAL_ERROR "npm run build failed in ${WEBUI_DIR}")
        endif()

        # Stamp last, so a failed build leaves the tree marked dirty.
        file(TOUCH "${WEBUI_DIST_STAMP}")
    endif()
endif()

if(NOT EXISTS "${WEBUI_DIST}/index.html")
    message(FATAL_ERROR
        "webui/dist/index.html not found. Run 'npm install && npm run build' in ${WEBUI_DIR}.")
endif()

file(GLOB_RECURSE WEBUI_DIST_FILES CONFIGURE_DEPENDS "${WEBUI_DIST}/*")
list(FILTER WEBUI_DIST_FILES EXCLUDE REGEX "\\.map$")

juce_add_binary_data(ChordStudioWebUI
    NAMESPACE ChordStudioWeb
    HEADER_NAME ChordStudioWeb.h
    SOURCES ${WEBUI_DIST_FILES})

# ---------------------------------------------------------------------------
# Theory + music core: pure C++ (no JUCE), so it can be unit-tested standalone.
# ---------------------------------------------------------------------------
add_library(chord_theory STATIC
    Source/audio/Loudness.cpp
    Source/audio/Ducker.cpp
    Source/audio/fm/AlgorithmInfo.cpp
    Source/audio/fm/AnalogChip.cpp
    Source/audio/fm/CSChip.cpp
    Source/audio/fm/FMPatch.cpp
    Source/audio/fm/FMSynth.cpp
    Source/audio/fm/ModEngine.cpp
    Source/audio/fm/PatchLibrary.cpp
    Source/audio/fm/Dx7FactoryPatches.cpp
    Source/chords/Chord.cpp
    Source/chords/ChordSymbol.cpp
    Source/chords/ChordDetector.cpp
    Source/chords/Scale.cpp
    Source/chords/Voicing.cpp
    Source/chords/Harmony.cpp
    Source/chords/Archetype.cpp
    Source/chords/Persona.cpp
    Source/chords/Reharm.cpp
    Source/chords/Randomizer.cpp
    Source/chords/SongForm.cpp
    Source/chords/ChordEngine.cpp
    Source/chords/Critic.cpp
    Source/music/Melody.cpp
    Source/music/Timeline.cpp
    Source/music/PadPerform.cpp
    Source/music/ArpPattern.cpp
    Source/music/ArpEngine.cpp
    Source/music/MidiWriter.cpp
    Source/music/ProgressionFactory.cpp
    Source/music/TrackRole.cpp
    Source/music/RoleSounds.cpp
    Source/drums/DrumProgram.cpp
    Source/drums/VoiceAllocator.cpp
    Source/drums/StepSequencer.cpp
    Source/midi/MidiMapData.cpp)

target_include_directories(chord_theory PUBLIC Source)
set_target_properties(chord_theory PROPERTIES POSITION_INDEPENDENT_CODE ON)

chordstudio_set_warnings(chord_theory)

# ---------------------------------------------------------------------------
# GUI application (JUCE 8 WebView2 host)
# ---------------------------------------------------------------------------
juce_add_gui_app(ChordStudio
    PRODUCT_NAME "Chord Studio"
    COMPANY_NAME "Uplift"
    VERSION "${PROJECT_VERSION}"
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    NEEDS_WEBVIEW2 TRUE)

juce_generate_juce_header(ChordStudio)

# Ship the optional external scale dictionary next to the executable.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data")
    add_custom_command(TARGET ChordStudio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/data"
                "$<TARGET_FILE_DIR:ChordStudio>/data"
        COMMENT "Copying data/ next to ChordStudio")
endif()

# Windows: declare per-monitor DPI awareness in the app manifest. Without this
# the process is DPI-unaware, so Windows bitmap-stretches the window and clips
# the WebView content on scaled displays.
if(MSVC)
    set_target_properties(ChordStudio PROPERTIES VS_DPI_AWARE "PerMonitor")
endif()

target_sources(ChordStudio PRIVATE
    Source/Main.cpp
    Source/CrashHandler.cpp
    # MainComponent is split by responsibility across these translation units;
    # they all define members of the same class (see app/MainComponentInternal.h
    # for the helpers they share).
    Source/MainComponent.cpp
    Source/app/MainComponent_Bridge.cpp
    Source/app/MainComponent_Generate.cpp
    Source/app/MainComponent_Plugins.cpp
    Source/app/MainComponent_Export.cpp
    Source/app/MainComponent_Automix.cpp
    Source/app/MainComponent_State.cpp
    Source/app/RecourseBridge.cpp
    Source/app/LlmController.cpp
    Source/app/SynthPatchController.cpp
    Source/app/PluginChainController.cpp
    Source/app/ProgressionLibraryController.cpp
    Source/app/CompositionController.cpp
    Source/app/DrumMachineController.cpp
    Source/app/HardwareInputController.cpp
    Source/app/ProjectIoController.cpp
    Source/audio/AutomixAssets.cpp
    Source/audio/Track.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/OverlaySession.cpp
    Source/audio/OverlayApplier.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/PluginHost.cpp
    Source/audio/SamplePool.cpp
    Source/audio/SampleEdit.cpp
    Source/audio/SampleChopper.cpp
    Source/audio/SampleLibrary.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/audio/DrumEngine.cpp
    Source/drums/XpmFile.cpp
    Source/drums/DrumKitFile.cpp
    Source/ui/PluginWindow.cpp
    Source/ui/SynthBridge.cpp
    Source/llm/LlamaServer.cpp
    Source/llm/LlamaClient.cpp
    Source/music/MidiChordImport.cpp
    Source/music/PadPerformIo.cpp
    Source/music/ProgressionIo.cpp
    Source/music/SongFile.cpp
    Source/midi/MidiMapper.cpp
    Source/midi/MidiFeedback.cpp)

target_include_directories(ChordStudio PRIVATE Source)

target_compile_definitions(ChordStudio PRIVATE
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0
    JUCE_STANDALONE_APPLICATION=1
    # Enable ASIO device support so the installed ASIO4ALL v2 driver appears in
    # the audio device selector. Uses JUCE's bundled Steinberg ASIO headers
    # (JUCE 8: no external SDK needed); the resulting binary must adhere to the
    # Steinberg ASIO SDK license terms (see JUCE docs for JUCE_ASIO).
    JUCE_ASIO=1
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:ChordStudio,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:ChordStudio,JUCE_VERSION>")

target_link_libraries(ChordStudio PRIVATE
    chord_theory
    ChordStudioWebUI
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Out-of-process VST3 scanner (the MPC PluginScanner64.exe pattern). The host
# launches this child process so a crashing plugin cannot take down the app,
# and plugins are queried on this process's main thread (VST3 spec).
# ---------------------------------------------------------------------------
juce_add_console_app(ChordStudioScanner PRODUCT_NAME "ChordStudioScanner")
juce_generate_juce_header(ChordStudioScanner)

target_sources(ChordStudioScanner PRIVATE Source/tools/ScannerMain.cpp)

target_compile_definitions(ChordStudioScanner PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1)

target_link_libraries(ChordStudioScanner PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# The scanner loads plugin code that may query DPI scaling (plugin editors), so
# declare per-monitor awareness like the GUI app. Windows/VS-only property.
if(MSVC)
    set_target_properties(ChordStudioScanner PROPERTIES VS_DPI_AWARE "PerMonitor")
endif()

add_dependencies(ChordStudio ChordStudioScanner)

# Ship the scanner next to the host executable so PluginHost finds it as a sibling.
add_custom_command(TARGET ChordStudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:ChordStudioScanner>"
            "$<TARGET_FILE_DIR:ChordStudio>"
    COMMENT "Copying ChordStudioScanner next to ChordStudio")

# ---------------------------------------------------------------------------
# Headless plugin probe (developer tool): exercises the real VST3 hosting stack
# against installed plugins without a GUI. Not shipped.
# ---------------------------------------------------------------------------
juce_add_console_app(ChordStudioProbe PRODUCT_NAME "ChordStudioProbe")
juce_generate_juce_header(ChordStudioProbe)

target_sources(ChordStudioProbe PRIVATE
    Source/tools/PluginProbe.cpp
    Source/audio/OverlaySession.cpp
    Source/audio/Ducker.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/Loudness.cpp
    Source/audio/SamplePool.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/audio/fm/AlgorithmInfo.cpp
    Source/audio/fm/AnalogChip.cpp
    Source/audio/fm/CSChip.cpp
    Source/audio/fm/FMPatch.cpp
    Source/audio/fm/FMSynth.cpp
    Source/audio/fm/ModEngine.cpp
    Source/audio/fm/PatchLibrary.cpp
    Source/audio/fm/Dx7FactoryPatches.cpp
    Source/drums/DrumProgram.cpp
    Source/drums/StepSequencer.cpp
    Source/drums/VoiceAllocator.cpp)

target_include_directories(ChordStudioProbe PRIVATE Source)

target_compile_definitions(ChordStudioProbe PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1)

# The probe drives AudioEngine, which is part of the shipping app rather than a
# self-contained tool, so it links the real core library instead of mirroring
# its sources by hand. The hand-maintained list above cannot stay in step: it
# listed every dependency except Source/music/Timeline.cpp, so the moment
# AudioEngine.cpp started calling cs::computeDrumSegments the probe failed to
# link (LNK2019 + LNK1120) while every other target still built.
target_link_libraries(ChordStudioProbe PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    # The probe stacks a whole AudioEngine (tracks, submixes, graph buffers)
    # for offline bounces; that blew past the 1 MB MSVC default and died with
    # STATUS_STACK_OVERFLOW (0xC00000FD) before printing anything.
    target_link_options(ChordStudioProbe PRIVATE /STACK:16777216)
endif()

add_dependencies(ChordStudioProbe ChordStudioScanner)
add_custom_command(TARGET ChordStudioProbe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:ChordStudioScanner>"
            "$<TARGET_FILE_DIR:ChordStudioProbe>"
    COMMENT "Copying ChordStudioScanner next to ChordStudioProbe")

# ---------------------------------------------------------------------------
# Host <-> plugin integration tests (the release gate). Loads the built plugin
# suite through the REAL hosting stack (PluginHost / AudioEngine) and renders the
# arrangement through each effect as a master insert. Point CHORDSTUDIO_PLUGIN_DIR
# at a folder of built VST3 bundles. A missing folder SKIPS (exit 0, loudly); a
# present-but-broken plugin FAILS.
# ---------------------------------------------------------------------------
juce_add_console_app(ChordHostPluginTests PRODUCT_NAME "ChordHostPluginTests")
juce_generate_juce_header(ChordHostPluginTests)

target_sources(ChordHostPluginTests PRIVATE
    Source/tools/HostPluginTests.cpp
    Source/audio/OverlaySession.cpp
    Source/audio/Ducker.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/Loudness.cpp
    Source/audio/SamplePool.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/audio/fm/AlgorithmInfo.cpp
    Source/audio/fm/AnalogChip.cpp
    Source/audio/fm/CSChip.cpp
    Source/audio/fm/FMPatch.cpp
    Source/audio/fm/FMSynth.cpp
    Source/audio/fm/ModEngine.cpp
    Source/audio/fm/PatchLibrary.cpp
    Source/audio/fm/Dx7FactoryPatches.cpp
    Source/drums/DrumProgram.cpp
    Source/drums/StepSequencer.cpp
    Source/drums/VoiceAllocator.cpp
    Source/music/Melody.cpp
    Source/music/Timeline.cpp
    Source/music/PadPerform.cpp
    Source/music/ArpPattern.cpp
    Source/music/ArpEngine.cpp
    Source/music/MidiWriter.cpp
    Source/music/ProgressionFactory.cpp
    Source/music/TrackRole.cpp)

target_include_directories(ChordHostPluginTests PRIVATE Source)

target_compile_definitions(ChordHostPluginTests PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1)

target_link_libraries(ChordHostPluginTests PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    target_link_options(ChordHostPluginTests PRIVATE /STACK:16777216)
endif()

add_dependencies(ChordHostPluginTests ChordStudioScanner)
add_custom_command(TARGET ChordHostPluginTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:ChordStudioScanner>"
            "$<TARGET_FILE_DIR:ChordHostPluginTests>"
    COMMENT "Copying ChordStudioScanner next to ChordHostPluginTests")

# ---------------------------------------------------------------------------
# Theory tests
# ---------------------------------------------------------------------------
add_executable(ChordTheoryTests Source/tests/TheoryTests.cpp Source/tests/MusicalAcceptanceTests.cpp)
target_link_libraries(ChordTheoryTests PRIVATE chord_theory)

# ---------------------------------------------------------------------------
# Scored-progression corpus generator. Pure C++ (links chord_theory). Emits
# `.progression` files carrying the Critic score for external consumers
# (Recourse's chordStudioSource -> composer_retrain). Deterministic seeds.
#   ChordProgressionCorpusGen <out-dir> [count]
# ---------------------------------------------------------------------------
add_executable(ChordProgressionCorpusGen Source/tools/ProgressionCorpusGen.cpp)
target_link_libraries(ChordProgressionCorpusGen PRIVATE chord_theory)

# ---------------------------------------------------------------------------
# FM engine measurement harness. Not a test: it renders the factory bank and
# held chords and reports numbers (patch distinguishability, voice behaviour,
# headroom) so a claim about the music engine can be checked against output
# rather than asserted. Pure C++ -- links the same fm/* the synth ships as.
#   ChordFmMeasure
# ---------------------------------------------------------------------------
if(MSVC)
    add_executable(ChordFmMeasure Source/tools/FmMeasure.cpp)
    target_link_libraries(ChordFmMeasure PRIVATE chord_theory)
    # cl defaults to the WINDOWS subsystem for this target shape, which discards
    # stdout (the report is printf). Say CONSOLE explicitly or it prints nothing.
    target_link_options(ChordFmMeasure PRIVATE /SUBSYSTEM:CONSOLE)
endif()

# ---------------------------------------------------------------------------
# Real-time safety tests: the snapshot handoff the audio thread depends on.
# Pure C++ and threaded, so it runs under TSan in CI without pulling in JUCE.
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# MIDI + voice-allocation tests. Pure C++: the writer is verified by parsing its
# own output back, so a malformed length or a wrong channel nibble is caught.
# ---------------------------------------------------------------------------
add_executable(ChordMidiTests Source/tests/MidiTests.cpp)
target_link_libraries(ChordMidiTests PRIVATE chord_theory)

add_executable(ChordAudioSafetyTests Source/tests/RtPublisherTests.cpp)
target_include_directories(ChordAudioSafetyTests PRIVATE Source)
find_package(Threads REQUIRED)
target_link_libraries(ChordAudioSafetyTests PRIVATE Threads::Threads)

# ---------------------------------------------------------------------------
# Drum engine tests (JUCE audio core: .xpm round-trip + render/swap safety)
# ---------------------------------------------------------------------------
juce_add_console_app(ChordDrumTests PRODUCT_NAME "ChordDrumTests")
juce_generate_juce_header(ChordDrumTests)

target_sources(ChordDrumTests PRIVATE
    Source/tests/DrumTests.cpp
    Source/tests/MpcParityTests.cpp
    Source/audio/SampleChopper.cpp
    Source/audio/SampleEdit.cpp
    Source/audio/SampleLibrary.cpp
    Source/audio/SamplePool.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/audio/DrumEngine.cpp
    Source/drums/StepSequencer.cpp
    Source/drums/DrumKitFile.cpp
    Source/drums/XpmFile.cpp)

target_include_directories(ChordDrumTests PRIVATE Source)

# Failed jasserts are logged in every configuration and counted by
# tests/AssertionCounter.h, so a contract violation fails the suite even in
# RelWithDebInfo (where jassert otherwise compiles out).
target_compile_definitions(ChordDrumTests PRIVATE JUCE_LOG_ASSERTIONS=1)

target_link_libraries(ChordDrumTests PRIVATE
    chord_theory
    juce::juce_audio_formats
    juce::juce_audio_basics
    PUBLIC
    juce::juce_recommended_config_flags)

# ---------------------------------------------------------------------------
# Project-format tests (JUCE): .cstudio round-trip and reject-forward. Pulls in
# the real AudioEngine so the serializer/loader under test is the shipping one.
# ---------------------------------------------------------------------------
juce_add_console_app(ChordProjectTests PRODUCT_NAME "ChordProjectTests")
juce_generate_juce_header(ChordProjectTests)

target_sources(ChordProjectTests PRIVATE
    Source/tests/ProjectTests.cpp
    Source/tests/ProjectAcceptanceTests.cpp
    Source/tests/MalformedMatrixTests.cpp
    Source/music/MidiChordImport.cpp
    Source/music/PadPerformIo.cpp
    Source/audio/OverlaySession.cpp
    Source/audio/OverlayApplier.cpp
    Source/audio/AutomixAssets.cpp
    Source/music/ProgressionIo.cpp
    Source/music/SongFile.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/Loudness.cpp
    Source/audio/SamplePool.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/audio/fm/AlgorithmInfo.cpp
    Source/audio/fm/AnalogChip.cpp
    Source/audio/fm/CSChip.cpp
    Source/audio/fm/FMPatch.cpp
    Source/audio/fm/FMSynth.cpp
    Source/audio/fm/ModEngine.cpp
    Source/audio/fm/PatchLibrary.cpp
    Source/audio/fm/Dx7FactoryPatches.cpp
    Source/drums/DrumProgram.cpp
    Source/drums/StepSequencer.cpp
    Source/drums/VoiceAllocator.cpp)

target_include_directories(ChordProjectTests PRIVATE Source)

target_compile_definitions(ChordProjectTests PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_LOG_ASSERTIONS=1)   # see ChordDrumTests

target_link_libraries(ChordProjectTests PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags)

# User-journey tests (JUCE): a producer's session end to end through the real
# app controllers (composition, drums, progression library, hardware input,
# project I/O) with the UI's payloads, judged on the rendered audio and the
# written files. See Source/tests/JourneyTests*.cpp. JOURNEY=J7 runs one
# journey; JOURNEY_SHARD=0/1 runs the full style x seed soak (default 0/6).
juce_add_console_app(ChordJourneyTests PRODUCT_NAME "ChordJourneyTests")
juce_generate_juce_header(ChordJourneyTests)

target_sources(ChordJourneyTests PRIVATE
    Source/tests/JourneyTests.cpp
    Source/tests/JourneyTests2.cpp
    Source/app/CompositionController.cpp
    Source/app/ProgressionLibraryController.cpp
    Source/app/DrumMachineController.cpp
    Source/app/HardwareInputController.cpp
    Source/app/ProjectIoController.cpp
    Source/audio/AutomixAssets.cpp
    Source/midi/MidiMapper.cpp
    Source/midi/MidiFeedback.cpp
    Source/music/MidiChordImport.cpp
    Source/music/PadPerformIo.cpp
    Source/music/ProgressionIo.cpp
    Source/music/SongFile.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/SamplePool.cpp
    Source/audio/SampleEdit.cpp
    Source/audio/SampleChopper.cpp
    Source/audio/SampleLibrary.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/drums/XpmFile.cpp
    Source/drums/DrumKitFile.cpp)

target_include_directories(ChordJourneyTests PRIVATE Source)

target_compile_definitions(ChordJourneyTests PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_LOG_ASSERTIONS=1)   # see ChordDrumTests

target_link_libraries(ChordJourneyTests PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags)

juce_add_console_app(ChordStudioMCP PRODUCT_NAME "ChordStudioMCP")
juce_generate_juce_header(ChordStudioMCP)

target_sources(ChordStudioMCP PRIVATE
    Source/tools/McpServerMain.cpp
    Source/app/CompositionController.cpp
    Source/app/ProgressionLibraryController.cpp
    Source/app/DrumMachineController.cpp
    Source/app/ProjectIoController.cpp
    Source/app/HeadlessBridge.cpp
    Source/audio/AutomixAssets.cpp
    Source/midi/MidiMapper.cpp
    Source/midi/MidiFeedback.cpp
    Source/music/MidiChordImport.cpp
    Source/music/PadPerformIo.cpp
    Source/music/ProgressionIo.cpp
    Source/music/SongFile.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/SamplePool.cpp
    Source/audio/SampleEdit.cpp
    Source/audio/SampleChopper.cpp
    Source/audio/SampleLibrary.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/drums/XpmFile.cpp
    Source/drums/DrumKitFile.cpp)

target_include_directories(ChordStudioMCP PRIVATE Source)

target_compile_definitions(ChordStudioMCP PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_LOG_ASSERTIONS=1)

target_link_libraries(ChordStudioMCP PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags)

# A whole cs::AudioEngine lands on the frame inside HeadlessBridge, which
# overflows MSVC's 1 MB default with STATUS_STACK_OVERFLOW before the first
# statement runs. ChordStudioProbe carries the same option for the same reason.
target_link_options(ChordStudioMCP PRIVATE /STACK:16777216)

# HeadlessSpike (plan step S2a): a throwaway console binary that constructs the
# controllers and drives the export paths with no audio device and no UI, to
# decide whether a console MCP server can be built over them. Same source set and
# defines as ChordJourneyTests because it exercises the same controllers. Not
# shipped, not registered with CTest, and deleted once S2a returns its verdict.
juce_add_console_app(ChordHeadlessSpike PRODUCT_NAME "ChordHeadlessSpike")
juce_generate_juce_header(ChordHeadlessSpike)

target_sources(ChordHeadlessSpike PRIVATE
    Source/tools/HeadlessSpike.cpp
    Source/app/CompositionController.cpp
    Source/app/ProgressionLibraryController.cpp
    Source/app/DrumMachineController.cpp
    Source/app/ProjectIoController.cpp
    Source/app/HeadlessBridge.cpp
    Source/audio/AutomixAssets.cpp
    Source/midi/MidiMapper.cpp
    Source/midi/MidiFeedback.cpp
    Source/music/MidiChordImport.cpp
    Source/music/PadPerformIo.cpp
    Source/music/ProgressionIo.cpp
    Source/music/SongFile.cpp
    Source/audio/PluginHost.cpp
    Source/audio/PluginSlot.cpp
    Source/audio/AudioEngine.cpp
    Source/audio/Track.cpp
    Source/audio/DrumEngine.cpp
    Source/audio/SamplePool.cpp
    Source/audio/SampleEdit.cpp
    Source/audio/SampleChopper.cpp
    Source/audio/SampleLibrary.cpp
    Source/audio/Sampler.cpp
    Source/audio/BandLimited.cpp
    Source/audio/AudioClipPlayer.cpp
    Source/audio/ClipStreamer.cpp
    Source/audio/StretchCache.cpp
    Source/drums/XpmFile.cpp
    Source/drums/DrumKitFile.cpp)

target_include_directories(ChordHeadlessSpike PRIVATE Source)

target_compile_definitions(ChordHeadlessSpike PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_LOG_ASSERTIONS=1)

target_link_libraries(ChordHeadlessSpike PRIVATE
    chord_theory
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags)

# Same reason as ChordStudioProbe (see its comment above): a whole cs::AudioEngine
# on the frame -- tracks, submixes, graph buffers -- overflows MSVC's 1 MB default
# with STATUS_STACK_OVERFLOW before the first statement runs.
target_link_options(ChordHeadlessSpike PRIVATE /STACK:16777216)

# The journeys load data/ the way the shipped app does (next to the exe, then
# the working directory). Give the test the installed layout so its result does
# not depend on where it is launched from: run from anywhere but the repo root
# it generated from the built-in sets only, a configuration no install has (the
# installer always ships data/), and J13's headroom check failed there.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data")
    add_custom_command(TARGET ChordJourneyTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/data"
                "$<TARGET_FILE_DIR:ChordJourneyTests>/data"
        COMMENT "Copying data/ next to ChordJourneyTests")
endif()

# Out-of-process scanner tests (JUCE): the coordinator/worker IPC and the
# durable scan-result file, against a controlled scan root. Needs the scanner
# exe as a sibling, so it is copied next to the test after the build.
juce_add_console_app(ChordScannerTests PRODUCT_NAME "ChordScannerTests")
juce_generate_juce_header(ChordScannerTests)

target_sources(ChordScannerTests PRIVATE
    Source/tests/ScannerTests.cpp
    Source/audio/PluginHost.cpp)

target_include_directories(ChordScannerTests PRIVATE Source)

target_compile_definitions(ChordScannerTests PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    # Every other JUCE test target logs assertions (DrumTests, ProjectTests,
    # ChordJourneyTests). This one was the exception, and it is the only target
    # that exercises PluginHost's coordinator/worker IPC -- exactly where a
    # contract violation is worth catching. Without this, every jassert in
    # PluginHost.cpp and ScannerMain.cpp compiles out in Release, and CI's
    # "no JUCE Assertion failure" stdout grep has nothing to find.
    JUCE_LOG_ASSERTIONS=1)

target_link_libraries(ChordScannerTests PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags)

add_dependencies(ChordScannerTests ChordStudioScanner)
add_custom_command(TARGET ChordScannerTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:ChordStudioScanner>"
            "$<TARGET_FILE_DIR:ChordScannerTests>"
    COMMENT "Copying ChordStudioScanner next to ChordScannerTests")

# Every first-party target gets the same warning level. Previously only
# chord_theory did, so the app, the console tools and the tests compiled at
# default warnings.
foreach(chordstudio_target
        ChordStudio
        ChordStudioScanner
        ChordStudioProbe
        ChordTheoryTests
        ChordAudioSafetyTests
        ChordDrumTests
        ChordProjectTests
        ChordScannerTests
        ChordMidiTests)
    if(TARGET ${chordstudio_target})
        chordstudio_set_warnings(${chordstudio_target})
    endif()
endforeach()

# Sanitizers apply to the test targets and the core library they link (the
# shipping binaries stay clean). chord_theory must be instrumented too: MSVC's
# /fsanitize=address turns on the STL annotation guards, and a mixed
# instrumented/uninstrumented link fails with an LNK2038 annotation mismatch.
# Use this option for a test-only build (do not also build the app in that dir).
foreach(chordstudio_test_target
        chord_theory
        ChordTheoryTests
        ChordAudioSafetyTests
        ChordDrumTests
        ChordProjectTests
        ChordJourneyTests
        ChordScannerTests
        ChordMidiTests)
    chordstudio_set_sanitizers(${chordstudio_test_target})

    if(MSVC AND TARGET ${chordstudio_test_target})
        # Several test translation units construct an fm::FMSynth (and other
        # large value types) on the stack. Debug frames are big enough to
        # overflow the 1 MB MSVC default, which showed up as STATUS_STACK_OVERFLOW
        # (0xC00000FD) in `ctest -C Debug`. Give every test exe the same 16 MB
        # headroom the instrumented builds already get rather than relying on
        # the optimizer to shrink the frames in Release.
        target_link_options(${chordstudio_test_target} PRIVATE /STACK:16777216)
    endif()
endforeach()

add_test(NAME chord_theory COMMAND $<TARGET_FILE:ChordTheoryTests>)
add_test(NAME chord_drums  COMMAND $<TARGET_FILE:ChordDrumTests>)
add_test(NAME chord_project COMMAND $<TARGET_FILE:ChordProjectTests>)
add_test(NAME chord_audio_safety COMMAND $<TARGET_FILE:ChordAudioSafetyTests>)
add_test(NAME chord_scanner COMMAND $<TARGET_FILE:ChordScannerTests>)
add_test(NAME chord_midi COMMAND $<TARGET_FILE:ChordMidiTests>)
add_test(NAME chord_journeys COMMAND $<TARGET_FILE:ChordJourneyTests>)
# Host <-> plugin integration gate. Skips loudly when CHORDSTUDIO_PLUGIN_DIR is
# unset (no bundles to host); fails on a present-but-broken plugin.
add_test(NAME chord_host_plugins COMMAND $<TARGET_FILE:ChordHostPluginTests>)
set_tests_properties(chord_drums chord_theory chord_journeys PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# CTest's implicit default is 1500 s per test. chord_drums carries the
# malformed-input mutation sweeps (~300-400 mutants for .xpm and .csk each), and
# sanitizers run them 100x slower: under MSVC ASan the .xpm sweep alone took
# 1024 s and the .csk sweep 332 s on a 2026 workstation, so the suite overran
# the default and was killed mid-run. A plain build finishes the same suite in
# ~110 s. Give the two heavy suites headroom that still fails fast on a real
# hang (DrumTests also caps each individual mutant at 20 s, so a wedged
# loader is reported as a failed check, not as this timeout firing).
set_tests_properties(chord_drums chord_journeys PROPERTIES TIMEOUT 5400)

# ---------------------------------------------------------------------------
# ChordStudio plugin suite: VST3 instruments/effects other DAWs can load.
# Gated so the main app build can skip it.
# ---------------------------------------------------------------------------
option(CHORDSTUDIO_BUILD_PLUGINS "Build the ChordStudio plugin suite (VST3)" ON)

# The option existed but nothing read it: add_subdirectory(plugins) was
# unconditional, so -DCHORDSTUDIO_BUILD_PLUGINS=OFF (which CI passes on the
# headless Linux sanitizer jobs) silently did nothing.
if(CHORDSTUDIO_BUILD_PLUGINS)
    add_subdirectory(plugins)
endif()
