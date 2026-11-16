cmake_minimum_required(VERSION 3.22)

project(ChordSync VERSION 1.0.0 LANGUAGES CXX)

# Shared musical clock for the whole plugin suite. Deliberately JUCE-free so it
# can be compiled straight into every plugin target and tested headlessly.
add_library(chordsync STATIC
    ChordSync.cpp
    ChordSync.h)

# Expose the PARENT directory, not this one: consumers include
# "chordsync/ChordSync.h", so the search root must be plugins/shared.
target_include_directories(chordsync PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_features(chordsync PUBLIC cxx_std_17)

if (MSVC)
    target_compile_options(chordsync PRIVATE /W4)
else()
    target_compile_options(chordsync PRIVATE -Wall -Wextra)
endif()

if (NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(chordsync PUBLIC Threads::Threads)
endif()

option(CHORDSYNC_BUILD_TESTS "Build the ChordSync headless test" ON)

if (CHORDSYNC_BUILD_TESTS)
    enable_testing()

    add_executable(ChordSyncTests tests/ChordSyncTests.cpp)
    target_link_libraries(ChordSyncTests PRIVATE chordsync)

    if (NOT WIN32)
        target_link_libraries(ChordSyncTests PRIVATE Threads::Threads)
    endif()

    add_test(NAME ChordSyncTests COMMAND ChordSyncTests)
endif()
