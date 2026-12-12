# Combines a Mac build of Feedback Finder (downloaded from GitHub Actions)
# with your local Windows build into ONE "Feedback Finder.vst3".
#
#   .\merge-vst3.ps1 -Mac "$HOME\Downloads\FeedbackFinder-VST3-mac-win.zip"
#
# -Mac      the downloaded zip (GitHub's artifact zip, or the zip inside it),
#           a .tar from the vst3-macos artifact, or an unpacked .vst3 folder.
# -Windows  the Windows bundle (default: your local Release build).
# -OutDir   where to put the result (default: dist).
#
# The Mac part is used as-is. Contents\x86_64-win is replaced with your local
# Windows build.
param(
    [Parameter(Mandatory = $true)] [string] $Mac,
    [string] $Windows = "build\FeedbackFinder_artefacts\Release\VST3\Feedback Finder.vst3",
    [string] $OutDir = "dist"
)

$ErrorActionPreference = "Stop"
$bundleName = "Feedback Finder.vst3"

function Find-MacBundle ([string] $root) {
    Get-ChildItem -Path $root -Recurse -Directory -Filter $bundleName |
        Where-Object { Test-Path (Join-Path $_.FullName "Contents\MacOS") } |
        Select-Object -First 1
}

if (-not (Test-Path $Mac))     { throw "Mac build not found: $Mac" }
if (-not (Test-Path (Join-Path $Windows "Contents\x86_64-win"))) {
    throw "Windows build not found at '$Windows'. Run .\build.ps1 first."
}

# ---- Unpack the Mac build if needed --------------------------------------
$temp = Join-Path ([IO.Path]::GetTempPath()) ("ffmerge_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $temp | Out-Null

try {
    $item = Get-Item $Mac
    if ($item.PSIsContainer) {
        $macBundle = if ($item.Name -eq $bundleName) { $item } else { Find-MacBundle $item.FullName }
    }
    else {
        switch ($item.Extension.ToLower()) {
            ".zip" { Expand-Archive -Path $item.FullName -DestinationPath $temp }
            ".tar" { tar -xf $item.FullName -C $temp }
            default { throw "Don't know how to open $($item.Name). Use a .zip, .tar or a .vst3 folder." }
        }
        # GitHub wraps the artifact in another zip: open any zip/tar found inside.
        Get-ChildItem $temp -Recurse -File | Where-Object { $_.Extension -in ".zip", ".tar" } | ForEach-Object {
            $dest = Join-Path $temp ("inner_" + $_.BaseName)
            New-Item -ItemType Directory -Path $dest | Out-Null
            if ($_.Extension -eq ".zip") { Expand-Archive -Path $_.FullName -DestinationPath $dest }
            else { tar -xf $_.FullName -C $dest }
        }
        $macBundle = Find-MacBundle $temp
    }

    if ($null -eq $macBundle) { throw "No '$bundleName' with a Contents\MacOS folder found in $Mac" }
    Write-Host "Mac part:     $($macBundle.FullName)"
    Write-Host "Windows part: $((Resolve-Path $Windows).Path)"

    # ---- Merge ---------------------------------------------------------------
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $out = Join-Path $OutDir $bundleName
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    Copy-Item -Recurse $macBundle.FullName $out

    $outWin = Join-Path $out "Contents\x86_64-win"
    if (Test-Path $outWin) { Remove-Item -Recurse -Force $outWin }
    Copy-Item -Recurse (Join-Path $Windows "Contents\x86_64-win") $outWin

    $zip = Join-Path $OutDir "FeedbackFinder-VST3-mac-win.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path $out -DestinationPath $zip

    Write-Host ""
    Write-Host "Done:"
    Write-Host "  $((Resolve-Path $out).Path)"
    Write-Host "  $((Resolve-Path $zip).Path)"
    Write-Host ""
    Write-Host "Windows: copy the .vst3 folder to C:\Program Files\Common Files\VST3"
    Write-Host "Mac:     copy it to ~/Library/Audio/Plug-Ins/VST3, then run the unblock"
    Write-Host "         commands from the README (zips made on Windows lose the Mac"
    Write-Host "         'executable' flag; the README's chmod command puts it back)."
}
finally {
    Remove-Item -Recurse -Force $temp -ErrorAction SilentlyContinue
}
