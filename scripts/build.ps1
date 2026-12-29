# Build ScreensaverParticles.exe with MSVC x64 (Developer Command Prompt environment).
# Usage: powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Configuration Release
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'vswhere.exe not found. Install Visual Studio 2022 (or Build Tools) with the "Desktop development with C++" workload and the Windows 11 SDK.'
}

$vsDevCmd = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'Common7\Tools\VsDevCmd.bat' | Select-Object -First 1
if (-not $vsDevCmd) {
    throw 'MSVC x64 tools not found. Install the "Desktop development with C++" workload (MSVC v143 + Windows SDK).'
}

$outDir = "build\$Configuration"
New-Item -ItemType Directory -Path (Join-Path $root 'build') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $root $outDir) -Force | Out-Null

# Flags: C++17, Unicode, UTF-8 sources, warnings level 4, multi-process compile.
$common = '/nologo /std:c++17 /EHsc /W4 /permissive- /utf-8 /MP /DNOMINMAX /DUNICODE /D_UNICODE'
if ($Configuration -eq 'Debug') {
    $compile = "/Od /Zi /FS /MDd /D_DEBUG /DDEBUG $common"
    $link = '/DEBUG'
} else {
    $compile = "/O2 /MD /DNDEBUG $common"
    $link = ''
}

$sources = 'src\main.cpp src\screensaver_app.cpp src\dx12_renderer.cpp src\particle_system.cpp src\text_rasterizer.cpp src\status_channel.cpp'
$resourceOut = "$outDir\screensaver.res"
$resourceCommand = "rc.exe /nologo /fo $resourceOut src\screensaver.rc"
$libraries = 'd3d12.lib dxgi.lib d3dcompiler.lib d2d1.lib dwrite.lib windowscodecs.lib ole32.lib uuid.lib shell32.lib user32.lib gdi32.lib'
$cl = "cl $compile /Fo:$outDir\ /Fe:$outDir\ScreensaverParticles.exe $sources $resourceOut /link $link /SUBSYSTEM:WINDOWS $libraries"
$helperCl = "cl $compile /Fo:$outDir\ /Fe:$outDir\ScreensaverStatus.exe tools\screensaver_status.cpp src\status_channel.cpp /link $link /SUBSYSTEM:CONSOLE"
if ($Configuration -eq 'Debug') {
    $cl = "cl $compile /Fd:$outDir\ScreensaverParticles.pdb /Fo:$outDir\ /Fe:$outDir\ScreensaverParticles.exe $sources $resourceOut /link $link /SUBSYSTEM:WINDOWS $libraries"
    $helperCl = "cl $compile /Fd:$outDir\ScreensaverStatus.pdb /Fo:$outDir\ /Fe:$outDir\ScreensaverStatus.exe tools\screensaver_status.cpp src\status_channel.cpp /link $link /SUBSYSTEM:CONSOLE"
}

$batPath = Join-Path $root 'build\compile.bat'
$lines = @(
    '@echo off',
    'setlocal',
    "call `"$vsDevCmd`" -arch=x64 -host_arch=x64 -no_logo",
    'if errorlevel 1 exit /b %errorlevel%',
    "cd /d `"$root`"",
    $resourceCommand,
    'if errorlevel 1 exit /b %errorlevel%',
    $cl,
    'if errorlevel 1 exit /b %errorlevel%',
    $helperCl,
    'exit /b %errorlevel%'
)
Set-Content -LiteralPath $batPath -Value $lines -Encoding ASCII

& cmd.exe /d /c "`"$batPath`""
$code = $LASTEXITCODE
if ($code -ne 0) {
    throw "MSVC build failed with exit code $code."
}

$exePath = Join-Path $root "$outDir\ScreensaverParticles.exe"
$helperPath = Join-Path $root "$outDir\ScreensaverStatus.exe"
$scrPath = Join-Path $root "$outDir\ParticleScreensaver.scr"
Write-Host "Built: $exePath"
Write-Host "Built: $helperPath"

# Optional local development signing. Configure once with scripts\setup-local-signing.ps1.
# The certificate and its non-exportable private key live in Cert:\CurrentUser\My;
# only the thumbprint and public certificate are kept in the gitignored .signing folder.
$thumbFile = Join-Path $root '.signing\dev-signing-thumbprint.txt'
if (Test-Path -LiteralPath $thumbFile) {
    $thumbprint = (Get-Content -LiteralPath $thumbFile -Raw).Trim()
    $cert = Get-Item -LiteralPath "Cert:\CurrentUser\My\$thumbprint" -ErrorAction SilentlyContinue
    if (-not $cert -or -not $cert.HasPrivateKey) {
        throw "Local signing certificate $thumbprint is missing its private key in CurrentUser\My. Re-run scripts\setup-local-signing.ps1."
    }
    if ($cert.NotAfter -lt (Get-Date)) {
        throw "Local signing certificate expired on $($cert.NotAfter). Re-run scripts\setup-local-signing.ps1."
    }

    $sdkBin = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $signtool = Get-ChildItem -LiteralPath $sdkBin -Filter 'signtool.exe' -Recurse -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '\\x64\\signtool\.exe$' } |
        Sort-Object FullName -Descending |
        Select-Object -First 1 -ExpandProperty FullName
    if (-not $signtool) {
        throw 'signtool.exe (x64) not found in the Windows 10/11 SDK.'
    }

    foreach ($pathToSign in @($exePath, $helperPath)) {
        & $signtool sign /fd SHA256 /sha1 $thumbprint $pathToSign
        if ($LASTEXITCODE -ne 0) {
            throw "signtool failed with exit code $LASTEXITCODE."
        }
        $signature = Get-AuthenticodeSignature -LiteralPath $pathToSign
        if ($signature.Status -ne 'Valid') {
            throw "Signature verification failed: $($signature.Status) $($signature.StatusMessage)"
        }
        Write-Host ("Signed: {0} (local certificate '{1}', status {2})" -f (Split-Path -Leaf $pathToSign), $cert.Subject, $signature.Status)
    }
} else {
    Write-Host 'Not signed: run scripts\setup-local-signing.ps1 to enable local development signing.'
}

# HLSL is embedded in the PE resource, so this signed .scr is self-contained.
Copy-Item -LiteralPath $exePath -Destination $scrPath -Force
$scrSignature = Get-AuthenticodeSignature -LiteralPath $scrPath
if ($scrSignature.Status -ne 'Valid' -and (Test-Path -LiteralPath $thumbFile)) {
    throw "Signature verification failed for $scrPath : $($scrSignature.Status)"
}
Write-Host "Built: $scrPath"
