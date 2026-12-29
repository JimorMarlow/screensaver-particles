# Creates a self-signed code-signing certificate for THIS Windows user and
# trusts it locally, so builds can be signed without a commercial certificate.
#
# Scope: local development on this machine only. It is NOT a publicly trusted
# certificate and does not create SmartScreen reputation for other people.
#
# Private key: created non-exportable in Cert:\CurrentUser\My, never written
# to the project. Only the public .cer and its thumbprint are stored in
# the workspace-local .signing folder (public certificate and thumbprint only).
#
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\setup-local-signing.ps1
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$subject = 'CN=Particle Screensaver Local Dev'
$friendlyName = 'Particle Screensaver Local Dev Code Signing'
$codeSigningEku = '1.3.6.1.5.5.7.3.3'
$stateDir = Join-Path (Split-Path -Parent $PSScriptRoot) '.signing'
$thumbFile = Join-Path $stateDir 'dev-signing-thumbprint.txt'
$cerFile = Join-Path $stateDir 'ParticleScreensaverLocalDev.cer'
$myStore = 'Cert:\CurrentUser\My'
$rootStore = 'Cert:\CurrentUser\Root'
$publisherStore = 'Cert:\CurrentUser\TrustedPublisher'

New-Item -ItemType Directory -Path $stateDir -Force | Out-Null

# Reuse a still-valid matching local certificate on repeated runs.
$cert = Get-ChildItem $myStore |
    Where-Object {
        $_.Subject -eq $subject -and
        $_.HasPrivateKey -and
        $_.NotAfter -gt (Get-Date).AddDays(30) -and
        ($_.EnhancedKeyUsageList | Where-Object { $_.ObjectId -eq $codeSigningEku })
    } |
    Sort-Object NotAfter -Descending |
    Select-Object -First 1

if (-not $cert) {
    Write-Host 'Creating a non-exportable local code-signing certificate...'
    $cert = New-SelfSignedCertificate `
        -Type CodeSigningCert `
        -Subject $subject `
        -FriendlyName $friendlyName `
        -CertStoreLocation $myStore `
        -KeyAlgorithm RSA `
        -KeyLength 3072 `
        -HashAlgorithm SHA256 `
        -KeyExportPolicy NonExportable `
        -NotBefore (Get-Date).AddMinutes(-5) `
        -NotAfter (Get-Date).AddYears(3)
    if (-not $cert) { throw 'New-SelfSignedCertificate did not return a certificate.' }
} else {
    Write-Host ("Reusing existing local certificate {0}" -f $cert.Thumbprint)
}

# Only the public certificate is exported. The private key stays in CurrentUser\My.
Export-Certificate -Cert $cert -FilePath $cerFile -Type CERT -Force | Out-Null

# Trust for the current Windows user only (no admin rights, no LocalMachine).
# Adding to Root makes the self-signed leaf an explicit trust anchor for this user;
# TrustedPublisher is where Windows looks for trusted Authenticode signers.
Import-Certificate -FilePath $cerFile -CertStoreLocation $rootStore | Out-Null
Import-Certificate -FilePath $cerFile -CertStoreLocation $publisherStore | Out-Null
Set-Content -LiteralPath $thumbFile -Value $cert.Thumbprint -Encoding ASCII

# Verify that the public certificate really is in both trust stores.
$rootOk = Test-Path (Join-Path $rootStore $cert.Thumbprint)
$publisherOk = Test-Path (Join-Path $publisherStore $cert.Thumbprint)
if (-not $rootOk -or -not $publisherOk) {
    throw 'The public certificate was not found in the expected trust stores.'
}

Write-Host ''
Write-Host ("Local code-signing certificate ready")
Write-Host ("  Subject   : {0}" -f $cert.Subject)
Write-Host ("  Thumbprint: {0}" -f $cert.Thumbprint)
Write-Host ("  Valid until: {0:yyyy-MM-dd HH:mm:ss}" -f $cert.NotAfter)
Write-Host ("  Private key: CurrentUser\My (non-exportable)")
Write-Host ("  Trust     : CurrentUser\Root and CurrentUser\TrustedPublisher")
Write-Host ("  State     : {0}" -f $stateDir)
Write-Host ''
Write-Host 'Run Build Screensaver (Debug/Release) in VS Code to sign the executable.'
Write-Host 'This is a LOCAL development certificate only, not public publisher identity.'
