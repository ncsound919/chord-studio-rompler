<#
.SYNOPSIS
    Stages every built ChordStudio suite VST3 into the per-user VST3 folder.

.DESCRIPTION
    Walks each plugin project's build-audit tree for *.vst3 bundles and copies
    them to %LOCALAPPDATA%\Programs\Common\VST3\ChordStudio. That path is one of
    the locations VST3 hosts scan by default and, unlike %COMMONPROGRAMFILES%
    \VST3, it does not need administrator rights.

    Bundles are copied, not moved: the build tree stays usable for testing.
    Re-running replaces an existing bundle of the same name.

.PARAMETER Destination
    Override the target folder (defaults to the per-user VST3 path above).

.PARAMETER Clean
    Remove the destination suite folder first, so a stale bundle whose name
    changed cannot linger.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File install-suite.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File install-suite.ps1 -WhatIf
#>
[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string] $Destination,
    [switch] $Clean
)

$ErrorActionPreference = 'Stop'

$pluginRoot = $PSScriptRoot

if (-not $Destination) {
    $Destination = Join-Path $env:LOCALAPPDATA 'Programs\Common\VST3\ChordStudio'
}

if ($Clean -and (Test-Path $Destination)) {
    if ($PSCmdlet.ShouldProcess($Destination, 'Remove existing suite bundles')) {
        Remove-Item -Recurse -Force $Destination
    }
}

if (-not (Test-Path $Destination)) {
    if ($PSCmdlet.ShouldProcess($Destination, 'Create destination folder')) {
        New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    }
}

$bundles = Get-ChildItem -Path $pluginRoot -Recurse -Directory -Filter '*.vst3' `
    | Where-Object { $_.FullName -match 'build-audit[\\/]' }

if (-not $bundles) {
    Write-Warning "No built VST3 bundles found under $pluginRoot."
    Write-Warning "Build them first, e.g. cmake --build build-audit --target OverlayDelay_VST3"
    exit 1
}

$installed = 0

foreach ($bundle in $bundles) {
    $target = Join-Path $Destination $bundle.Name

    if ($PSCmdlet.ShouldProcess($target, 'Install bundle')) {
        if (Test-Path $target) { Remove-Item -Recurse -Force $target }
        Copy-Item -Recurse -Force $bundle.FullName $target
        $exe = Get-ChildItem -Path $target -Recurse -Filter '*.vst3' -File |
               Where-Object { $_.Extension -eq '.vst3' } | Select-Object -First 1
        $size = if ($exe) { '{0:N1} MB' -f ($exe.Length / 1MB) } else { 'missing binary' }
        Write-Host ("  installed {0,-32} {1}" -f $bundle.Name, $size)
        $installed++
    }
}

Write-Host ""
Write-Host "$installed bundle(s) staged in $Destination"
Write-Host "Rescan plugins in your DAW to pick them up."
