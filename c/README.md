# C implementation

Windows service plus keylogger, C11, built with CL and NMAKE under
`/Wall /WX`. See the [root README](../README.md) for the project overview.

## Layout

```
Makefile              NMAKE build file
build.cmd             finds vcvars64.bat, then runs NMAKE
tinky.ini             configuration read by both binaries
src/tinky.h           shared names, limits, paths, output interface
src/tinky.c           paths, UTF-8 append, JSON writer, console output
src/config.h          tinky_config, config_load, list_has, title_allowed
src/config.c          ini parsing, validation, clamping
src/svc.c             service: SCM commands, token, supervision, update
src/winkey.c          keylogger: hook, context, conversion, log
```

`tinky.c` and `config.c` are compiled once and linked into both binaries.

## Build

From an ordinary prompt:

```bat
build.cmd
```

It locates Visual Studio (2017 through 2026), loads the x64 developer
environment, checks that the Windows SDK is visible, and runs NMAKE. Output lands
in `build\svc.exe` and `build\winkey.exe`.

Inside a **Developer Command Prompt** (or after `vcvars64.bat`), plain NMAKE
works too:

```bat
nmake /f Makefile
```

### Using nmake directly

`nmake.exe` ships with Visual Studio but is not on the normal system `PATH`;
PowerShell does not load the Visual Studio environment by itself. Two ways to
get it:

**1. Developer Command Prompt.** Start menu → *x64 Native Tools Command Prompt
for VS 2019* (or 2022), then:

```bat
cd C:\path\to\tinky-winkey\c
nmake -f Makefile
```

**2. PowerShell, once per window.** Load the environment, then call NMAKE:

```powershell
$vs = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools"
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64'
cd C:\path\to\tinky-winkey\c
nmake -f Makefile
```

`build.cmd` runs that same setup step automatically (and repairs the SDK
detection when VS2019 cannot see a separately installed SDK), which is why it
works from a plain prompt. In PowerShell, a script in the current directory must
be invoked with `.\build.cmd`, not `build.cmd`.

Compiler flags are `/c /Wall /WX /MT /I"src"` plus six `/wd` switches. Each
suppression is a note or SDK-header warning, never a defect in this code:

| Switch | Silences |
|---|---|
| `/wd4514` | unreferenced inline function removed |
| `/wd4668` | undefined preprocessor symbol (raised inside the SDK) |
| `/wd4710` | function not inlined |
| `/wd4711` | inline function not expanded |
| `/wd4820` | structure padding added |
| `/wd5045` | Spectre mitigation notice (meaningful only with `/Qspectre`) |

`/MT` keeps the binaries independent of the VC++ redistributable.

## Install and run

Both binaries must sit next to `tinky.ini`; the service resolves the payload and
the configuration relative to its own image path. Service commands need an
elevated prompt.

```bat
svc.exe install
svc.exe start
svc.exe status
svc.exe stop
svc.exe delete
svc.exe update C:\path\to\new-svc.exe
```

`install` registers the service as `LocalSystem`, automatic start, with failure
actions (restart 5 s, restart 10 s). `status` prints SCM state, service PID, wait
hint/checkpoint, start type, image path and payload PID.

## The log

`winkey.log`, UTF-8, next to the binaries by default. One block per foreground
window or idle gap:

```
[11/16/2026 5:20:27 PM] - 'winkey.c - TINKY-WINKEY - Visual Studio Code' (Code.exe, pid 15312)
hello[ENTER][BACKSPACE][TAB]
```

- The timestamp uses the current locale (`GetDateFormatEx` / `GetTimeFormatEx`).
- Characters come from the foreground thread's layout (`ToUnicodeEx`), so
  AZERTY, QWERTZ and Dvorak produce what was typed, dead keys included.
- Non-printable keys become `[ENTER]`, `[TAB]`, `[BACKSPACE]`, `[F5]`,
  `[CTRL+S]`, `[ALT+F4]`.
- Clipboard updates become `[CLIPBOARD]: <text>` with the same header, capped at
  16 384 characters.
- Rotation keeps `winkey.log.1` to `.3`; `.3` is deleted as the oldest.
- `format=json` writes one escaped JSON object per line, with an ISO 8601
  timestamp and `"type":"keys"` or `"type":"clipboard"`.

## Configuration

`tinky.ini` is re-read by `winkey.exe` every five seconds.

| Key | Meaning |
|---|---|
| `[logging] path` | log file; empty means `<install dir>\winkey.log` |
| `[logging] max_size_kb` | rotate above this size, `0` disables rotation |
| `[logging] flush_ms` | idle time before a block is written |
| `[logging] format` | `text` (default) or `json` |
| `[filter] ignore_processes` | comma separated, case insensitive |
| `[filter] ignore_users` | comma separated; empty logs every user |
| `[filter] ignore_titles` | window title substrings to skip |
| `[filter] only_titles` | when set, capture only these windows |
| `[service] restart_delay_ms` | respawn delay if the payload dies |
| `[service] hot_update` | restart the payload when `winkey.exe` changes |
| `[keys] capture_modifiers` | log `[SHIFT]` / `[CTRL]` when pressed alone |

An explicitly empty `ignore_processes=` clears the default list; an absent key
keeps it. Title entries are substrings, and the deny list wins over the allow
list.

## Updating the service

`update` stages a copy of the current `svc.exe` in `%TEMP%`, prints
`Update scheduled` and exits so the copy can replace the running image. The copy
stops the service, renames the old image to `svc.exe.old`, installs the new one,
and restarts the service if it was running. If the new image does not start, the
backup is restored and the old service is started again.

The source must be a PE image and must not be the running `svc.exe`. The command
returns before the swap completes; check `svc.log` or `status` a few seconds
later.

## Verified

Clean `/Wall /WX` build; full install/start/status/stop/delete cycle; payload
runs as SYSTEM in the interactive session and records keystrokes with title,
process and PID; single instance; process/user/title filters; JSON; clipboard;
rotation; crash respawn; hot payload restart; in-place update with rollback;
live ini reload.

Not verified: physical keyboard typing (keys were injected with `SendInput`,
which takes the same hook path) and logoff/logon session change.

The commands that reproduce each check are in
[../docs/VALIDATION.md](../docs/VALIDATION.md).

## Not implemented

Hiding the service from `sc` / `tasklist`, password-mask capture, screen or
microphone logging, and a remote shell.
