# Shared helpers for the tinky validation scripts (Windows PowerShell 5.1).
# Dot-source this file; do not run it directly.

$script:RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$script:BuildDir = Join-Path $RepoRoot 'c\build'
$script:TestDir  = Join-Path $env:USERPROFILE 'tinky-validation'
$script:LogPath  = Join-Path $TestDir 'winkey.log'
$script:IniPath  = Join-Path $TestDir 'tinky.ini'
$script:SvcPath  = Join-Path $TestDir 'svc.exe'
$script:SvcLog   = Join-Path $TestDir 'svc.log'
$script:Report   = Join-Path $env:USERPROFILE 'tinky-validation-report.txt'
$script:Pass     = 0
$script:Fail     = 0
$script:Lines    = @()
$script:Note     = $null

function Assert-Elevated {
    param([switch]$Keep)
    $identity  = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { return }

    Write-Host '[*] Not elevated, relaunching with a UAC prompt...' -ForegroundColor Yellow
    $arguments = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath)
    if ($Keep) { $arguments += '-Keep' }
    try {
        $child = Start-Process powershell.exe -Verb RunAs -ArgumentList $arguments -Wait -PassThru
        exit $child.ExitCode
    } catch {
        Write-Host '[-] Elevation was refused; run this script from an elevated prompt.' -ForegroundColor Red
        exit 1
    }
}

function Assert-Build {
    if (-not (Test-Path (Join-Path $BuildDir 'svc.exe'))) {
        Write-Host '[-] c\build\svc.exe is missing. Build first: cd c; .\build.cmd' -ForegroundColor Red
        exit 1
    }
}

function Check {
    param([bool]$Ok, [string]$Name, [string]$Detail = '')
    if ($Ok) { $script:Pass++; $tag = 'PASS'; $color = 'Green' }
    else     { $script:Fail++; $tag = 'FAIL'; $color = 'Red' }
    $line = '[{0}] {1}{2}' -f $tag, $Name, $(if ($Detail) { ' :: ' + $Detail } else { '' })
    Write-Host $line -ForegroundColor $color
    $script:Lines += $line
}

function Complete-Report {
    $summary = 'PASS={0} FAIL={1}' -f $script:Pass, $script:Fail
    $script:Lines += ('=== ' + $summary + ' ===')
    $script:Lines | Set-Content -Path $script:Report -Encoding ASCII
    Write-Host ''
    if ($script:Fail -eq 0) {
        Write-Host ('[+] ALL PASS ({0} checks). Report: {1}' -f $script:Pass, $script:Report) -ForegroundColor Green
        exit 0
    }
    Write-Host ('[-] {0} failed, {1} passed. Report: {2}' -f $script:Fail, $script:Pass, $script:Report) -ForegroundColor Red
    exit 1
}

# ---------------------------------------------------------------- service --

function Test-ServiceInstalled {
    return ((sc.exe query tinky 2>&1 | Out-String) -notmatch '1060')
}

function Test-ServiceRunning {
    return ((sc.exe query tinky 2>&1 | Out-String) -match 'RUNNING')
}

function Stop-TinkyService {
    if (Test-ServiceInstalled) {
        & $SvcPath stop *> $null
        Start-Sleep -Milliseconds 1200
    }
}

function Remove-TinkyService {
    if (Test-ServiceInstalled) {
        & $SvcPath stop *> $null
        Start-Sleep -Milliseconds 800
        & $SvcPath delete *> $null
        Start-Sleep -Milliseconds 800
    }
    Get-Process winkey -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
}

function Start-TinkyService {
    & $SvcPath start *> $null
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Milliseconds 300
        if (Get-Process winkey -ErrorAction SilentlyContinue) { return $true }
    }
    return $false
}

function Restart-TinkyService {
    Stop-TinkyService
    Start-Sleep -Milliseconds 300
    return (Start-TinkyService)
}

function Write-TinkyIni {
    param(
        [string]$Format = 'text',
        [int]$MaxKb = 0,
        [int]$Flush = 500,
        [string]$IgnoreProc = 'svc.exe,winkey.exe',
        [string]$IgnoreUser = '',
        [string]$IgnoreTitle = '',
        [string]$OnlyTitle = ''
    )
    $text = @"
[logging]
path=$($script:LogPath)
max_size_kb=$MaxKb
flush_ms=$Flush
format=$Format

[filter]
ignore_processes=$IgnoreProc
ignore_users=$IgnoreUser
ignore_titles=$IgnoreTitle
only_titles=$OnlyTitle

[service]
restart_delay_ms=1000
hot_update=1

[keys]
capture_modifiers=0
"@
    Set-Content -Path $script:IniPath -Value $text -Encoding ASCII
}

# ------------------------------------------------------------------- lab --

function Initialize-Lab {
    if (Test-Path $script:TestDir) {
        Remove-Item $script:TestDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    New-Item -ItemType Directory -Force $script:TestDir | Out-Null
    Copy-Item (Join-Path $BuildDir 'svc.exe')    $script:TestDir -Force
    Copy-Item (Join-Path $BuildDir 'winkey.exe') $script:TestDir -Force
    Remove-TinkyService
}

function Clear-TinkyLog {
    Remove-Item ($script:LogPath + '*') -Force -ErrorAction SilentlyContinue
}

function Get-TinkyLog {
    if (Test-Path $script:LogPath) { return (Get-Content $script:LogPath -Raw) }
    return ''
}

function Get-SvcLog {
    if (Test-Path $script:SvcLog) { return (Get-Content $script:SvcLog -Raw) }
    return ''
}

# -------------------------------------------------------------- injecting --

function Initialize-Win32 {
    if ('Win' -as [type]) { return }
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class Win {
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint attach, uint attachTo, bool on);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();

    public static uint Pid() { uint p; GetWindowThreadProcessId(GetForegroundWindow(), out p); return p; }
    public static string Title() { var sb = new StringBuilder(512); GetWindowText(GetForegroundWindow(), sb, 512); return sb.ToString(); }

    // Flatten the foreground lock: attach to the foreground thread, push our
    // window up, then detach.
    public static void ForceForeground(IntPtr h) {
        IntPtr fg = GetForegroundWindow();
        uint fgThread = GetWindowThreadProcessId(fg, IntPtr.Zero);
        uint myThread = GetCurrentThreadId();
        bool attached = false;
        if (fgThread != 0 && fgThread != myThread) { attached = AttachThreadInput(myThread, fgThread, true); }
        ShowWindow(h, 9);
        BringWindowToTop(h);
        SetForegroundWindow(h);
        if (attached) { AttachThreadInput(myThread, fgThread, false); }
    }
}
'@
}

function Initialize-Injector {
    if ('Inj' -as [type]) { return }
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Inj {
    [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public U u; }
    [StructLayout(LayoutKind.Explicit, Size = 32)] public struct U { [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] p, int cb);
    static INPUT K(ushort vk, uint f) { INPUT i = new INPUT(); i.type = 1; i.u.ki.wVk = vk; i.u.ki.dwFlags = f; return i; }
    public static int Type(string text) {
        int sent = 0;
        foreach (char c in text) {
            ushort vk = c == ' ' ? (ushort)0x20 : c == '\n' ? (ushort)0x0D : (ushort)char.ToUpperInvariant(c);
            INPUT[] pair = { K(vk, 0), K(vk, 2) };
            sent += (int)SendInput(2, pair, Marshal.SizeOf(typeof(INPUT)));
        }
        return sent;
    }
}
'@
}

function Type-Text {
    param([string]$Text)
    Initialize-Injector
    [void][Inj]::Type($Text)
}

function Start-TestWindow {
    Initialize-Win32
    if ($script:Form) { return (Focus-TestWindow) }
    Add-Type -AssemblyName System.Windows.Forms
    $script:Form = New-Object System.Windows.Forms.Form
    $script:Form.Text = 'Tinky Test Window'
    $script:Form.Width = 560
    $script:Form.Height = 320
    $script:Form.StartPosition = 'CenterScreen'
    $script:Form.Show()
    [void]$script:Form.Activate()
    Start-Sleep -Milliseconds 500
    return (Focus-TestWindow)
}

function Focus-TestWindow {
    Initialize-Win32
    if (-not $script:Form) { return $false }
    for ($i = 0; $i -lt 15; $i++) {
        [void]$script:Form.Activate()
        [Win]::ForceForeground($script:Form.Handle)
        Start-Sleep -Milliseconds 300
        if ([Win]::GetForegroundWindow() -eq $script:Form.Handle) { return $true }
    }
    return $false
}

function Stop-TestWindow {
    if ($script:Form) {
        $script:Form.Close()
        $script:Form.Dispose()
        $script:Form = $null
    }
}

function Cleanup-Lab {
    param([switch]$Keep)
    Remove-TinkyService
    Stop-TestWindow
    if (-not $Keep) {
        Remove-Item $script:TestDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

function Set-TinkyClipboard {
    param([string]$Text)
    for ($i = 0; $i -lt 8; $i++) {
        try {
            Set-Clipboard -Value $Text -ErrorAction Stop
            return $true
        } catch {
            Start-Sleep -Milliseconds 400
        }
    }
    return $false
}