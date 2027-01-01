# Smoke tests for CI and local verification.
# Covers version metadata, helper exit codes, real /p preview and /s input exit.
# Run: powershell -NoProfile -Sta -ExecutionPolicy Bypass -File tests\smoke.ps1
[CmdletBinding()]
param(
    [string]$Scr = 'build\Release\ParticleScreensaver.scr',
    [string]$StatusHelper = 'build\Release\ScreensaverStatus.exe',
    [switch]$SkipInteractive
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [System.IO.Path]::IsPathRooted($Scr)) { $Scr = Join-Path $root $Scr }
if (-not [System.IO.Path]::IsPathRooted($StatusHelper)) { $StatusHelper = Join-Path $root $StatusHelper }
foreach ($p in @($Scr, $StatusHelper)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "Missing smoke-test binary: $p" }
}
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw -Encoding UTF8).Trim()

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "SMOKE FAIL: $Message" }
    Write-Host "PASS: $Message"
}

function Get-VersionField([string]$Path, [string]$Name) {
    return (Get-Item -LiteralPath $Path).VersionInfo.$Name
}

foreach ($path in @($Scr, $StatusHelper)) {
    Assert-True ((Get-VersionField $path 'ProductName') -eq 'Particle Screensaver') "ProductName: $(Split-Path -Leaf $path)"
    Assert-True ((Get-VersionField $path 'ProductVersion') -eq $version) "ProductVersion $version`: $(Split-Path -Leaf $path)"
    Assert-True ((Get-VersionField $path 'FileVersion') -eq "$version.0") "FileVersion $version.0`: $(Split-Path -Leaf $path)"
}

function Invoke-Helper([string[]]$HelperArgs) {
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $global:LASTEXITCODE = 0
        $output = & $StatusHelper @HelperArgs 2>&1 | Out-String
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previous
    }
    return [pscustomobject]@{ Code = $code; Output = $output }
}
$help = Invoke-Helper @('--help')
Assert-True ($help.Code -eq 0 -and $help.Output -match 'Usage:') 'helper --help returns 0 and prints usage'
$noargs = Invoke-Helper @()
Assert-True ($noargs.Code -eq 2) 'helper without arguments returns 2'
$badclear = Invoke-Helper @('--clear', 'extra')
Assert-True ($badclear.Code -eq 2) 'helper invalid --clear returns 2'
$unicode = [char]::ConvertFromUtf32(0x1F40B) + ' DeepSeek: Done ' + [char]0x2705
$nochannel = Invoke-Helper @($unicode)
Assert-True ($nochannel.Code -eq 1 -and $nochannel.Output -match 'not available') 'helper Unicode text returns 1 when no screen saver is running'

if ($SkipInteractive) {
    Write-Host 'SKIP: interactive preview/full-screen smoke tests'
    exit 0
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class SmokeNative {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lp);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] private static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wp, IntPtr lp);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    public sealed class WinInfo { public long Handle; public int Width; public int Height; }
    public static WinInfo[] GetVisible(uint pid) {
        List<WinInfo> found = new List<WinInfo>();
        EnumWindows(delegate(IntPtr h, IntPtr lp) {
            uint owner;
            GetWindowThreadProcessId(h, out owner);
            if (owner == pid && IsWindowVisible(h)) {
                RECT r;
                if (GetWindowRect(h, out r) && r.Right > r.Left && r.Bottom > r.Top) {
                    WinInfo info = new WinInfo();
                    info.Handle = h.ToInt64(); info.Width = r.Right - r.Left; info.Height = r.Bottom - r.Top;
                    found.Add(info);
                }
            }
            return true;
        }, IntPtr.Zero);
        return found.ToArray();
    }
    public static bool SendEscape(long h) { return PostMessage(new IntPtr(h), 0x0100, new IntPtr(0x1B), IntPtr.Zero); }
}
'@

function Wait-VisibleWindow($Process, [double]$TimeoutSeconds) {
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $TimeoutSeconds) {
        if ($Process.HasExited) { throw "Process exited before showing a window (exit $($Process.ExitCode))." }
        $windows = @([SmokeNative]::GetVisible([uint32]$Process.Id))
        if ($windows.Count -gt 0) { return $windows }
        Start-Sleep -Milliseconds 20
    }
    throw 'Timed out waiting for a visible particle-screensaver window.'
}

function Start-ProcessWithArgument([string]$FileName, [string]$Arguments) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FileName
    $psi.Arguments = $Arguments
    $psi.UseShellExecute = $false
    return [System.Diagnostics.Process]::Start($psi)
}

$preview = $null
$fullscreen = $null
$form = $null
try {
    $form = New-Object System.Windows.Forms.Form
    $form.Text = 'Particle Screensaver smoke preview'
    $form.ClientSize = New-Object System.Drawing.Size(640, 360)
    $form.StartPosition = 'Manual'
    $form.Location = New-Object System.Drawing.Point(40, 40)
    $form.TopMost = $true
    $form.BackColor = [System.Drawing.Color]::Black
    $form.Show()
    [System.Windows.Forms.Application]::DoEvents()

    $preview = Start-ProcessWithArgument $Scr ('/p ' + $form.Handle.ToInt64())
    # /p creates a WS_CHILD window, so it is not returned by EnumWindows.
    # Wait for startup, then verify the process created the status channel.
    Start-Sleep -Milliseconds 1200
    [System.Windows.Forms.Application]::DoEvents()
    Assert-True (-not $preview.HasExited) 'real /p preview stays alive'
    $sent = Invoke-Helper @($unicode)
    Assert-True ($sent.Code -eq 0 -and $sent.Output -match 'Status sent') 'helper Unicode text reaches a running /p channel (code 0)'
    Start-Sleep -Milliseconds 400
    Assert-True (-not $preview.HasExited) '/p preview stays alive after receiving Unicode status'
    if ($preview -and -not $preview.HasExited) { Stop-Process -Id $preview.Id -Force -ErrorAction SilentlyContinue }
    $preview = $null
    Start-Sleep -Milliseconds 300

    $fullscreen = Start-ProcessWithArgument $Scr '/s'
    $fw = Wait-VisibleWindow $fullscreen 10.0
    Start-Sleep -Milliseconds 500
    Assert-True (-not $fullscreen.HasExited) 'real /s full-screen mode stays alive'
    Assert-True ([SmokeNative]::SendEscape($fw[0].Handle)) 'WM_KEYDOWN sent to /s window'
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    while (-not $fullscreen.HasExited -and $watch.Elapsed.TotalSeconds -lt 5.0) { Start-Sleep -Milliseconds 10 }
    Assert-True ($fullscreen.HasExited) '/s exits after keyboard input within 5 seconds'
    Assert-True ($fullscreen.ExitCode -eq 0) '/s exit code is 0'
} finally {
    if ($preview -and -not $preview.HasExited) { Stop-Process -Id $preview.Id -Force -ErrorAction SilentlyContinue }
    if ($fullscreen -and -not $fullscreen.HasExited) { Stop-Process -Id $fullscreen.Id -Force -ErrorAction SilentlyContinue }
    if ($form) { $form.Close(); [System.Windows.Forms.Application]::DoEvents() }
}
Write-Host 'SMOKE: PASS'
