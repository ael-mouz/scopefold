# Tinky Winky

A Windows service that impersonates a SYSTEM token and launches a keystroke
logger inside the interactive session. C11 only, built with **CL** and
**NMAKE** under **`/Wall /WX`**, as the subject requires.

```
svc.exe    install | start | stop | delete | status | update <new-svc.exe>
winkey.exe the keylogger, launched and supervised by svc.exe
```

## Why two binaries

A service runs in session 0, which has no input desktop, so a keyboard hook
installed there sees nothing. `svc.exe` therefore duplicates the token of
`winlogon.exe` (a process that already lives in the user's session), impersonates
it, and creates `winkey.exe` on `winsta0\default` with that token. The payload
runs as SYSTEM in the interactive session, where `WH_KEYBOARD_LL` actually
receives input.

## Layout

```
Makefile              root entry point: nmake delegates to c/
c/                    the implementation
  src/tinky.h .c      shared names, limits, paths, UTF-8 writer, console output
  src/config.h .c     tinky.ini parsing, clamping, filter predicates
  src/svc.c           SCM commands, token duplication, session launch, supervision
  src/winkey.c        hook, foreground context, key conversion, log
  Makefile            NMAKE build file
  build.cmd           finds vcvars64.bat, then runs NMAKE
  tinky.ini           runtime configuration (hot-reloaded)
docs/                 architecture, code guide, dev VM, team split
subject/              the 42 subject statement (en.subject.pdf)
provision/, Vagrantfile   optional Windows 11 development VM
```

## Build

From an ordinary PowerShell or cmd prompt:

```bat
cd c
build.cmd
```

`build.cmd` finds Visual Studio (2017 through 2026), loads the x64 developer
environment, verifies that the Windows SDK is visible, and runs NMAKE. Output:
`c\build\svc.exe` and `c\build\winkey.exe`.

`nmake` itself only exists inside a **Developer Command Prompt** (or after
`vcvars64.bat`). There, both of these work:

```bat
nmake                 :: repository root, delegates to c/
nmake /f Makefile     :: inside c\
```

To get `nmake` inside a normal PowerShell window, load the Visual Studio
environment once per window:

```powershell
$vs = "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools"
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64'
```

The compiler line is only `/c /Wall /WX /MT /I"src"` plus six `/wd` numbers that
silence SDK header noise and code-generation notes (C4668, C4710, C4711, C4820,
C4514, C5045). `UNICODE`, `_UNICODE` and `WIN32_LEAN_AND_MEAN` are defined once
in `tinky.h`, so they do not appear as command-line flags.

## Run

Service commands need an elevated prompt. Both binaries and `tinky.ini` must sit
in the same directory.

```bat
svc.exe install
svc.exe start
svc.exe status
svc.exe stop
svc.exe delete
```

`status` prints the SCM state, service PID, wait hint and checkpoint, start type,
image path, and the payload PID when `winkey.exe` is running.

## Mandatory behaviour

- service `tinky`, binary `svc.exe`, commands `install` / `start` / `stop` / `delete`
- `DuplicateTokenEx` on a winlogon token, `ImpersonateLoggedOnUser`,
  `CreateProcessAsUserW` into the console session
- a single keylogger instance (`Global\TinkyWinkeySingleton` mutex)
- the keylogger dies when the service is removed (job object +
  `KILL_ON_JOB_CLOSE`, plus an orphan sweep in `delete`)
- `WH_KEYBOARD_LL` hook, foreground process detection, and a locale-aware,
  human-readable log with timestamp, window title, process and PID

## Bonus behaviour

- hot service update with rollback (`svc.exe update`)
- hot payload restart when `winkey.exe` is replaced
- respawn after a payload crash, relaunch on session change
- process / user / window-title filters (allow and deny lists)
- clipboard capture (`WM_CLIPBOARDUPDATE`)
- JSON-lines output (`format=json`)
- three-deep log rotation (`max_size_kb`)
- live `tinky.ini` reload every 5 s
- SCM failure actions and job-object lifetime
- `status` observability

Not implemented, deliberately: hiding the service from `tasklist`, password-mask
capture, screen/microphone logging, and a remote shell.

## Verification

All of the following were executed on Windows 11 with CL 19.29 and Windows SDK
10.0.19041:

| Check | Result |
|---|---|
| `/Wall /WX` build | clean, 0 warnings |
| install → start → status → stop → delete | PASS, delete leaves `1060` |
| service account / payload account | `NT AUTHORITY\SYSTEM` session 0 / SYSTEM session 4 |
| keystroke capture | `tinky test[ENTER]` with title, process and PID |
| single instance | second launch exits, one process remains |
| filter matrix | process, user, title allow and deny all PASS |
| JSON lines | parses with `ConvertFrom-Json` |
| clipboard | `[CLIPBOARD]: …` entry written |
| rotation | `.1`, `.2`, `.3` created |
| crash respawn | new PID after kill |
| hot payload restart | new PID after replacing the binary |
| update + rollback | hash swapped, then restored on failure |
| live reload | text → JSON without restart |

Not verified here: a physical keyboard (keys were injected with `SendInput`,
same hook path), and logoff/logon session change.

The quick copy-paste commands are in [docs/TESTING.md](docs/TESTING.md); the
same checks with expected output are in [docs/VALIDATION.md](docs/VALIDATION.md).

## Documentation

| Document | Contents |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | session 0, token duplication, job objects, hook budget, failure modes |
| [docs/CODE_GUIDE.md](docs/CODE_GUIDE.md) | module map and a function-by-function walkthrough |
| [docs/TESTING.md](docs/TESTING.md) | one-page copy-paste test sheet |
| [docs/VALIDATION.md](docs/VALIDATION.md) | the same checks with expected output per step |
| [docs/TEAM.md](docs/TEAM.md) | how to split the project between several people |
| [docs/DEV_VM.md](docs/DEV_VM.md) | the optional Windows 11 development VM |
| [subject/en.subject.pdf](subject/en.subject.pdf) | the 42 subject statement (v2) |
