# Build a versioned release staging folder, ZIP archive, SBOM and SHA-256 checksums.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\package-release.ps1 -Configuration Release
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$OutputDirectory = 'build\release'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw -Encoding UTF8).Trim()
$outRoot = if ([System.IO.Path]::IsPathRooted($OutputDirectory)) { $OutputDirectory } else { Join-Path $root $OutputDirectory }
$stageName = "ParticleScreensaver-v$version"
$stageDir = Join-Path $outRoot $stageName
$zipPath = Join-Path $outRoot "$stageName.zip"
$binDir = Join-Path $root "build\$Configuration"
$scr = Join-Path $binDir 'ParticleScreensaver.scr'
$helper = Join-Path $binDir 'ScreensaverStatus.exe'

foreach ($required in @($scr, $helper, (Join-Path $root 'LICENSE'), (Join-Path $root 'README.md'))) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required release input is missing: $required" }
}
if (Test-Path -LiteralPath $outRoot) {
    # Remove only generated staging/archive files in the selected release output directory.
    if (Test-Path -LiteralPath $stageDir) { Remove-Item -LiteralPath $stageDir -Recurse -Force }
    if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null
Copy-Item -LiteralPath $scr, $helper -Destination $stageDir
foreach ($file in @('README.md', 'LICENSE', 'NOTICE', 'PRIVACY.md', 'SECURITY.md')) {
    $source = Join-Path $root $file
    if (Test-Path -LiteralPath $source) { Copy-Item -LiteralPath $source -Destination $stageDir }
}
$docs = Join-Path $root 'docs'
if (Test-Path -LiteralPath $docs) { Copy-Item -LiteralPath $docs -Destination $stageDir -Recurse }

$sbomInStage = Join-Path $stageDir 'sbom.cdx.json'
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'generate-sbom.ps1') -OutputPath $sbomInStage
if ($LASTEXITCODE -ne 0) { throw 'SBOM generation failed.' }

Compress-Archive -Path $stageDir -DestinationPath $zipPath -CompressionLevel Optimal -Force
Copy-Item -LiteralPath $scr, $helper -Destination $outRoot -Force
Copy-Item -LiteralPath $sbomInStage -Destination (Join-Path $outRoot 'sbom.cdx.json') -Force

$files = @("$stageName.zip", 'ParticleScreensaver.scr', 'ScreensaverStatus.exe', 'sbom.cdx.json')
$lines = foreach ($file in $files) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $outRoot $file)).Hash.ToLowerInvariant()
    '{0}  {1}' -f $hash, $file
}
[System.IO.File]::WriteAllLines((Join-Path $outRoot 'SHA256SUMS.txt'), $lines, [System.Text.Encoding]::ASCII)
Write-Host "Release staging: $stageDir"
Write-Host "Release archive: $zipPath"
Write-Host "Checksums: $(Join-Path $outRoot 'SHA256SUMS.txt')"
