<#
.SYNOPSIS
  Builds the Rompler and the six Overlay FX VST3s from current source, refuses
  stale binaries, runs pluginval (strictness 5) on each, and writes a report.

.PARAMETER JuceDir     JUCE checkout (default: $env:JUCE_DIR, else C:/Users/User/Documents/JUCE).
.PARAMETER Pluginval   Path to pluginval.exe (default: first one on PATH).
.PARAMETER SkipBuild   Test the binaries already present; still fails if any is older than its sources.
.PARAMETER Strictness  pluginval level (default 5).

Output: reports/plugins-verify/<plugin>.log and reports/plugins-verify/report.json
Exit code is non-zero if any plugin fails to build, is stale, or fails pluginval.
#>
[CmdletBinding()]
param(
  [string] $JuceDir = $(if ($env:JUCE_DIR) { $env:JUCE_DIR } else { "C:/Users/User/Documents/JUCE" }),
  [string] $Pluginval = "",
  [switch] $SkipBuild,
  [int] $Strictness = 5
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$out  = Join-Path $root "reports/plugins-verify"
New-Item -ItemType Directory -Force -Path $out | Out-Null

if (-not $Pluginval) {
  $cmd = Get-Command pluginval.exe -ErrorAction SilentlyContinue
  if ($cmd) { $Pluginval = $cmd.Source }
}
if (-not $Pluginval -or -not (Test-Path $Pluginval)) { throw "pluginval.exe not found. Pass -Pluginval <path>." }

$ov = Join-Path $root "plugins/overlay-fx"

# --- web UIs must be built before the native build embeds them -----------------
if (-not $SkipBuild) {
  foreach ($ui in @("$ov/ui", "$root/plugins/Rompler/webui")) {
    Write-Host "== npm ci/build: $ui"
    Push-Location $ui
    try { npm ci --no-audit --no-fund; if ($LASTEXITCODE) { throw "npm ci failed in $ui" }
          npm run build; if ($LASTEXITCODE) { throw "npm run build failed in $ui" } }
    finally { Pop-Location }
  }
}

# name, build dir, cmake source dir, target, source dirs (for staleness), bundle name
$plugins = @(
  @{ n="Rompler";          bd="$root/build-plugins";  src=$root; t="Rompler_VST3";               s=@("$root/plugins/Rompler/Source","$root/plugins/Rompler/webui/dist"); b="Chord Studio Rompler.vst3" },
  @{ n="ChannelStrip";     bd="$ov/build"; src=$ov; t="OverlayChannelStrip_VST3"; s=@("$ov/plugins/overlay_channel_strip/Source","$ov/libs/fx_core","$ov/ui/dist"); b="Overlay Channel Strip.vst3" },
  @{ n="Modulator";        bd="$ov/build"; src=$ov; t="OverlayModulator_VST3";    s=@("$ov/plugins/overlay_modulator/Source","$ov/libs/fx_core","$ov/ui/dist");       b="Overlay Modulator.vst3" },
  @{ n="LoFi";             bd="$ov/build"; src=$ov; t="OverlayRetroColor_VST3";   s=@("$ov/plugins/overlay_retro_color/Source","$ov/libs/fx_core","$ov/ui/dist");    b="Overlay Lo-Fi.vst3" },
  @{ n="Master";           bd="$ov/build"; src=$ov; t="OverlayMaster_VST3";       s=@("$ov/plugins/overlay_master/Source","$ov/libs/fx_core","$ov/ui/dist");        b="Overlay Master.vst3" },
  @{ n="Reverb";           bd="$ov/build"; src=$ov; t="OverlayReverb_VST3";       s=@("$ov/plugins/overlay_reverb/Source","$ov/libs/fx_core","$ov/ui/dist");        b="Overlay Reverb.vst3" },
  @{ n="Delay";            bd="$ov/build"; src=$ov; t="OverlayDelay_VST3";        s=@("$ov/plugins/overlay_delay/Source","$ov/libs/fx_core","$ov/ui/dist");         b="Overlay Delay.vst3" }
)

# --- configure + build ---------------------------------------------------------
if (-not $SkipBuild) {
  Write-Host "== configure overlay-fx"
  cmake -S $ov -B "$ov/build" -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="$JuceDir"
  if ($LASTEXITCODE) { throw "overlay-fx configure failed" }
  Write-Host "== configure Rompler (host tree, plugins only)"
  cmake -S $root -B "$root/build-plugins" -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="$JuceDir" -DCHORDSTUDIO_BUILD_PLUGINS=ON
  if ($LASTEXITCODE) { throw "host configure failed" }
}

$results = @()
foreach ($p in $plugins) {
  $r = [ordered]@{ plugin=$p.n; built=$false; stale=$false; pluginval=$false; note="" }
  try {
    if (-not $SkipBuild) {
      Write-Host "== build $($p.t)"
      cmake --build $p.bd --config Release --target $p.t
      if ($LASTEXITCODE) { throw "build failed" }
    }
    $bundle = Get-ChildItem $p.bd -Recurse -Directory -Filter $p.b |
              Where-Object { $_.FullName -match "Release" -and $_.FullName -notmatch "vst3_helper|_SharedCode" } | Select-Object -First 1
    if (-not $bundle) { throw "bundle $($p.b) not found" }
    $bin = Get-ChildItem $bundle.FullName -Recurse -File -Filter "*.vst3" | Select-Object -First 1
    $r.built = $true
    $newest = $p.s | ForEach-Object { if (Test-Path $_) { Get-ChildItem $_ -Recurse -File -ErrorAction SilentlyContinue } } |
              Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($newest -and $newest.LastWriteTime -gt $bin.LastWriteTime) {
      $r.stale = $true; throw "STALE: $($newest.FullName) is newer than the binary"
    }
    $log = Join-Path $out "$($p.n).log"
    & $Pluginval --strictness-level $Strictness --validate-in-process --validate $bundle.FullName *> $log
    $r.pluginval = ($LASTEXITCODE -eq 0)
    if (-not $r.pluginval) { $r.note = "pluginval exit $LASTEXITCODE (see $log)" }
  } catch { $r.note = "$_" }
  $results += [pscustomobject]$r
  Write-Host ("{0,-14} built={1} stale={2} pluginval={3} {4}" -f $r.plugin,$r.built,$r.stale,$r.pluginval,$r.note)
}

$results | ConvertTo-Json | Set-Content (Join-Path $out "report.json")
$bad = $results | Where-Object { -not $_.built -or $_.stale -or -not $_.pluginval }
if ($bad) { Write-Host "FAILED: $($bad.plugin -join ', ')"; exit 1 }
Write-Host "ALL 7 PLUGINS BUILT, FRESH, AND PASS pluginval $Strictness"
