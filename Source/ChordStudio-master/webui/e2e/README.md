# End-to-end tests (Playwright)

These drive the **real** ChordStudio app. Playwright launches the built
executable with WebView2 remote debugging enabled, attaches to the embedded page
over CDP, and asserts how the native-backed UI responds — the state, generation
and MIDI device list all come from the C++ engine, not a mock.

## Run

```
cd webui
npm run test:e2e
```

Requirements:

1. The app is built: `cmake --build build --config Debug` (from the repo root).
2. Nothing else is holding port 9222.

Nothing is installed via `npx playwright install` — `connectOverCDP` attaches to
the app's own WebView2, it does not launch a browser.

## Important: rebuild the embedded UI first

The app serves `webui/dist` from embedded `BinaryData`, not the dev source. After
changing anything under `webui/src`, rebuild and re-embed before the E2E run:

```
cd webui && npm run build
cd .. && cmake -S . -B build && cmake --build build --config Debug
```

(A CMake reconfigure is needed because the embedded file list is generated at
configure time.)

## Environment overrides

- `CHORDSTUDIO_EXE` — path to the app (defaults to the Debug build).
- `CHORDSTUDIO_CDP_PORT` — DevTools port (default 9222).

## Notes

- Screenshots land in `e2e/artifacts/` (git-ignored), so a run gives you a
  visual record of what the software actually rendered.
- On failure, Playwright writes a trace under `test-results/`; open it with
  `npx playwright show-trace test-results/<test>/trace.zip`.
- These need Windows + the built app, so they are not part of the Ubuntu CI job.
  Wiring them into the Windows CI job is a follow-up (the app must run headful).

## `layout.spec.ts` �?" the layout regression fence

The shell is `html,body,#root{height:100%}` with `body{overflow:hidden}`, so a
panel that is too tall does not scroll the page �?" it silently starves its
siblings, and anything pushed past the fold is clipped with no gesture that can
reach it. A jsdom test cannot see this (there is no layout engine in jsdom), so
it is asserted here against the real WebView2.

It fails when either holds:

1. The workspace pane (the last child of the shell's flex column) is under
   `MIN_PANE_H` (200px). Measured 2026-10-15, before the fix: the Compose
   workspace was a **24px-tall** pane holding 14 screens of content.
2. Any interactive control is off-screen **and** has no scrollable ancestor, so
   no scroll can reveal it. Before the fix: `Plugin UI` and `Play selected
   chord` on Compose.

It prints one line per tab (`pane=<px> content=<px> unreachable=<n>`) so a
failure names the broken screen. Both assertions were negative-controlled:
raising `MIN_PANE_H` to 600 fails every tab, and the pre-fix build fails on the
two Compose controls.

### Ad-hoc layout audit

`scripts/audit-layout.mjs` is the same measurement as a one-shot report, for
when you want the numbers without a full test run:

```
# attach to a running app
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=9223"
# launch the app, then:
node scripts/audit-layout.mjs --cdp http://127.0.0.1:9223 --shots <dir>
```

The app has no browser fallback (a plain browser gets "Could not reach the audio
engine"), so this must run against the app's own WebView2 over CDP.
