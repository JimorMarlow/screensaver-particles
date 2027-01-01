# Verify PE metadata and Authenticode signatures returned by SignPath.
# This script is intentionally strict: it is for official signed releases only.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Directory,
    [string]$Version = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dir = if ([System.IO.Path]::IsPathRooted($Directory)) { $Directory } else { Join-Path $root $Directory }
if (-not $Version) { $Version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw -Encoding UTF8).Trim() }
$files = @(
    @{ Path = Join-Path $dir 'ParticleScreensaver.scr'; Original = 'ParticleScreensaver.scr' },
    @{ Path = Join-Path $dir 'ScreensaverStatus.exe'; Original = 'ScreensaverStatus.exe' }
)
foreach ($item in $files) {
    $path = $item.Path
    if (-not (Test-Path -LiteralPath $path)) { throw "Signed artifact is missing: $path" }
    $sig = Get-AuthenticodeSignature -LiteralPath $path
    if ($sig.Status -ne 'Valid') { throw "Invalid Authenticode signature for $path : $($sig.Status)" }
    if ($sig.SignerCertificate.Subject -notmatch 'SignPath Foundation') {
        throw "Unexpected signer for $path : $($sig.SignerCertificate.Subject)"
    }
    $info = (Get-Item -LiteralPath $path).VersionInfo
    if ($info.ProductName -ne 'Particle Screensaver' -or $info.ProductVersion -ne $Version -or
        $info.FileVersion -ne "$Version.0" -or $info.OriginalFilename -ne $item.Original) {
        throw "Unexpected metadata for $path : ProductName='$($info.ProductName)', ProductVersion='$($info.ProductVersion)', FileVersion='$($info.FileVersion)', OriginalFilename='$($info.OriginalFilename)'"
    }
    Write-Host ("Signed OK: {0}; signer={1}; ProductVersion={2}" -f (Split-Path -Leaf $path), $sig.SignerCertificate.Subject, $info.ProductVersion)
}
