# Generate a minimal CycloneDX 1.4 SBOM for the release archive.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$OutputPath
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw -Encoding UTF8).Trim()
$commit = ''
try { $commit = (& git -C $root rev-parse HEAD 2>$null).Trim() } catch { }
$outFile = if ([System.IO.Path]::IsPathRooted($OutputPath)) { $OutputPath } else { Join-Path $root $OutputPath }
$outDir = Split-Path -Parent $outFile
if ($outDir -and -not (Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }

$timestamp = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
$bom = [ordered]@{
    bomFormat = 'CycloneDX'
    specVersion = '1.4'
    serialNumber = 'urn:uuid:' + [guid]::NewGuid().ToString()
    version = 1
    metadata = [ordered]@{
        timestamp = $timestamp
        tools = @([ordered]@{ vendor = 'JimorMarlow'; name = 'Particle Screensaver build scripts'; version = $version })
        component = [ordered]@{
            type = 'application'
            'bom-ref' = "pkg:github/JimorMarlow/screensaver-particles@$version"
            name = 'Particle Screensaver'
            version = $version
            description = 'Open-source DirectX 12 Windows screen saver with particle text, ribbons, settings and a local status channel.'
            licenses = @([ordered]@{ license = [ordered]@{ id = 'Apache-2.0' } })
            purl = "pkg:github/JimorMarlow/screensaver-particles@$version"
            externalReferences = @(
                [ordered]@{ type = 'vcs'; url = 'https://github.com/JimorMarlow/screensaver-particles' },
                [ordered]@{ type = 'website'; url = 'https://github.com/JimorMarlow/screensaver-particles' },
                [ordered]@{ type = 'distribution'; url = 'https://github.com/JimorMarlow/screensaver-particles/releases/latest' }
            )
        }
    }
    components = @(
        [ordered]@{ type = 'platform'; 'bom-ref' = 'windows-sdk'; name = 'Microsoft Windows SDK'; version = '10'; description = 'Windows headers and import libraries used at build time; system component, not bundled.' },
        [ordered]@{ type = 'platform'; 'bom-ref' = 'msvc-runtime'; name = 'Microsoft Visual C++ 2015-2022 x64 runtime'; version = '14.x'; description = 'Runtime supplied by Microsoft; not bundled in the release archive.' },
        [ordered]@{ type = 'platform'; 'bom-ref' = 'directx-components'; name = 'DirectX 12, DXGI, Direct2D, DirectWrite and WIC'; version = 'Windows'; description = 'Windows system graphics and text components used at runtime; not bundled.' },
        [ordered]@{ type = 'platform'; 'bom-ref' = 'segoe-fonts'; name = 'Segoe UI, Segoe UI Emoji and Segoe UI Symbol'; version = 'Windows'; description = 'System fonts supplied with Windows; not redistributed.' }
    )
    properties = @(
        [ordered]@{ name = 'particle-screensaver:source-commit'; value = $commit },
        [ordered]@{ name = 'particle-screensaver:source-tag'; value = "v$version" }
    )
}
$bom | ConvertTo-Json -Depth 16 | Set-Content -LiteralPath $outFile -Encoding UTF8
Write-Host "SBOM: $outFile"
