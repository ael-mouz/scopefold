<#
.SYNOPSIS
    Interactive smoke test for winkey.exe.

.DESCRIPTION
    Starts Notepad, runs the keylogger against a throwaway configuration,
    injects synthetic text with SendInput, stops the keylogger through its
    named stop event, and checks that the log contains what was typed.

    This test needs a real interactive desktop at medium integrity. In a
    headless or low-integrity session (no explorer.exe, no visible windows,
    UIPI preventing a low-integrity hook from seeing input aimed at a higher
    integrity process) it cannot pass, and it reports that instead of failing.
    Use "winkey.exe --self-test" in those environments.

    Only the keystrokes injected by this script are captured.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\test-winkey.ps1
#>
[CmdletBinding()]
param(
    [string]$Root
)

$ErrorActionPreference = 'Stop'

if (-not $Root) {
    $here = $PSScriptRoot
    if (-not $here) { $here = Split-Path -Parent $MyInvocation.MyCommand.Path }
    if (-not $here) { $here = (Get-Location).Path }
    $Root = Split-Path -Parent $here
}

$winkey = Join-Path $Root 'build\winkey.exe'
$log    = Join-Path $Root 'build\test-winkey.log'
$ini    = Join-Path $Root 'build\test-winkey.ini'

if (-not (Test-Path $winkey)) {
    throw 'build\winkey.exe is missing - run build.cmd first'
}

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class Injector
{
    [StructLayout(LayoutKind.Sequential)]
    public struct INPUT { public uint type; public InputUnion u; }

    // INPUT is 40 bytes on x64: 4 bytes of type, 4 of padding, 32 of union.
    // Getting this wrong makes SendInput fail with ERROR_INVALID_PARAMETER.
    [StructLayout(LayoutKind.Explicit, Size = 32)]
    public struct InputUnion { [FieldOffset(0)] public KEYBDINPUT ki; }

    [StructLayout(LayoutKind.Sequential)]
    public struct KEYBDINPUT
    {
        public ushort wVk;
        public ushort wScan;
        public uint dwFlags;
        public uint time;
        public IntPtr dwExtraInfo;
    }

    [DllImport("user32.dll", SetLastError = true)]
    private static extern uint SendInput(uint count, INPUT[] inputs, int size);

    private const uint INPUT_KEYBOARD = 1;
    private const uint KEYEVENTF_KEYUP = 2;

    public static int TypeVirtualKeys(string text)
    {
        int sent = 0;
        foreach (char c in text)
        {
            ushort vk;
            if (c == ' ') vk = 0x20;
            else if (c == '\n') vk = 0x0D;
            else vk = (ushort)Char.ToUpperInvariant(c);

            INPUT[] pair = new INPUT[2];
            pair[0] = MakeKey(vk, 0);
            pair[1] = MakeKey(vk, KEYEVENTF_KEYUP);

            sent += (int)SendInput(2, pair, Marshal.SizeOf(typeof(INPUT)));
        }
        return sent;
    }

    private static INPUT MakeKey(ushort vk, uint flags)
    {
        INPUT input = new INPUT();
        input.type = INPUT_KEYBOARD;
        input.u.ki.wVk = vk;
        input.u.ki.dwFlags = flags;
        return input;
    }
}
'@

$notepad = Start-Process notepad -PassThru
Start-Sleep -Milliseconds 1500
$notepad.Refresh()

if ($notepad.MainWindowHandle -eq 0) {
    Stop-Process -Id $notepad.Id -Force -ErrorAction SilentlyContinue
    Write-Warning 'No interactive desktop: Notepad never created a window.'
    Write-Warning 'This session cannot exercise a keyboard hook (headless or low integrity).'
    Write-Warning 'Use "build\winkey.exe --config tinky.ini --self-test" instead.'
    exit 2
}

Remove-Item $log -ErrorAction SilentlyContinue

@"
[logging]
path=$log
flush_ms=500
max_size_kb=0

[filter]
ignore_processes=svc.exe,winkey.exe
ignore_users=

[keys]
capture_modifiers=0
"@ | Set-Content -Path $ini -Encoding ASCII

$daemon = Start-Process $winkey -ArgumentList @('--config', $ini) -PassThru
Start-Sleep -Milliseconds 700

$shell = New-Object -ComObject WScript.Shell
[void]$shell.AppActivate($notepad.Id)
Start-Sleep -Milliseconds 500

$sent = [Injector]::TypeVirtualKeys("hello tinky`nsecond line")
Write-Verbose "injected $sent input events"
Start-Sleep -Milliseconds 1500

try {
    $handle = [System.Threading.EventWaitHandle]::OpenExisting('Global\TinkyStopRequest')
    [void]$handle.Set()
    $handle.Dispose()
} catch {
    Write-Verbose 'stop event not found, using Stop-Process'
}
Start-Sleep -Milliseconds 800
if (-not $daemon.HasExited) { Stop-Process -Id $daemon.Id -Force }
Stop-Process -Id $notepad.Id -Force -ErrorAction SilentlyContinue

if (-not (Test-Path $log)) {
    Write-Host '[-] FAIL: the keylogger produced no log file'
    exit 1
}

Write-Host '--- winkey.log ---'
Get-Content -Path $log | ForEach-Object { Write-Host $_ }

$content = Get-Content -Path $log -Raw
if ($content -match 'hello tinky' -and $content -match '\[ENTER\]') {
    Write-Host ''
    Write-Host '[+] PASS: keystrokes captured with foreground context'
    exit 0
}

Write-Host ''
Write-Host '[-] FAIL: expected text was not found in the log'
exit 1
