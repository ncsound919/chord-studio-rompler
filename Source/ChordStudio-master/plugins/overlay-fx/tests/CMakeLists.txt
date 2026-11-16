add_executable(fx_core_tests fx_core_tests.cpp)

target_link_libraries(fx_core_tests PRIVATE fx_core)

add_test(NAME fx_core_tests COMMAND fx_core_tests)

# Real IR/convolution tests. Compiles the reverb processor directly into the
# console app (plus the one fx_core source it depends on) so no web editor,
# WebView2 or UI binary data is pulled in.
juce_add_console_app(reverb_ir_tests PRODUCT_NAME "Overlay Reverb IR Tests")

target_sources(reverb_ir_tests PRIVATE
    reverb_ir_tests.cpp
    ${CMAKE_SOURCE_DIR}/plugins/overlay_reverb/Source/PluginProcessor.cpp
    ${CMAKE_SOURCE_DIR}/libs/fx_core/src/FftAnalyzer.cpp)

target_include_directories(reverb_ir_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/overlay_reverb/Source
    ${CMAKE_SOURCE_DIR}/libs/fx_core/include)

target_link_libraries(reverb_ir_tests PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME reverb_ir_tests COMMAND reverb_ir_tests)

# Real DSP tests for the delay's pitch shifter and frequency shifter. DelayDsp.h
# is header-only and only needs juce_dsp, so no plugin sources are compiled in.
juce_add_console_app(delay_dsp_tests PRODUCT_NAME "Overlay Delay DSP Tests")

target_sources(delay_dsp_tests PRIVATE
    delay_dsp_tests.cpp
    ${CMAKE_SOURCE_DIR}/plugins/overlay_delay/Source/DelayDsp.h)

target_include_directories(delay_dsp_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/plugins/overlay_delay/Source)

target_link_libraries(delay_dsp_tests PRIVATE
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME delay_dsp_tests COMMAND delay_dsp_tests)
