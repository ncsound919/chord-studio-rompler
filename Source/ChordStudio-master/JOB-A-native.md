# Job A — Native, stability, and release

Owner: one AI (native / C++ / build).
**Writes:** `Source/**`, `plugins/**`, `CMakeLists.txt`, `.github/**`,
`installer/**`, `scripts/**`, `data/**`, `JOB-A-native.md`.
**Never writes:** `webui/**`, `docs/**`, `README.md`, `ROADMAP*.md` —
those belong to Job B.

Goal: make the native app trustworthy and shippable. This is where the
crash/data-loss and install risk lives.

---

## A1. CI baseline (do first, S)

- [x] Pin `JUCE_REF` in `.github/workflows/ci.yml` to a released JUCE tag.
      Done 2026-09-20: pinned to `8.0.14`, the version built against locally.
- [x] Confirm the core sanitizer matrix (TSan / ASan+UBSan) and the Windows
      app+`ctest` job stay green; treat a red sanitizer as a release blocker.
      Done 2026-09-21: CI run `35547191270` is fully green — core plain/thread/
      asan+ubsan, web UI, Windows build + `ctest`, pluginval and the version
      guard. (Getting there needed two fixes; see "CI stabilization" below.)
- [x] Add `pluginval` as a CI step for each `plugins/*` target.
      Done 2026-09-20: Windows job downloads pluginval `v1.0.4` and validates
      every built `.vst3` at strictness 5 (`--validate-in-process`, per
      pluginval's documented CI recipe). Expect Rompler to need fixes the first
      time this runs — that is A4.


## A2. Correctness hardening (M-L)

- [x] **Malformed-input corpus.** Done 2026-09-20. `.xpm`/`.csk` cases
      (missing / empty / binary garbage / wrong root / truncated / oversized)
      and a `.csk` save→load round-trip live in `Source/tests/DrumTests.cpp`.
      Project + `.progression` cases live in `Source/tests/ProjectTests.cpp`
      (new `ChordProjectTests` target, registered as `chord_project`). The
      `.progression` parser was extracted to `cs::parseProgression`
      (`Source/music/ProgressionIo.{h,cpp}`) so the untrusted path is a tested
      function rather than logic inside a file-dialog callback.
- [x] **Project format versioning.** Done 2026-09-20: `AudioEngine` gained
      `kProjectFormatVersion`; `applyProjectState` returns `bool` and
      **reject-forwards** (a newer `version` is refused before any state
      changes); `ProjectIoController::loadProject` surfaces the message.
- [x] **Real-time-safety audit.** Done 2026-09-20 (inspection). The audio
      callback (`AudioEngine::audioDeviceIOCallbackWithContext` → `renderGraph`)
      holds only a non-blocking `ScopedTryLock`, has `ScopedNoDenormals`, and
      performs no allocation, lock, file I/O or dynamic-object work. The only
      cross-thread channel is `RtPublisher`, whose audio-thread side is a single
      atomic acquire of a raw pointer — no `shared_ptr` refcount on the audio
      thread. One documented residual: `mixBuffer.setSize(..., avoidReallocating=true)`
      can allocate if a device block exceeds the prepared maximum; guarded by
      `jassert` in debug and bounded by the prepared size in release.
- [x] **Scanner isolation.** Done 2026-09-20. The host already re-runs a crashed
      batch one file at a time and blacklists the offender; the gap was that a
      *hanging* plugin kept the scanner alive with stdout open, defeating the
      host's 180 s wait (it drains stdout first). Added an idle watchdog to
      `Source/tools/ScannerMain.cpp`: exits hard (code 3) if no file completes
      within `CHORDSTUDIO_SCANNER_TIMEOUT_MS` (default 120 s), which the host
      sees as a crashed batch and isolates. Residual: the automated test needs a
      deliberately-hanging fixture plugin, which is its own build target — not
      built yet.
- [x] **Soak test.** Done 2026-09-20: 10-pass repeated offline render in
      `ChordProjectTests` asserting every pass completes and produces a valid
      WAV. RSS watching is manual (JUCE core has no portable process-memory
      reader).



## A3. Release engineering (M-L, depends on A1)

- [x] **Single version source.** Done 2026-09-20: `webui/package.json` aligned
      to 0.3.0; CMake remains the source of truth and a new `meta` CI job fails
      if the two strings differ. The `Release` workflow reads the version from
      `CMakeLists.txt` and rejects a tag that doesn't match it.
- [x] **Installer.** Done 2026-09-20: `installer/ChordStudio.iss` (Inno Setup)
      packages the app, the scanner and `data/`, optionally bundling the WebView2
      bootstrapper and the VC++ runtime. Built unsigned by the `Release`
      workflow; Inno Setup chosen as the pragmatic default (MSIX can follow).
- [x] **Code signing — decided: unsigned for 1.0.** The `Release` workflow signs
      when `WINDOWS_CERT_PFX_BASE64` / `WINDOWS_CERT_PASSWORD` secrets are
      present and skips otherwise. A certificate is a post-1.0 follow-up; see
      `docs/release-checklist.md`.
- [x] **Release workflow.** Done 2026-09-20: `.github/workflows/release.yml`
      triggers on a `v*` tag, builds webui + Release app, runs `ctest`, packages
      the installer and the VST3, and uploads them.
- [x] **Crash reporting.** Done 2026-09-20: `Source/CrashHandler.{h,cpp}` installs
      a `SetUnhandledExceptionFilter` that writes a minidump to
      `%APPDATA%\Chord Studio\crashes\`. A hosted service is a separate decision.
- [x] **CHANGELOG + release checklist.** Done 2026-09-20: `CHANGELOG.md`
      (Keep a Changelog) and `docs/release-checklist.md`.

## A4. Plugin suite / Phase 3 (L, blocked on a product decision)

- [x] Validate the existing `plugins/Rompler` (VST3 instrument) with
      `pluginval` and fix whatever it flags. Done 2026-09-21: passes
      `--strictness-level 5` (exit 0, verified locally and in CI). The first CI
      failure was a harness bug, not the plugin — see "CI stabilization".
- [ ] If the owner scopes a mixing suite: LUFS meter (DSP already in
      `Source/audio/Loudness.cpp`) → EQ → compressor/limiter → saturation, each
      its own target + `pluginval` gate.
- [ ] Decide whether plugins link `chord_theory` or stay standalone.

## A5. Platform scope (L, blocked on a product decision)

- [ ] If Windows-only for 1.0: document that, and pin the minimum Windows /
      WebView2 requirements.
- [ ] If macOS is in scope: treat it as its own milestone (WebKit backend,
      AU/VST3, notarisation, installer) — not a checkbox.

## Acceptance for Job A

- A tagged release build produces a **signed installer** that installs and
  runs on a clean Windows VM.
- Malformed-input corpus, project round-trip, scanner-isolation and soak tests
  are green; no ASan/TSan findings on the audio path.
- `pluginval` passes for every shipped plugin.

## Needs from Job B

- Nothing blocking A1-A3. If A3's version-injection needs a webui consumer,
  record it here and coordinate instead of editing `webui/**` yourself.

## Audit fixes (2026-09-20)

Post-A2 adversarial audit findings, fixed:

- **Partial project reset (W4).** `applyProjectState` now resets every track
  (gain/pan/name/routing/synth/instrument/inserts) before applying, so a file
  that omits a track no longer inherits the previous project's state. Test 4 in
  `ProjectTests.cpp` covers it.
- **Root + version reporting (I3).** `applyProjectState` returns a
  `ProjectLoadResult` (`ok` / `notAProject` / `tooNew`) and checks
  `hasTagName("project")`; the reject test now carries a `<track>` so "changed
  nothing" is a real assertion.
- **`importXpm` size cap (W6).** Same 32 MB pre-parse cap as `loadDrumKit`;
  the corpus now tests an oversized `.xpm` as well as `.csk`.
- **Scanner budget (W1/W2).** The host passes `--timeout-ms=150000` (below its
  own 180 s wait, so the watchdog is what fires) and the scanner resets its idle
  clock at file start as well as completion, and writes a diagnostic to stderr
  before `_Exit(3)`.
- **Soak is real (W7).** Now asserts deterministic byte-identical renders and
  non-silent output, not just a pass count.
- **CI (W8/I1/I4).** pluginval download is SHA256-pinned
  (`C08E61CE…C715AB`) and its logs are uploaded; `ChordMidiTests` is back in the
  warnings foreach; the webui job runs `npm run test:coverage` so the coverage
  floor is an actual gate.
- **Issue/PR templates** added under `.github/` (Job B's request).

Deferred, with reason:
- Automated scanner hang-fixture test — needs a deliberately-hanging VST3
  fixture target.
- Sanitizer coverage for `cs::parseProgression` — it depends on `juce::var`, so
  it can't join the JUCE-free core sanitizer job as-is.
- The three hand-maintained engine source lists (`ChordStudio`,
  `ChordStudioProbe`, `ChordProjectTests`) could become one object library to
  stop drift; left alone to avoid a build-graph refactor in this pass.

## A3 audit fixes (2026-09-20)

- **CRITICAL: the minidump was never written.** `MiniDumpWriteDump` takes a
  Win32 `HANDLE`, but the code passed a CRT `FILE*` (which implicitly converts
  to `void*`, so it compiled and silently returned FALSE). Now opens the dump
  with `CreateFileW` and closes it with `CloseHandle`.
- **Crash-handler robustness.** Added a re-entrancy guard, precompute the crash
  directory on a healthy thread (no allocation in the filter), filename includes
  the PID, and `SetErrorMode(SEM_NOGPFAULTERRORBOX)` so no modal box blocks the
  exit. Residual: an in-process dump on the crashing thread can deadlock if the
  fault happened under the loader lock (common for a VST3 host); a child-process
  writer is a post-1.0 follow-up.
- **Prerequisite supply chain.** The WebView2 bootstrapper and VC++ redist are
  evergreen downloads, so a fixed hash would go stale; the release workflow now
  verifies their Microsoft Authenticode signature instead of shipping them
  unverified.
- **Release workflow hardening.** Anchored the version extraction; guard the
  signing step against an empty glob; robust `ISCC.exe` lookup instead of a
  hard-coded version path; create `dist/`; added the `pluginval` gate so the
  shipping build is validated like CI.
- **BOMs.** Stripped stray UTF-8 BOMs from 7 files (including `ci.yml`, which
  the audit flagged as risking the required checks gate).
- **Installer.** Added `MinVersion=10.0` (WebView2 needs Windows 10+).
- **`.gitignore`.** Added `dist/` and `installer/prereqs/`.

## CI stabilization (2026-09-21)

The first real CI run (`35542615708`) was red on three counts; all three are
fixed and CI is green (`35547191270`):

- **Core sanitizer jobs (GCC 13 `-Wdangling-reference`).** All three matrix
  entries failed to compile `TheoryTests.cpp` under `-Wextra -Werror`.
  `nodeSetForScale` returns a reference into a function-local static cache, never
  into its argument, so this is the documented false positive; it is now marked
  with GCC's recommended `gnu::no_dangling` attribute (`Harmony.h`) and the four
  literal-argument test bindings copy by value.
- **Windows app job (WebView2 not found).** The runner has no WebView2 SDK, which
  `juce_add_gui_app(... NEEDS_WEBVIEW2)` requires. `ci.yml` and `release.yml` now
  fetch the pinned `Microsoft.Web.WebView2 1.0.3485.44` package and pass
  `JUCE_WEBVIEW2_PACKAGE_LOCATION` (JUCE's `FindWebView2.cmake` reads it).
- **pluginval exit code.** pluginval is a GUI-subsystem binary, so PowerShell's
  `& $exe` returned before validation finished and never set `$LASTEXITCODE`,
  failing the step even though pluginval logged `SUCCESS`. Both workflows now use
  `Start-Process -Wait -PassThru` and check the real exit code.

Deferred: the E2E step is wired into the Windows job but non-blocking until it
proves stable on a hosted runner (no audio/MIDI hardware there); see
`.github/workflows/ci.yml`.
