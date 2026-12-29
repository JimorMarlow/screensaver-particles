# Removes the LOCAL development signing certificate created by
# scripts\setup-local-signing.ps1 from this Windows user's certificate stores.
# After removal, existing builds stay cryptographically signed but are no longer
# trusted on this machine, and new builds are produced unsigned.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$stateDir = Join-Path $root '.signing'
$thumbFile = Join-Path $stateDir 'dev-signing-thumbprint.txt'
$cerFile = Join-Path $stateDir 'ParticleScreensaverLocalDev.cer'

if (-not (Test-Path -LiteralPath $thumbFile)) {
    Write-Host 'No local development signing certificate is configured in this workspace.'
    exit 0
}

$thumbprint = (Get-Content -LiteralPath $thumbFile -Raw).Trim()
if ($thumbprint -notmatch '^[0-9A-Fa-f]{40}$') {
    throw 'The saved thumbprint is invalid; refusing to change any certificate stores.'
}

foreach ($store in @('CurrentUser\Root', 'CurrentUser\TrustedPublisher', 'CurrentUser\My')) {
    $path = "Cert:\$store\$thumbprint"
    if (Test-Path -LiteralPath $path) {
        Remove-Item -LiteralPath $path -Force
        Write-Host "Removed certificate $thumbprint from $store"
    }
}

Remove-Item -LiteralPath $thumbFile -Force
if (Test-Path -LiteralPath $cerFile) {
    Remove-Item -LiteralPath $cerFile -Force
}
Write-Host 'Local development signing certificate removed. New builds will be unsigned.'
