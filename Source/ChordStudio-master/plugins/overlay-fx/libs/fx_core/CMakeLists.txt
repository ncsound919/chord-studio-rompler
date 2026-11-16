add_library(fx_core STATIC
    src/OverlayLookAndFeel.cpp
    src/Curve.cpp
    src/FftAnalyzer.cpp
    src/WebEditorBase.cpp)

target_include_directories(fx_core PUBLIC include)

target_link_libraries(fx_core
    PUBLIC
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_gui_extra
        chordsync
    PRIVATE
        OverlayUI
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# WebView2 (Edge Chromium) backing for WebBrowserComponent. The static loader
# is resolved by JUCE's FindWebView2.cmake from the NuGet package.
if(WIN32)
    if(NOT ("${JUCE_CMAKE_UTILS_DIR}" IN_LIST CMAKE_MODULE_PATH))
        list(APPEND CMAKE_MODULE_PATH "${JUCE_CMAKE_UTILS_DIR}")
    endif()

    find_package(WebView2 REQUIRED)
    # PUBLIC: JUCE_USE_WIN_WEBVIEW2 is a PUBLIC compile definition below, so any
    # target that links fx_core (plugins and the unit tests) must also see the
    # WebView2 headers. PRIVATE here left the define without the include path.
    target_link_libraries(fx_core PUBLIC juce::juce_webview2)
endif()

target_compile_definitions(fx_core PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
