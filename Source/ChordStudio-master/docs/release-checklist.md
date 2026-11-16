# Release checklist

ChordStudio 1.0 targets Windows. A release is cut from a tagged commit by the
`Release` workflow (`.github/workflows/release.yml`), which builds the app and
the installer and **publishes them as a GitHub release** on the tag. This file is
the human checklist around that automation.

## Before tagging

- [ ] `CMakeLists.txt` and `webui/package.json` carry the same version (the
      `meta` CI job enforces this).
- [ ] `CHANGELOG.md` has a section for the version, moved out of `Unreleased`.
- [ ] `master` is green: the `core` (sanitizers), `webui`, `app` (Windows +
      `pluginval`) and `meta` jobs all pass.
- [ ] The plugin suite passes `pluginval` at strictness 5 (CI runs this; the
      logs are uploaded as the `pluginval-logs` artifact).
- [ ] The host-plugin integration gate passes: run `scripts/build-plugin-suite.ps1`,
      then with `CHORDSTUDIO_PLUGIN_DIR` set to `plugins/audit/vst3` and
      `CHORDSTUDIO_REQUIRE_PLUGINS=1`,
      `ctest --test-dir <host build> -C Release -R chord_host_plugins --output-on-failure`.
      It loads Rompler + Aero Amp + Mixology + Supa Level through the real hosting
      stack and renders the arrangement through each effect.

## Tag and build

- [ ] Tag `vX.Y.Z` and push it. The `Release` workflow cross-checks the tag
      against the CMake version and fails if they differ.
- [ ] Wait for the workflow to finish. It prints the release URL as its last
      line of output; the `chordstudio-X.Y.Z` Actions artifact is a by-product
      and is deleted after 90 days — the GitHub release is the deliverable.
- [ ] Read the signing line in the job summary and in the release notes. If it
      says **UNSIGNED**, that is the 1.0 decision being applied, not a failure —
      but it must say so out loud (see "Signing" below).

## Smoke test on a clean Windows VM

Run the installer on a fresh VM (no dev tools, no JUCE) and check:

- [ ] The installer completes; WebView2 and the VC++ runtime install if absent.
- [ ] The app launches and the React UI loads (not a blank WebView).
- [ ] A chord progression generates, plays, and exports to WAV/MIDI.
- [ ] The drum machine loads a sample and exports a pattern.
- [ ] A VST3 instrument can be scanned and loaded; the plugin window opens.
- [ ] A suite effect (Mixology / Supa Level / Aero Amp) added as an insert processes
      audio in the live graph (not silent, no click).
- [ ] All seven shipped VST3s (Rompler + the six Overlay FX) are offered by the installer,
      land in the VST3 folder, scan in ChordStudio, and open their editors in a second DAW.
      Run `scripts/verify-plugins.ps1` on the tagged commit first; it fails on any stale binary.
- [ ] `ChordStudioScanner.exe` is present next to the app (it is required for
      plugin scanning).
- [ ] If the app is force-crashed, a `.dmp` appears under
      `%APPDATA%\Chord Studio\crashes\`.

## Signing (decision: unsigned for 1.0)

1.0 ships **unsigned**. The `Release` workflow signs only when a certificate is
configured, so nothing here is required to cut a release. A signed build is a
post-1.0 follow-up:

- [ ] Obtain a code-signing certificate (EV or standard).
- [ ] Base64 the `.pfx` and add `WINDOWS_CERT_PFX_BASE64` and
      `WINDOWS_CERT_PASSWORD` as repository secrets.
- [ ] Re-run the workflow; confirm the installer shows a valid signature
      (`signtool verify /pa`).

With a certificate present the workflow signs the **application binaries and the
VST3s before packing**, then signs the finished installer — so the payload the
user runs is signed, not just the wrapper around it.

When no certificate is configured the job still succeeds, but the job summary
and the published release notes both state **UNSIGNED** explicitly. Do not treat
a green release job as evidence of a signature.

Note for users: an unsigned installer will show a SmartScreen "unknown
publisher" warning. The release notes say so automatically.

## After release

- [ ] Confirm the release page lists the installer `.exe` and every `.vst3`
      `.zip`, each with a SHA-256. The workflow attaches these; nothing is left
      for a human to upload.
- [ ] Announce the changelog and the GPL-3.0-or-later licensing.
- [ ] Keep `data/` (scales/styles/writers) and any bundled model notes current.
