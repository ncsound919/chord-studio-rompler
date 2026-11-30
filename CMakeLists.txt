cmake_minimum_required(VERSION 3.22)

project(Rompler VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)

include(CTest)   # enable_testing() unless -DBUILD_TESTING=OFF
option(ROMPLER_BUILD_TESTS "Build the headless DSP tests" ON)

# ---------------------------------------------------------------------------
# JUCE: use $JUCE_DIR (or the JUCE_DIR env var) if set, otherwise fetch it.
# ---------------------------------------------------------------------------
if(NOT DEFINED JUCE_DIR AND DEFINED ENV{JUCE_DIR})
    set(JUCE_DIR "$ENV{JUCE_DIR}" CACHE PATH "Path to the JUCE source tree")
endif()

if(JUCE_DIR)
    if(NOT EXISTS "${JUCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "JUCE not found at '${JUCE_DIR}'. Pass -DJUCE_DIR=<path>.")
    endif()
    # An externally supplied tree is not in the build graph yet, so add it here.
    add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.14
        GIT_SHALLOW TRUE)
    # FetchContent_MakeAvailable already adds the JUCE subdirectory, which
    # creates its targets. Adding it again below used to fail every fresh
    # configure with "add_library cannot create target ... already exists".
    FetchContent_MakeAvailable(JUCE)
    set(JUCE_DIR "${juce_SOURCE_DIR}")
endif()

# ---------------------------------------------------------------------------
# Web UI assets embedded via BinaryData.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE ROMPLER_WEBUI_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/webui/*")

juce_add_binary_data(RomplerWebUI
    NAMESPACE RomplerWeb
    HEADER_NAME RomplerWeb.h
    SOURCES ${ROMPLER_WEBUI_FILES})

# ---------------------------------------------------------------------------
# Plugin: VST3 + Standalone.
# ---------------------------------------------------------------------------
juce_add_plugin(Rompler
    COMPANY_NAME "Uplift"
    VERSION "${PROJECT_VERSION}"
    PRODUCT_NAME "Chord Studio Rompler"
    DESCRIPTION "Rompler / granular sampler instrument"

    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEBVIEW2 TRUE

    PLUGIN_MANUFACTURER_CODE Uplf
    PLUGIN_CODE Romp

    FORMATS VST3 Standalone
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_generate_juce_header(Rompler)

target_sources(Rompler PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/SampleSource.cpp
    Source/SamplePlayerVoice.cpp
    Source/SampleAnalysis.cpp
    Source/GrainCloud.cpp
    Source/StretchStage.cpp
    ../shared/chord-engine/src/ChordProgression.cpp
    ../shared/chord-engine/src/BandCoordinator.cpp)

target_include_directories(Rompler PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../shared/chord-engine/include/chord_engine"
    Source
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch")

target_compile_definitions(Rompler PRIVATE
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Rompler,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Rompler,JUCE_VERSION>")

target_link_libraries(Rompler PRIVATE
    RomplerWebUI
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_extra
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Headless DSP tests.
# ---------------------------------------------------------------------------
if(ROMPLER_BUILD_TESTS)
    juce_add_console_app(RomplerTests PRODUCT_NAME "RomplerTests")
    juce_generate_juce_header(RomplerTests)

    target_sources(RomplerTests PRIVATE
        tests/RomplerTests.cpp
        Source/SampleSource.cpp
        Source/SamplePlayerVoice.cpp
        Source/SampleAnalysis.cpp
        Source/GrainCloud.cpp
        Source/StretchStage.cpp)

    target_include_directories(RomplerTests PRIVATE
        Source
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch")

    target_compile_definitions(RomplerTests PRIVATE
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_STANDALONE_APPLICATION=1)

    target_link_libraries(RomplerTests PRIVATE
        juce::juce_audio_basics
        juce::juce_dsp
        PUBLIC
        juce::juce_recommended_config_flags)

    if(BUILD_TESTING)
        add_test(NAME rompler_tests COMMAND $<TARGET_FILE:RomplerTests>)
    endif()

    juce_add_console_app(RomplerChordTests PRODUCT_NAME "RomplerChordTests")
    juce_generate_juce_header(RomplerChordTests)
    target_sources(RomplerChordTests PRIVATE
        tests/ChordTests.cpp
        ../shared/chord-engine/src/ChordProgression.cpp
        ../shared/chord-engine/src/BandCoordinator.cpp)
    target_include_directories(RomplerChordTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../shared/chord-engine/include/chord_engine
        Source)
    target_compile_definitions(RomplerChordTests PRIVATE
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_STANDALONE_APPLICATION=1)
    target_link_libraries(RomplerChordTests PRIVATE
        juce::juce_core
        juce::juce_events
        juce::juce_audio_basics
        PUBLIC
        juce::juce_recommended_config_flags)
    if(BUILD_TESTING)
        add_test(NAME rompler_chord_tests COMMAND $<TARGET_FILE:RomplerChordTests>)
    endif()

    juce_add_console_app(RomplerChordExport PRODUCT_NAME "RomplerChordExport")
    juce_generate_juce_header(RomplerChordExport)
    target_sources(RomplerChordExport PRIVATE
        tests/ChordMidiExport.cpp
        ../shared/chord-engine/src/ChordProgression.cpp
        ../shared/chord-engine/src/BandCoordinator.cpp)
    target_include_directories(RomplerChordExport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../shared/chord-engine/include/chord_engine Source)
    target_compile_definitions(RomplerChordExport PRIVATE JUCE_USE_CURL=0 JUCE_DISPLAY_SPLASH_SCREEN=0 JUCE_STANDALONE_APPLICATION=1)
    target_link_libraries(RomplerChordExport PRIVATE juce::juce_core juce::juce_events juce::juce_audio_basics PUBLIC juce::juce_recommended_config_flags)
endif()

# ---------------------------------------------------------------------------
# Headless DX7 factory-ROM / FM patch tests.  Plain C++ (no JUCE): FMPatch and
# the generated Dx7FactoryPatches data source are JUCE-free by design.
# ---------------------------------------------------------------------------
if(ROMPLER_BUILD_TESTS)
    add_executable(RomDx7Tests
        tests/Dx7RomTests.cpp
        Source/ChordStudio-master/Source/audio/fm/AlgorithmInfo.cpp
        Source/ChordStudio-master/Source/audio/fm/FMPatch.cpp
        Source/ChordStudio-master/Source/audio/fm/Dx7FactoryPatches.cpp
        Source/ChordStudio-master/Source/audio/fm/PatchLibrary.cpp)

    target_include_directories(RomDx7Tests PRIVATE
        Source/ChordStudio-master/Source/audio/fm)

    set_target_properties(RomDx7Tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON)

    if(BUILD_TESTING)
        add_test(NAME rom_dx7_tests COMMAND $<TARGET_FILE:RomDx7Tests>)
    endif()
endif()
