cmake_minimum_required(VERSION 3.22)

project(OverlayFX VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/MP /permissive-)
endif()

# ---------------------------------------------------------------------------
# JUCE: use a local checkout when present, otherwise fetch a pinned release.
# ---------------------------------------------------------------------------
if(NOT DEFINED JUCE_DIR)
    if(DEFINED ENV{JUCE_DIR})
        set(JUCE_DIR "$ENV{JUCE_DIR}" CACHE PATH "Path to a JUCE source tree")
    else()
        set(JUCE_DIR "C:/Users/User/Documents/JUCE" CACHE PATH "Path to a JUCE source tree")
    endif()
endif()

if(EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(STATUS "OverlayFX: using JUCE at ${JUCE_DIR}")
    add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    message(STATUS "OverlayFX: fetching JUCE 8.0.14 from GitHub")
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.14
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# ---------------------------------------------------------------------------
# Embedded web UI: ui/dist is baked in as binary data and served to the
# WebBrowserComponent through a resource provider (see WebEditorBase).
# Prefer the existing dist; build it only when it is missing.
# ---------------------------------------------------------------------------
option(OVERLAYFX_BUILD_WEBUI "Run npm ci/build at configure time if ui/dist is missing" ON)

set(OVERLAYFX_UI_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/ui")
set(OVERLAYFX_UI_DIST "${OVERLAYFX_UI_DIR}/dist")

if(OVERLAYFX_BUILD_WEBUI AND NOT EXISTS "${OVERLAYFX_UI_DIST}/index.html")
    # Node's install dir ships an extensionless `npm` bash script next to
    # `npm.cmd`. find_program prefers the bare name and execute_process then
    # fails with "inappropriate file type or file format", so look for the .cmd
    # first on Windows. The root CMakeLists carries the same guard (see the
    # comment at its find_program); this project missed it.
    if(WIN32)
        find_program(NPM_EXECUTABLE NAMES npm.cmd npm)
    else()
        find_program(NPM_EXECUTABLE NAMES npm npm.cmd)
    endif()

    if(NOT NPM_EXECUTABLE)
        message(FATAL_ERROR
            "npm not found but overlay-fx/ui/dist is missing.\n"
            "Install Node.js, or run 'npm ci && npm run build' in ${OVERLAYFX_UI_DIR}, "
            "or configure with -DOVERLAYFX_BUILD_WEBUI=OFF.")
    endif()

    message(STATUS "OverlayFX: building web UI (npm ci && npm run build)...")

    execute_process(COMMAND "${NPM_EXECUTABLE}" ci --no-audit --no-fund
                    WORKING_DIRECTORY "${OVERLAYFX_UI_DIR}" RESULT_VARIABLE npm_ci_result)

    if(NOT npm_ci_result EQUAL 0)
        message(FATAL_ERROR "npm ci failed in ${OVERLAYFX_UI_DIR}")
    endif()

    execute_process(COMMAND "${NPM_EXECUTABLE}" run build
                    WORKING_DIRECTORY "${OVERLAYFX_UI_DIR}" RESULT_VARIABLE npm_build_result)

    if(NOT npm_build_result EQUAL 0)
        message(FATAL_ERROR "npm run build failed in ${OVERLAYFX_UI_DIR}")
    endif()
endif()

if(NOT EXISTS "${OVERLAYFX_UI_DIST}/index.html")
    message(FATAL_ERROR
        "overlay-fx/ui/dist/index.html not found. Run 'npm ci && npm run build' in ${OVERLAYFX_UI_DIR}.")
endif()

file(GLOB_RECURSE OVERLAYFX_UI_DIST_FILES CONFIGURE_DEPENDS "${OVERLAYFX_UI_DIST}/*")
list(FILTER OVERLAYFX_UI_DIST_FILES EXCLUDE REGEX "\\.map$")

juce_add_binary_data(OverlayUI
    NAMESPACE   OverlayUI
    HEADER_NAME OverlayUI.h
    SOURCES     ${OVERLAYFX_UI_DIST_FILES})

# ---------------------------------------------------------------------------
# ChordSync: the suite-wide musical clock. Built once here; every plugin
# inherits its include path through fx_core. Its own test target is off because
# it is built and tested standalone in plugins/shared/chordsync.
# ---------------------------------------------------------------------------
set(CHORDSYNC_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../shared/chordsync
                 ${CMAKE_BINARY_DIR}/chordsync)

# ---------------------------------------------------------------------------
# Shared core + plugins
# ---------------------------------------------------------------------------
add_subdirectory(libs/fx_core)
add_subdirectory(plugins/overlay_channel_strip)
add_subdirectory(plugins/overlay_modulator)
add_subdirectory(plugins/overlay_lo-fi)
add_subdirectory(plugins/overlay_master)
add_subdirectory(plugins/overlay_reverb)
add_subdirectory(plugins/overlay_delay)

enable_testing()
add_subdirectory(tests)
