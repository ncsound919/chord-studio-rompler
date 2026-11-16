# Signing, notarization, and formats

Current state (verified 2026-11-08, all `plugins/*/CMakeLists.txt`):

- Formats: `VST3 Standalone` on every `juce_add_plugin`. No `AU`, `AAX`, or
  `VST2`. AU is what macOS Logic / GarageBand scans; without it the suite is
  silent there. AAX is required for Pro Tools.
- Copy: `COPY_PLUGIN_AFTER_BUILD FALSE` everywhere; install is manual via
  `plugins/install-suite.ps1` (walks `build-audit/**/*.vst3` to
  `%LOCALAPPDATA%\Programs\Common\VST3\ChordStudio`).
- Signing: none. Zero matches for `APPLE|CODE_SIGN|NOTAR|DEVELOPER_ID|sign_file|HARDENED|POST_BUILD|notary|staple`
  across plugin CMake files (the root-app `POST_BUILD` rules at
  `CMakeLists.txt:239,364,434,506,832,870` do not attach to any `*_VST3`
  target). Windows binaries are unsigned (SmartScreen friction only);
  macOS builds have no Developer ID / Hardened Runtime / notarization, so
  Gatekeeper blocks them until right-click-Open.

## What "signed + notarized" means here

- Windows: `signtool sign /fd SHA256` with a code-signing PFX + timestamp.
- macOS: `codesign --options runtime` (Hardened Runtime) with a Developer ID
  Application identity, then `notarytool submit --wait` + `stapler staple`.
  The notarization ticket is what later Macs check on first launch.

## Turning it on

```cmake
# per-plugin CMakeLists.txt (pattern already wired via shared/Signing.cmake)
option(CHORDSTUDIO_SIGN "Sign plugin binaries" OFF)
include("${CMAKE_CURRENT_SOURCE_DIR}/../shared/Signing.cmake")
chordstudio_attach_signing(MyPlugin)  # adds POST_BUILD sign steps
```

Configure with, e.g.:

```
-DCHORDSTUDIO_SIGN=ON
-DCHORDSTUDIO_SIGNTOOL="C:/Program Files (x86)/Windows Kits/.../bin/x64/signtool.exe"
-DCHORDSTUDIO_PFX=cert.pfx -DCHORDSTUDIO_PFX_PASS=... 
# or macOS:
-DCHORDSTUDIO_CODESIGN_ID="Developer ID Application: ChordStudio (TEAMID)"
-DCHORDSTUDIO_NOTARY_PROFILE=chordstudio-notary
```

The `shared/no-entitlements.plist` is the hardened-runtime entitlements
stub (JIT allowed for web-process guests; no sandbox / files entitlements
are needed by a VST3).

## Formats: adding AU (and AAX)

AU only builds on macOS (Xcode). The portable pattern is:

```cmake
if(APPLE)
    set(CHORDSTUDIO_FORMATS VST3 AU Standalone)
else()
    set(CHORDSTUDIO_FORMATS VST3 Standalone)
endif()
# ... juce_add_plugin(MyPlugin FORMATS ${CHORDSTUDIO_FORMATS} ...)
```

Adding `AU` to every suite plugin is a one-line `FORMATS` change per
plugin plus an Xcode build; it does not affect Windows builds. AAX requires
Avid's SDK and a Pro Tools development license and is out of scope for this
repo (the standalone + VST3 pair is the intended release surface).

## Verification (after signing)

- `signtool verify /v <bundle>/Contents/x86_64-win/*.vst3` (Windows)
- `codesign --verify --deep --strict <bundle>` + `xcrun stapler validate
  <bundle>` (macOS)
- `plugval <bundle>` / `pluginval` re-run (see `benchmarks/README.md`)
- `vst3-bench "<bundle>" --seconds 3` re-run against the signed binaries;
  record the new `baseline.json` hash in `benchmarks/BASELINE.md`.
