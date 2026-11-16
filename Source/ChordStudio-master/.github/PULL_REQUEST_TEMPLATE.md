## What this PR does

<!-- One or two sentences. Link the issue if there is one. -->

## How it was tested

<!-- Be concrete. "Builds" is not a test. -->

- [ ] `cmake --build build --config Debug` succeeds
- [ ] `ctest --test-dir build -C Debug` passes (list which suites)
- [ ] `cd webui && npm run typecheck && npm run lint && npm test` passes
- [ ] If a plugin target changed: `pluginval` run against the built `.vst3`
- [ ] Smoke-tested the affected subsystem by hand (describe what you did)

## Checklist

- [ ] One logical change; the commit message explains *why*, not just *what*
- [ ] New behaviour has a test, or the PR says why one isn't practical
- [ ] No secrets, credentials or machine-specific paths added
- [ ] If a file format changed, its version was bumped and the docs updated
- [ ] Touched only this job's files (see `JOB-*.md`) or coordinated the cross-job change
