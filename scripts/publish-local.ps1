# Publish the built screen saver to the current user's LocalAppData and select it.
#
# Run this after scripts\build.ps1. The workspace can carry a Low mandatory
# integrity label; executables built inside it inherit that label. A
# low-integrity .scr cannot create its child preview window inside the
# medium-integrity Windows settings dialog (UIPI returns ERROR_ACCESS_DENIED).
# Copying into the normal user profile creates a Medium-integrity file.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File scripts\publish-local.ps1
[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [switch]$NoRegistry
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sourceDir = Join-Path $root "build\$Configuration"
$files = @('ParticleScreensaver.scr', 'ScreensaverStatus.exe')
foreach ($name in $files) {
    $source = Join-Path $sourceDir $name
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "Missing $source. Build first: scripts\build.ps1 -Configuration $Configuration"
    }
}

$destinationDir = Join-Path $env:LOCALAPPDATA 'ParticleScreensaver'
New-Item -ItemType Directory -Path $destinationDir -Force | Out-Null
foreach ($name in $files) {
    Copy-Item -LiteralPath (Join-Path $sourceDir $name) `
              -Destination (Join-Path $destinationDir $name) -Force
}

$scrPath = Join-Path $destinationDir 'ParticleScreensaver.scr'
if (-not $NoRegistry) {
    Set-ItemProperty -Path 'HKCU:\Control Panel\Desktop' -Name 'SCRNSAVE.EXE' `
                     -Value $scrPath -Type String
    Write-Output "Selected screen saver: $scrPath"
} else {
    Write-Output "Published: $scrPath"
}
