# C implementation

The hand-in tree. Windows service plus keylogger, built with CL and NMAKE under
`/Wall /WX`. See the [root README](../README.md) for the comparison with the C++
tree.

## Layout

```
Makefile              NMAKE build file (CL, /Wall /WX)
build.cmd             finds vcvars64.bat, then runs NMAKE
tinky.ini             configuration read by both binaries
src/tinky.h           foundation interface: names, limits, paths, output
src/tinky.c           foundation implementation
src/config.h          tinky_config, config_load, list_has
src/config.c          ini parsing, validation, clamping
src/svc.c             service: SCM commands, token, supervision
src/winkey.c          keylogger: hook, context, conversion, log
tests/config_test.c   unit tests for the configuration layer
scripts/test-winkey.ps1  interactive smoke test for the keylogger
../docs/ARCHITECTURE.md  how and why it works
```

`tinky.c` and `config.c` are compiled once and linked into `svc.exe`,
`winkey.exe` and the test binary. Headers only declare them.

## Building

```bat
build.cmd
```

or from an **x64 Native Tools Command Prompt**:

```bat
nmake /f Makefile
```

Output lands in `build\svc.exe` and `build\winkey.exe`.

`/Wall /WX` is on, so every warning is an error. Six `/wd` switches silence code
generation notes and SDK header noise; the reason for each is at the top of the
[Makefile](Makefile). No diagnostic that could indicate a real defect is
suppressed.

## Installing and running

Both binaries must sit next to `tinky.ini`, because the service resolves the
payload and configuration relative to its own image path. Service commands need
an elevated prompt:

```bat
svc.exe install
svc.exe start
svc.exe status
svc.exe stop
svc.exe delete
```

## The log

`winkey.log`, UTF-8, next to the binaries by default. One block per foreground
window (or per idle gap):

```
[11/16/2026 5:20:27 PM] - 'winkey.c - TINKY-WINKEY - Visual Studio Code' (Code.exe, pid 15312)
hello[ENTER][BACKSPACE][TAB]
```

- The timestamp follows the current locale (`GetDateFormatEx` /
  `GetTimeFormatEx`), so `en-US` writes `11/16/2026 5:20:27 PM` and `fr-FR`
  writes `16/11/2026 17:20:27`.
- Characters use the keyboard layout of the foreground window's thread
  (`ToUnicodeEx`), so AZERTY, QWERTZ and Dvorak produce what was actually typed,
  including dead-key compositions.
- Non-printable keys become bracketed tokens: `[ENTER]`, `[TAB]`, `[BACKSPACE]`,
  `[LEFT]`, `[F5]`, `[PRINTSCREEN]`; combinations become `[CTRL+S]`, `[ALT+F4]`.
- AltGr is treated as AltGr, not Ctrl+Alt, so a French layout writes `@`
  rather than `[CTRL+ALT+0]`.
- Clipboard updates become `[CLIPBOARD]: <text>` entries with the same
  timestamp/context header. A snapshot is capped at 16 384 characters and is
  skipped for filtered processes and users.
- Rotation keeps three archives, `winkey.log.1` to `.3`; `.3` is deleted as the
  oldest.

## Configuration

`tinky.ini` is re-read by `winkey.exe` every five seconds, so edits apply live.

| Key | Meaning |
|---|---|
| `[logging] path` | log file; empty means `<install dir>\winkey.log` |
| `[logging] max_size_kb` | rotate at this size, `0` disables rotation |
| `[logging] flush_ms` | idle time before a block is written |
| `[filter] ignore_processes` | comma separated, case insensitive |
| `[filter] ignore_users` | comma separated; empty logs every user |
| `[service] restart_delay_ms` | respawn delay if the payload dies |
| `[service] hot_update` | restart the payload when `winkey.exe` changes |
| `[keys] capture_modifiers` | log `[SHIFT]` / `[CTRL]` when pressed alone |

An explicitly empty `ignore_processes=` clears the default list; an absent key
keeps it. That distinction is why the ini reader uses a sentinel default.

## Tests

```bat
nmake /f Makefile test
```

builds and runs `build\config_test.exe`: 26 assertions over list matching,
defaults, ini parsing, the missing-key-versus-empty-value distinction, and the
numeric clamps.

```bat
winkey.exe --config tinky.ini --self-test
```

feeds synthetic keystrokes through the real capture pipeline (context detection,
`ToUnicodeEx` conversion, buffering, log writing) and asserts the log contains
`hello[ENTER][BACKSPACE][TAB]`. It needs no keyboard and no interactive desktop,
and writes to `<log>.selftest` so the production log is untouched.

`scripts\test-winkey.ps1` is the interactive variant: it launches Notepad,
injects text with `SendInput` and checks the log. It needs a real desktop and
reports that instead of failing when there is none.

## Verification status

Verified here: clean `/Wall /WX` build, 26/26 assertions, capture pipeline
through `--self-test`, live ini reload, singleton enforcement, log rotation.

Clipboard capture was added afterwards; rebuild and rerun the tests before
handing in.

Not verifiable here: **live keyboard hook delivery** (this session is low
integrity with no `explorer.exe`; UIPI blocks a low-integrity hook from seeing
input aimed at a higher-integrity process) and **service
install/start/stop/delete** (needs elevation). Run one elevated cycle on the
Windows 10+ VM to close that gap.

## Not implemented

Hiding the service from `sc` / `tasklist`, password-mask capture,
screen/microphone logging and a remote shell. Those would turn the exercise into
a self-hiding credential stealer with a command channel.
