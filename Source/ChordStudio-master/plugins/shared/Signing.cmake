# Signing / notarization helpers for the ChordStudio suite.
#
# Windows: signtool (optional). macOS: codesign + notarytool + stapler
# (Developer ID Application + Hardened Runtime). Every plugin currently
# ships unsigned — this file is the single place to turn signing on.
#
# Usage (per-plugin CMakeLists, after juce_add_plugin):
#   option(CHORDSTUDIO_SIGN "Sign plugin binaries" OFF)
#   include("${CMAKE_CURRENT_SOURCE_DIR}/../shared/Signing.cmake")
#   chordstudio_attach_signing(MyPlugin)  # no-op unless CHORDSTUDIO_SIGN=ON
#
# Required cache variables when CHORDSTUDIO_SIGN=ON:
#   Windows: CHORDSTUDIO_SIGNTOOL (path to signtool.exe), CHORDSTUDIO_PFX,
#            CHORDSTUDIO_PFX_PASS, CHORDSTUDIO_TIMESTAMP_URL
#   macOS:   CHORDSTUDIO_CODESIGN_ID (e.g. "Developer ID Application: ..."),
#            CHORDSTUDIO_NOTARY_PROFILE (keychain profile for notarytool)

include_guard(GLOBAL)

function(chordstudio_attach_signing target)
    if(NOT CHORDSTUDIO_SIGN)
        return()
    endif()

    if(WIN32)
        if(NOT CHORDSTUDIO_SIGNTOOL OR NOT CHORDSTUDIO_PFX)
            message(FATAL_ERROR
                "CHORDSTUDIO_SIGN=ON on Windows requires -DCHORDSTUDIO_SIGNTOOL=... "
                "-DCHORDSTUDIO_PFX=... [-DCHORDSTUDIO_PFX_PASS=...] "
                "[-DCHORDSTUDIO_TIMESTAMP_URL=...]")
        endif()
        set(timestamp_url ${CHORDSTUDIO_TIMESTAMP_URL})
        if(NOT timestamp_url)
            set(timestamp_url "http://timestamp.digicert.com")
        endif()
        add_custom_command(TARGET ${target}_VST3 POST_BUILD
            COMMAND "${CHORDSTUDIO_SIGNTOOL}" sign /fd SHA256
                    /a /f "${CHORDSTUDIO_PFX}" /p "${CHORDSTUDIO_PFX_PASS}"
                    /t "${timestamp_url}" "$<TARGET_FILE:${target}_VST3>"
            COMMENT "signtool: ${target}_VST3")
    elseif(APPLE)
        if(NOT CHORDSTUDIO_CODESIGN_ID)
            message(FATAL_ERROR
                "CHORDSTUDIO_SIGN=ON on macOS requires "
                "-DCHORDSTUDIO_CODESIGN_ID=\"Developer ID Application: ...\"")
        endif()
        set(_ident ${CHORDSTUDIO_CODESIGN_ID})
        add_custom_command(TARGET ${target}_VST3 POST_BUILD
            COMMAND codesign --force --deep --options runtime
                    --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/../shared/no-entitlements.plist"
                    --sign "${_ident}" "$<TARGET_FILE:${target}_VST3>"
            COMMENT "codesign: ${target}_VST3")
        if(CHORDSTUDIO_NOTARY_PROFILE)
            add_custom_command(TARGET ${target}_VST3 POST_BUILD
                COMMAND xcrun notarytool submit --wait
                        --profile "${CHORDSTUDIO_NOTARY_PROFILE}"
                        "$<TARGET_FILE:${target}_VST3>"
                    COMMAND xcrun stapler staple "$<TARGET_FILE:${target}_VST3>"
                COMMENT "notarize: ${target}_VST3")
        endif()
    else()
        message(WARNING "CHORDSTUDIO_SIGN=ON but no signing backend for this platform")
    endif()
endfunction()
