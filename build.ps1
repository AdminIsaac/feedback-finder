# Builds Feedback Finder (VST3 + Standalone) in Release mode.
# Run from the project folder:   powershell -ExecutionPolicy Bypass -File .\build.ps1
# Optional:                      .\build.ps1 -Config Debug
param([string]$Config = "Release")

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-Error "CMake was not found. Install it (see README.md), then open a NEW PowerShell window."
}

# Step 1: configure (first run downloads JUCE, takes a few minutes)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Step 2: compile
cmake --build build --config $Config --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$art = Join-Path $PSScriptRoot "build\FeedbackFinder_artefacts\$Config"
Write-Host ""
Write-Host "Build finished." -ForegroundColor Green
Write-Host "VST3:       $art\VST3\Feedback Finder.vst3"
Write-Host "Standalone: $art\Standalone\Feedback Finder.exe"
