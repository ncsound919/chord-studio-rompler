# Copies the built Overlay VST3 bundles into a VST3 folder.
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts/install.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/install.ps1 -UserScope
param(
    [switch]$UserScope,
    [string]$BuildDir = "build"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

if ($UserScope) {
    $dest = Join-Path $env:USERPROFILE "VST3"
} else {
    $dest = Join-Path $env:COMMONPROGRAMFILES "VST3"
}

New-Item -ItemType Directory -Force -Path $dest | Out-Null
Write-Host "Installing to: $dest"

$bundles = Get-ChildItem -Path (Join-Path $root $BuildDir) -Recurse -Directory -Filter "*.vst3" |
    Where-Object { $_.Name -notmatch "_SharedCode" -and $_.FullName -match "artefacts\\Release\\VST3" }

if (-not $bundles) {
    throw "No VST3 bundles found under $BuildDir. Build the *_VST3 targets first."
}

foreach ($b in $bundles) {
    $target = Join-Path $dest $b.Name
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    Copy-Item -Recurse -Force $b.FullName $target
    Write-Host "  installed $($b.Name)"
}

Write-Host "Done."
