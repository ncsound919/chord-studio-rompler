# Contributing to ChordStudio

Thanks for taking the time to help. This document covers the practical bits:
building, testing, the conventions, and how changes get reviewed.

By participating you agree to the [Code of Conduct](CODE_OF_CONDUCT.md).

## Getting set up

Follow the build steps in the [README](README.md). In short: you need Visual
Studio 2022 (Desktop C++), CMake ≥ 3.22, JUCE 8, and Node.js.

```powershell
cmake -S . -B build -DJUCE_DIR="C:/path/to/JUCE"
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

Before opening a pull request, run everything that your change can affect:

```powershell
# Native (if you touched Source/, plugins/, CMakeLists.txt)
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure

# Web UI (if you touched webui/)
cd webui
npm run typecheck
npm run lint
npm test
```

A pull request that leaves `ctest`, `tsc`, ESLint or Vitest red will not be
merged. CI runs the same commands; the C++ core also runs under
ThreadSanitizer and AddressSanitizer + UndefinedBehaviorSanitizer.

## Conventions

**C++** — C++17, JUCE style (4-space indent, `camelCase` members,
`juce::` types). The theory/DSP core under `Source/chords`, `Source/music`,
`Source/drums` and the FM engine is deliberately JUCE-free so it can be unit
tested with plain `g++`; keep it that way. The audio thread must not lock,
allocate, or touch the filesystem — cross-thread state goes through
`RtPublisher` snapshots.

**TypeScript/React** — strict `tsc`, ESLint with zero warnings allowed. Keep the
native boundary in `webui/src/lib/bridge.ts` typed; do not widen it to `any`.

**Comments** — explain *why*, not *what*. A comment justifying a non-obvious
decision or a workaround is welcome; a comment restating the code is not.

**Commits** — one logical change per commit, with a message that says what and
why. The repo uses two prefixes:

- `type(scope): summary` — `feat`, `fix`, `chore`, `docs`, `test`, `perf`,
  `refactor` (e.g. `feat(audio): enable ASIO device support`).
- `Phase <n>: summary` — for work that maps to a roadmap phase.

Do not commit generated output (`webui/dist/`, `webui/coverage/`, `build/`) or
local settings files.

## The native ↔ web seam

The UI and the host communicate through one routing table in
`Source/app/MainComponent_Bridge.cpp`, consumed from `webui/src/lib/bridge.ts`.

If your change needs a new native function:

1. Add it to the routing table **and** add its typed wrapper to `bridge.ts`.
2. Run `npm run gen:routes` (in `webui/`) to regenerate
   `webui/src/lib/nativeRoutes.generated.ts` from the C++ table — `call(name)`
   in `bridge.ts` is typed against it, so a typo or an unknown route is a
   compile error.
3. `webui/src/lib/bridgeContract.test.ts` reads the routing table in
   `Source/app/MainComponent_Bridge.cpp` and asserts the generated list matches,
   that each route is registered once, and that every name the UI calls is
   registered — so a drift fails CI instead of failing at runtime.
   `bridge.test.ts` additionally pins each call's name and argument order.
   CI runs `npm run check:routes` to enforce the generated file is current.

Never edit `webui/dist/` by hand; it is a build artefact.

## Adding a style, writer, or scale without a rebuild

Drop rows into `data/styles.csv` or `data/writers.csv` — see
[`docs/data-formats.md`](docs/data-formats.md). User data is additive: an `id`
that already exists is ignored, so a data file can extend the built-in set but
never silently redefine it. New scale rows are imported with
`scripts/import-scales.mjs`.

## Reporting bugs

A useful report has: what you did, what you expected, what happened, and the
exact build (commit hash, Debug/Release). For audio or crash issues, include
your audio device/driver and whether a plugin was loaded. A minimal reproduction
(a prompt + settings, or a file that fails to load) is worth more than a
paragraph of description.

Security issues (memory-safety, malicious-file handling) should be reported
privately to the maintainers rather than in a public issue.

## Licensing

ChordStudio is licensed under the GNU GPL-3.0-or-later; contributions are
accepted under that license. See [`LICENSE`](LICENSE). If you add third-party
code, it must be compatible with GPL-3.0-or-later and its notice must be
recorded (see `Source/audio/fm/NOTICE.md` for the pattern).
