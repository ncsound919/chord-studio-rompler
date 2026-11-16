<#
.SYNOPSIS
  Runs every ChordStudio test lane with a numbered step counter and per-step timer.

.DESCRIPTION
  One entry point for the whole test matrix, so a run has a single ordered
  answer to "did it pass, and how long did each part take". Prints a numbered
  banner before each lane, its elapsed time after, then a summary table and a
  machine-readable JSON report.

  Why this exists rather than loose npm/ctest calls: the C++ suite is ~700 s
  and chord_journeys alone is ~420 s, so a failure deep in the run used to
  surface with no idea which lane was still going. The step counter is the
  answer to that.

  Lanes run in-process, not as background jobs, so output streams as it is
  produced. ctest already prints per-test progress and vitest prints per-file
  progress, which is the live progress signal; a job wrapper would only add a
  poll loop and buffer everything to the end of the lane.

.PARAMETER SkipBuild
  Skip the CMake build step and test the binaries already present.

  This is a foot-gun and is now guarded. Off by default: testing a stale build
  is worse than not testing, because the result describes code that is not in
  the tree — which is exactly what happened on 2026-10-04, when ctest reported
  8/8 against binaries four days older than the sources
  (Coding lessons/2026-10-05-stale-binaries-made-a-green-suite-describe-deleted-code.md).
  With the cpp lane selected and -SkipBuild set, the script compares each test
  binary's LastWriteTime against the newest file under Source/ and refuses to
  run when a source is newer, naming the stale binary. Pass -AllowStaleBuild to
  override deliberately; the JSON report then records staleBuild: true.

.PARAMETER AllowStaleBuild
  Run the cpp lane with -SkipBuild even when a source file is newer than the
  test binaries. Off by default. Exists so the guard can be bypassed
  deliberately and visibly rather than by editing the script.

.PARAMETER Lanes
  Which lanes to run. Defaults to every lane: cpp, webui, automix, console-ui.
  There is no `js` lane — an earlier version of this help text advertised one and
  `-Lanes js` failed at runtime with "No valid lanes selected". The three JS
  lanes are named individually: -Lanes webui,automix,console-ui.

.PARAMETER Filter
  A ctest -R regex, forwarded to the C++ lane, to run one C++ suite at a time.

.PARAMETER JsonPath
  Where to write the JSON report. Defaults to reports/test-run.json.

.EXAMPLE
  ./scripts/run-tests.ps1
  ./scripts/run-tests.ps1 -Lanes webui,automix,console-ui
  ./scripts/run-tests.ps1 -Filter chord_theory
  ./scripts/run-tests.ps1 -SkipBuild -Filter chord_theory
#>
[CmdletBinding()]
param(
  [switch] $SkipBuild,
  [switch] $AllowStaleBuild,
  [string[]] $Lanes = @('cpp', 'webui', 'automix', 'console-ui'),
  [string] $Filter,
  [string] $BuildDir = 'build-local',
  [string] $Config = 'Release',
  [string] $JsonPath = 'reports/test-run.json'
)

$ErrorActionPreference = 'Continue'
$repoRoot = Split-Path -Parent $PSScriptRoot

# Lane table: the single source of truth the summary and the CI matrix both
# read, so they cannot drift apart.
$laneTable = [ordered]@{
  'cpp'        = @{ dir = $null;              label = 'C++ suites (ctest)'  }
  'webui'      = @{ dir = 'webui';            label = 'webui (vitest)'     }
  'automix'    = @{ dir = 'packages/automix'; label = 'automix (vitest)'    }
  'console-ui' = @{ dir = 'console-ui';       label = 'console-ui (vitest)' }
}

$results = New-Object System.Collections.Generic.List[object]
$startedAt = Get-Date
$overall = [Diagnostics.Stopwatch]::StartNew()
$step = 0

function Write-StepBanner {
  param([int] $Index, [int] $Total, [string] $Label)
  Write-Host ''
  Write-Host ('=' * 72) -ForegroundColor DarkGray
  Write-Host ("STEP {0}/{1}  {2}" -f $Index, $Total, $Label) -ForegroundColor Cyan
  Write-Host ('=' * 72) -ForegroundColor DarkGray
}

function Invoke-Lane {
  param([string] $Name, [hashtable] $Spec, [int] $Index, [int] $Total)

  $label = $Spec.label
  $cwd = if ($Spec.dir) { Join-Path $repoRoot $Spec.dir } else { $repoRoot }
  Push-Location $cwd
  $watch = [Diagnostics.Stopwatch]::StartNew()
  $code = 1

  try {
    switch ($Name) {
      'cpp' {
        if (-not $SkipBuild) {
          # Test targets only. The GUI app target is not needed to test and
          # building it dominates the wall clock.
          $targets = @(
            'ChordTheoryTests', 'ChordMidiTests', 'ChordAudioSafetyTests',
            'ChordDrumTests', 'ChordProjectTests', 'ChordScannerTests',
            'ChordJourneyTests'
          )
          & cmake --build (Join-Path $repoRoot $BuildDir) --config $Config --target $targets --parallel 8
          if ($LASTEXITCODE -ne 0) {
            throw "build failed with exit code $LASTEXITCODE"
          }
        }
        # `--no-tests=error` is load-bearing. Without it ctest exits 0 when the
        # -R filter matches NOTHING: measured on 2026-10-05,
        # `ctest -R NoSuchTestZZZ` returns exit 0 and prints "No tests were
        # found!!!". So `-Filter chord_tehory` (one typo) produced a green lane
        # that ran zero tests — a pass reporting nothing, which is worse than a
        # failure because it is believed. With the flag it exits 8.
        $ctestArgs = @(
          '--test-dir', (Join-Path $repoRoot $BuildDir),
          '-C', $Config,
          '--output-on-failure',
          '--no-tests=error'
        )
        if ($Filter) { $ctestArgs += @('-R', $Filter) }
        & ctest @ctestArgs
        $code = $LASTEXITCODE
        if ($code -eq 8 -and $Filter) {
          throw "ctest matched no tests for -Filter '$Filter' (exit 8). The filter is wrong; the lane did not run."
        }
      }
      default {
        & npm test
        $code = $LASTEXITCODE
      }
    }
  }
  catch {
    Write-Host $_ -ForegroundColor Red
    $code = 1
  }
  finally {
    Pop-Location
    $watch.Stop()
  }

  $status = if ($code -eq 0) { 'pass' } else { 'FAIL' }
  $colour = if ($code -eq 0) { 'Green' } else { 'Red' }
  Write-Host ("STEP {0}/{1} {2,-6} {3,8:n1}s" -f $Index, $Total, $status, $watch.Elapsed.TotalSeconds) -ForegroundColor $colour

  $results.Add([pscustomobject]@{
    step     = $Index
    lane     = $Name
    label    = $label
    exitCode = $code
    ok       = ($code -eq 0)
    seconds  = [math]::Round($watch.Elapsed.TotalSeconds, 1)
  })
}

$selected = @($Lanes | Where-Object { $laneTable.Contains($_) })
if ($selected.Count -eq 0) {
  throw "No valid lanes selected. Valid: $($laneTable.Keys -join ', ')"
}
# An unrecognised lane is reported rather than dropped. `-Lanes js` used to fail
# with the generic "No valid lanes selected", which reads like the script is
# broken; naming the typo is the whole difference.
$unknown = @($Lanes | Where-Object { -not $laneTable.Contains($_) })
if ($unknown.Count -gt 0) {
  Write-Warning "Ignoring unknown lane(s): $($unknown -join ', '). Valid lanes: $($laneTable.Keys -join ', ')"
}

# ── Stale-build guard ────────────────────────────────────────────────────────
# `-SkipBuild` on the cpp lane runs test binaries that may predate the sources.
# On 2026-10-04 that produced ctest 8/8 against four-day-old binaries, so the
# green result described code no longer in the tree. Nothing in the script
# noticed. This compares mtimes and refuses, because a green suite over stale
# binaries is worse than no suite: it is a false pass.
$staleBuild = $false
if ($SkipBuild -and ($selected -contains 'cpp')) {
  $buildAbs = Join-Path $repoRoot $BuildDir
  if (-not (Test-Path -LiteralPath $buildAbs)) {
    throw "-SkipBuild was passed but the build dir does not exist: $buildAbs. Build first, or drop -SkipBuild."
  }
  $binaries = Get-ChildItem -Path $buildAbs -Recurse -File -Filter '*Tests.exe' -ErrorAction SilentlyContinue
  if (-not $binaries -or $binaries.Count -eq 0) {
    throw "-SkipBuild was passed but no *Tests.exe was found under $buildAbs. There is nothing to test."
  }
  $newestSource = Get-ChildItem -Path (Join-Path $repoRoot 'Source') -Recurse -File -Include '*.cpp', '*.h', '*.hpp' -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
  $oldestBinary = $binaries | Sort-Object LastWriteTime | Select-Object -First 1
  if ($newestSource -and $oldestBinary -and $newestSource.LastWriteTime -gt $oldestBinary.LastWriteTime) {
    $msg = ("STALE BUILD: {0} (newest source) is newer than {1} (oldest test binary)." -f `
        $newestSource.Name, $oldestBinary.Name) +
      " Testing these binaries describes code that is not in the tree." +
      " Rebuild, or pass -AllowStaleBuild to run anyway."
    if (-not $AllowStaleBuild) { throw $msg }
    $staleBuild = $true
    Write-Warning $msg
  }
}

Write-Host ''
Write-Host ("ChordStudio test run - {0} lane(s): {1}" -f $selected.Count, ($selected -join ', ')) -ForegroundColor White
Write-Host ("Build dir: {0} ({1}){2}{3}" -f $BuildDir, $Config, $(if ($SkipBuild) { '  [SkipBuild]' } else { '' }), $(if ($staleBuild) { '  [STALE - allowed]' } else { '' })) -ForegroundColor $(if ($staleBuild) { 'Yellow' } else { 'DarkGray' })

foreach ($name in $selected) {
  $step++
  Write-StepBanner -Index $step -Total $selected.Count -Label $laneTable[$name].label
  Invoke-Lane -Name $name -Spec $laneTable[$name] -Index $step -Total $selected.Count
}

$overall.Stop()

Write-Host ''
Write-Host ('=' * 72) -ForegroundColor DarkGray
Write-Host 'SUMMARY' -ForegroundColor White
Write-Host ('=' * 72) -ForegroundColor DarkGray
foreach ($r in $results) {
  Write-Host ("  {0,2}. {1,-12} {2,-6} {3,8:n1}s  {4}" -f `
    $r.step, $r.lane, $(if ($r.ok) { 'pass' } else { 'FAIL' }), $r.seconds, $r.label) `
    -ForegroundColor $(if ($r.ok) { 'Gray' } else { 'Red' })
}
Write-Host ('-' * 72)
$passedCount = @($results | Where-Object { $_.ok }).Count
Write-Host ("  total {0:n1}s   passed {1}/{2}" -f $overall.Elapsed.TotalSeconds, $passedCount, $results.Count) -ForegroundColor White

$failed = @($results | Where-Object { -not $_.ok })
$report = [pscustomobject]@{
  startedAt     = $startedAt.ToUniversalTime().ToString('o')
  totalSeconds  = [math]::Round($overall.Elapsed.TotalSeconds, 1)
  passed        = $passedCount
  total         = $results.Count
  ok            = ($failed.Count -eq 0)
  # A pass produced against binaries older than the sources is not the same claim
  # as a pass over the current tree, so it is recorded in the machine-readable
  # report rather than left to whoever reads the console.
  staleBuild    = $staleBuild
  lanes         = $results
}

$jsonFull = Join-Path $repoRoot $JsonPath
$jsonDir = Split-Path -Parent $jsonFull
if ($jsonDir -and -not (Test-Path $jsonDir)) {
  New-Item -ItemType Directory -Force -Path $jsonDir | Out-Null
}
$report | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $jsonFull
Write-Host ("  report: {0}" -f $JsonPath) -ForegroundColor DarkGray

if ($failed.Count -gt 0) {
  Write-Host ''
  Write-Host ("FAILED: {0}" -f (($failed | ForEach-Object lane) -join ', ')) -ForegroundColor Red
  exit 1
}
exit 0