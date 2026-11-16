# Headless DSP tests for the Overlay FX processors (no GUI, no host, no WebView).
#   cmake -S plugins/overlay-fx/tests/dsp -B build-fxtests -DJUCE_DIR=/path/to/JUCE
#   cmake --build build-fxtests -j && ./build-fxtests/OverlayFxDspTests_artefacts/OverlayFxDspTests
# PluginEditor.cpp is NOT compiled; DspTests.cpp stubs createEditor().
cmake_minimum_required(VERSION 3.22)
project(OverlayFxTests VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(JUCE_DIR "" CACHE PATH "Path to a JUCE checkout")
if(NOT TARGET juce::juce_dsp)
    if(NOT JUCE_DIR)
        message(FATAL_ERROR "Pass -DJUCE_DIR=<path to JUCE>")
    endif()
    add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
endif()

set(FX "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# The plugin processors include fx/Sync.h, which includes
# chordsync/ChordSync.h. Mirror the main OverlayFX build so this standalone
# test project can compile the same sources.
set(CHORDSYNC_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${FX}/../shared/chordsync" "${CMAKE_BINARY_DIR}/chordsync")

juce_add_console_app(OverlayFxDspTests PRODUCT_NAME "OverlayFxDspTests")

set(MOD_PROC "${FX}/plugins/overlay_modulator/Source/PluginProcessor.cpp")
set(DLY_PROC "${FX}/plugins/overlay_delay/Source/PluginProcessor.cpp")
set(RET_PROC "${FX}/plugins/overlay_lo-fi/Source/PluginProcessor.cpp")

target_sources(OverlayFxDspTests PRIVATE
    DspTests.cpp
    ${FX}/libs/fx_core/src/FftAnalyzer.cpp
    ${FX}/libs/fx_core/src/Curve.cpp
    ${MOD_PROC} ${FX}/plugins/overlay_modulator/Source/Presets.cpp
    ${DLY_PROC}
    ${RET_PROC} ${FX}/plugins/overlay_lo-fi/Source/Presets.cpp)

# Each plugin defines the global createPluginFilter(); rename per plugin so the
# three processors can live in one executable.
set_source_files_properties(${MOD_PROC} PROPERTIES COMPILE_DEFINITIONS "createPluginFilter=createPluginFilter_modulator")
set_source_files_properties(${DLY_PROC} PROPERTIES COMPILE_DEFINITIONS "createPluginFilter=createPluginFilter_delay")
set_source_files_properties(${RET_PROC} PROPERTIES COMPILE_DEFINITIONS "createPluginFilter=createPluginFilter_retro")

target_include_directories(OverlayFxDspTests PRIVATE ${FX}/libs/fx_core/include)
target_compile_definitions(OverlayFxDspTests PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_LOG_ASSERTIONS=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(OverlayFxDspTests PRIVATE
    chordsync
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
    juce::juce_recommended_config_flags)

# The older pitch/ghost shifter tests (tests/delay_dsp_tests.cpp) also run here,
# so a DelayDsp.h change is checked by both suites.
juce_add_console_app(DelayShifterTests PRODUCT_NAME "DelayShifterTests")
target_sources(DelayShifterTests PRIVATE ${FX}/tests/delay_dsp_tests.cpp)
target_include_directories(DelayShifterTests PRIVATE ${FX}/plugins/overlay_delay/Source)
target_link_libraries(DelayShifterTests PRIVATE juce::juce_dsp juce::juce_recommended_config_flags)

# Contract tests: factory presets apply exactly, state save/restore is lossless.
juce_add_console_app(OverlayFxContractTests PRODUCT_NAME "OverlayFxContractTests")
set(STRIP_PROC  "${FX}/plugins/overlay_channel_strip/Source/PluginProcessor.cpp")
set(MASTER_PROC "${FX}/plugins/overlay_master/Source/PluginProcessor.cpp")
set(DLY_PROC_C  "${FX}/plugins/overlay_delay/Source/PluginProcessor.cpp")
set(RET_PROC_C  "${FX}/plugins/overlay_lo-fi/Source/PluginProcessor.cpp")
target_sources(OverlayFxContractTests PRIVATE
    ContractTests.cpp
    ${FX}/libs/fx_core/src/FftAnalyzer.cpp
    ${FX}/libs/fx_core/src/Curve.cpp
    ${MOD_PROC} ${FX}/plugins/overlay_modulator/Source/Presets.cpp
    ${DLY_PROC_C}
    ${RET_PROC_C} ${FX}/plugins/overlay_lo-fi/Source/Presets.cpp
    ${STRIP_PROC} ${FX}/plugins/overlay_channel_strip/Source/Presets.cpp
    ${MASTER_PROC} ${FX}/plugins/overlay_master/Source/Presets.cpp)
set_source_files_properties(${STRIP_PROC} PROPERTIES COMPILE_DEFINITIONS "createPluginFilter=createPluginFilter_strip")
set_source_files_properties(${MASTER_PROC} PROPERTIES COMPILE_DEFINITIONS "createPluginFilter=createPluginFilter_master")
target_include_directories(OverlayFxContractTests PRIVATE ${FX}/libs/fx_core/include)
# The panel's TypeScript curve model is checked against values from fx::Curve.
set(CURVE_VECTORS "${FX}/../../console-ui/src/test/curve-vectors.json")
set(EQ_VECTORS "${FX}/../../console-ui/src/test/eq-vectors.json")
target_compile_definitions(OverlayFxContractTests PRIVATE
    CURVE_VECTORS_JSON="${CURVE_VECTORS}"
    EQ_VECTORS_JSON="${EQ_VECTORS}"
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_LOG_ASSERTIONS=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(OverlayFxContractTests PRIVATE
    chordsync
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
    juce::juce_recommended_config_flags)

# Overlay Master: metering (EBU Tech 3341/3342 cases) and the Master's modules.
juce_add_console_app(OverlayFxMasterTests PRODUCT_NAME "OverlayFxMasterTests")
target_sources(OverlayFxMasterTests PRIVATE MasterTests.cpp ${FX}/libs/fx_core/src/FftAnalyzer.cpp
    ${FX}/plugins/overlay_master/Source/PluginProcessor.cpp ${FX}/plugins/overlay_master/Source/Presets.cpp)
target_include_directories(OverlayFxMasterTests PRIVATE ${FX}/libs/fx_core/include)
target_compile_definitions(OverlayFxMasterTests PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_LOG_ASSERTIONS=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(OverlayFxMasterTests PRIVATE
    chordsync
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
    juce::juce_recommended_config_flags)
