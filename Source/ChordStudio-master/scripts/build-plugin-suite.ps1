<#
.SYNOPSIS
  Builds the ChordStudio plugin suite and stages the VST3 bundles where the host
  integration gate can find them.

.DESCRIPTION
  Builds Rompler (via the host tree, plugins-only), Aero Amp, Mixology and
  Supa Level from source, then copies each built VST3 bundle into
  plugins/audit/vst3. Point the gate at that folder and run it:

      scripts\build-plugin-suite.ps1
      $env:CHORDSTUDIO_PLUGIN_DIR = "$PWD\plugins\audit\vst3"
      $env:CHORDSTUDIO_REQUIRE_PLUGINS = "1"
      ctest --test-dir build-host-1.0 -C Release -R chord_host_plugins --output-on-failure

.PARAMETER JuceDir  JUCE checkout (default $env:JUCE_DIR, else C:/Users/User/Documents/JUCE).
#>
[CmdletBinding()]
param(
  [string] $JuceDir = $(if ($env:JUCE_DIR) { $env:JUCE_DIR } else { "C:/Users/User/Documents/JUCE" })
)
$ErrorActionPreference = "Stop"
$root  = Split-Path -Parent $PSScriptRoot
$stage = Join-Path $root "plugins/audit/vst3"
New-Item -ItemType Directory -Force -Path $stage | Out-Null

function Ensure-Ui([string] $ui) {
  if (Test-Path (Join-Path $ui "package.json") -and -not (Test-Path (Join-Path $ui "dist/index.html"))) {
    Write-Host "== npm ci/build: $ui"
    Push-Location $ui
    try {
      npm install --no-audit --no-fund; if ($LASTEXITCODE) { throw "npm install failed in $ui" }
      npm run build; if ($LASTEXITCODE) { throw "npm run build failed in $ui" }
    } finally { Pop-Location }
  }
}

function Stage([string] $searchDir, [string] $bundle) {
  $found = Get-ChildItem $searchDir -Recurse -Directory -Filter $bundle -ErrorAction SilentlyContinue |
           Where-Object { $_.FullName -match "Release" } | Select-Object -First 1
  if (-not $found) { throw "built bundle '$bundle' not found under $searchDir" }
  Copy-Item -Recurse -Force $found.FullName (Join-Path $stage $bundle)
  Write-Host "staged $bundle"
}

# --- Rompler: built from the host tree (its CMakeLists is a fragment) ---------
$rpHostBuild = Join-Path $root "build-plugins"
if (-not (Test-Path (Join-Path $rpHostBuild "CMakeCache.txt"))) {
  Write-Host "== configure host tree (plugins only)"
  cmake -S $root -B $rpHostBuild -G "Visual Studio 17 2022" -A x64 `
        -DJUCE_DIR="$JuceDir" -DCHORDSTUDIO_BUILD_PLUGINS=ON -DCHORDSTUDIO_BUILD_WEBUI=OFF
  if ($LASTEXITCODE) { throw "host configure failed" }
}
Write-Host "== build Rompler"
cmake --build $rpHostBuild --config Release --target Rompler_VST3
if ($LASTEXITCODE) { throw "Rompler build failed" }
Stage (Join-Path $rpHostBuild "plugins/Rompler") "Chord Studio Rompler.vst3"

# --- Aero Amp, Mixology, Supa Level: standalone projects ---------------------
$plugins = @(
  @{ n = "aero-amp";  target = "AeroAmp_VST3";   bundle = "Aero Amp.vst3" },
  @{ n = "mixology";  target = "Mixology_VST3";  bundle = "Mixology.vst3" },
  @{ n = "supalevel"; target = "SupaLevel_VST3"; bundle = "Supa Level.vst3" }
)

foreach ($p in $plugins) {
  $dir = Join-Path $root "plugins/$($p.n)"
  Ensure-Ui (Join-Path $dir "ui")
  $bd = Join-Path $dir "build"
  if (-not (Test-Path (Join-Path $bd "CMakeCache.txt"))) {
    Write-Host "== configure $($p.n)"
    cmake -S $dir -B $bd -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="$JuceDir"
    if ($LASTEXITCODE) { throw "$($p.n) configure failed" }
  }
  Write-Host "== build $($p.n)"
  cmake --build $bd --config Release --target $($p.target)
  if ($LASTEXITCODE) { throw "$($p.n) build failed" }
  Stage $bd $p.bundle
}

Write-Host "plugin suite staged into $stage"
