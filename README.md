# Tinky Winky

The 42 *Tinky Winky* subject (version 2): a Windows service that impersonates a
SYSTEM token and launches a keystroke logger inside the interactive session.

Two complete, feature-equivalent implementations sit side by side:

| Folder | Language | Purpose |
|---|---|---|
| [`c/`](c/) | C11, CL + NMAKE | The hand-in implementation. |
| [`cpp/`](cpp/) | C++20, CL + NMAKE | The same design with RAII. Reference / comparison. |

Both build with the toolchain the subject requires — **CL**, **NMAKE**,
**`/Wall /WX`** — and both produce `svc.exe` and `winkey.exe`.

## Repository layout

```
c/                    C implementation: src/, tests/, Makefile, build.cmd, tinky.ini
cpp/                  C++ implementation: src/, tests/, Makefile, build.cmd, tinky.ini
docs/                 architecture, code guide and development-VM guide
subject/              the subject statement (en.subject.pdf)
provision/            PowerShell provisioning for the development VM
Vagrantfile           Windows 11 development VM (optional)
```

### What goes where

- **`c/src/tinky.h` and `tinky.cpp`/`tinky.c`** — the foundation: shared names and
  limits, path helpers (`PathCchCombineEx`, `SHCreateDirectoryExW`), the UTF-8 log
  writer, the service diagnostic trace, and console output that survives
  redirection.
- **`c/src/config.h` / `config.c`** (and the C++ equivalents) — everything about
  `tinky.ini`: the parsed shape, the parser, the clamping, and the filter
  predicates. The ini readers are `static` here because nothing else may parse
  the file.
- **`svc.c` / `svc.cpp`** — service only: SCM commands, the token duplication and
  impersonation guard, session discovery, process launch and the supervision
  loop. The C++ token types live *here* rather than in the shared header, because
  the keylogger and the tests never touch them.
- **`winkey.c` / `winkey.cpp`** — keylogger only: the hook, the foreground context
  cache, key conversion, the block queue and the log flush.

The rule is the usual one: a header declares a module's interface, the `.c`/`.cpp`
defines it, and each module is compiled once and linked into both binaries. Only
genuinely inline things stay in a header — in C++, the `handle` and `scope_exit`
templates, which cannot live anywhere else.

Splitting the single-header design into modules adds ~100 lines of boilerplate
(includes, guards, one prototype per function) and removes the duplicated
`static inline` copies that made every translation unit carry its own copy of
every helper.

A full function-by-function walkthrough lives in [docs/CODE_GUIDE.md](docs/CODE_GUIDE.md);
the Windows design reasoning is in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Building and testing

From the repository root:

```bat
cd c
build.cmd            :: or: nmake /f Makefile
build.cmd test       :: build and run the tests
```

The C++ tree is built the same way from `cd cpp`. Each `build.cmd` locates
`vcvars64.bat` (Visual Studio Build Tools or the full IDE) and then invokes NMAKE.
Build output lands in `c/build/` or `cpp/build/`.

Service commands need an elevated prompt, from the directory holding the built
binaries:

```bat
svc.exe install | start | stop | delete | status
```

## What both implement

Mandatory part: service named `tinky` with `install` / `start` / `stop` /
`delete`; SYSTEM token impersonation via `DuplicateTokenEx` and a
`CreateProcessAsUser` launch into session 1; single keylogger instance; the
keylogger is killed when the service is removed; `WH_KEYBOARD_LL` hook,
foreground process tracking, and a locale-aware, human-readable log.

Bonuses that are ordinary engineering: live configuration reload, in-place
service update, application/user/window-title filtering, clipboard capture,
optional JSON-lines logging, three-deep log rotation, job-object lifetime, SCM
failure actions, respawn of a crashed payload, graceful flush on stop, and a
`status` command that reports the service PID, start type, image path and
payload PID.

Not implemented, in both trees: hiding the service from `sc` / `tasklist`,
password-mask capture, screen/microphone logging, and a remote shell. Those
would turn the exercise into a self-hiding credential stealer with a command
channel.

## Bonus part

The subject allows bonuses of your choice. The list below is split by distinct
behaviour so each idea can be demonstrated on its own; it is not a copy of the
subject's six suggestions. Ideas 1, 4 and 7 map to the subject's bullets; the
others are self-chosen.

Payload hot-swap is not listed as a standalone idea: Windows locks a running
image, so `winkey.exe` cannot be replaced while it runs. Idea 1 is the provable
update path; Idea 2 covers payload recovery.

### 1. Hot service update

**Features:** `svc.exe update <new-svc.exe>`; staged updater in `%TEMP%`; PE
validation; stop → `svc.exe.old` → copy → restart; sharing retry; rollback;
preserves running/stopped state; result in `svc.log`.

**Proof:**
- Install/start, record `(Get-FileHash svc.exe).Hash`.
- Run `svc.exe update .\svc-new.exe`, wait, check the hash equals the new file,
  `sc query tinky` = RUNNING, and `svc.log` contains `update: installed`.
- Rollback: `svc.exe update C:\Windows\System32\cmd.exe`; wait; the old hash is
  restored, the log shows `new image did not start (1053)`, the service is
  RUNNING, and no `.old` file is left.

**Status:** verified in the VM (both trees; rollback in C).

### 2. Payload crash recovery

**Features:** respawn after `winkey.exe` exits (`restart_delay_ms`); session
change detection and relaunch.

**Proof:**
- Install/start; note the `Get-Process winkey` PID.
- Stop that process; after the restart delay a new PID appears and `svc.log`
  records the exit and relaunch.
- Log off/log on; the supervisor notices the console session changed and
  relaunches the payload.

**Status:** start/stop observed; the kill/respawn demo remains a live test.

### 3. Lifetime and cleanup

**Features:** job object with `KILL_ON_JOB_CLOSE`; orphan sweep on delete;
graceful stop and final flush; SCM failure actions.

**Proof:**
- `sc qfailure tinky` shows the 5 s / 10 s restart actions.
- `svc.exe stop` → `Get-Process winkey` is empty.
- Start a stray `winkey.exe` at the payload path, run `svc.exe delete` → the
  process is gone and `sc query` returns 1060.
- Stop while typing; the last block is flushed, not lost.

**Status:** stop/delete observed; `sc qfailure` and orphan demo remain.

### 4. Application/user filtering

**Features:** `ignore_processes`; `ignore_users`; account lookup only when the
user filter is configured.

**Proof:**
- `config_test.exe` assertions cover the default `svc.exe,winkey.exe` list and
  loaded filters.
- Live: set `ignore_processes=notepad.exe`; type in Notepad and elsewhere; no
  Notepad block appears.
- Set `ignore_users=<current user>`; no blocks are written.

**Status:** unit tests verified; live demo needs the VM desktop.

### 5. Window-title filtering

**Features:** `only_titles` / `ignore_titles`; case-insensitive substring;
deny beats allow.

**Proof:**
- `config_test.exe` `test_title_filters` covers allow/deny, substring,
  deny-wins and empty-list cases.
- Live: `only_titles=Notepad`; type in Notepad and Chrome; only Notepad is
  captured. Then `ignore_titles=Notepad`; Notepad is skipped.

**Status:** unit tests verified; live demo needs the desktop.

### 6. Live configuration reload

**Features:** `tinky.ini` re-read every 5 s; filters, format, path and sizes
apply without restart.

**Proof:**
- Run `winkey.exe --config tinky.ini --verbose`.
- Edit `flush_ms` and `format=json`.
- Within 5 s the console prints `configuration reloaded`, and new blocks appear
  in JSON without restarting the process.

**Status:** code path exists; demo remains.

### 7. Clipboard capture

**Features:** `WM_CLIPBOARDUPDATE`; same context/header as keystrokes; active
filters; 16 384-character cap; text or `"type":"clipboard"` record.

**Proof:**
- On the VM desktop, `Set-Clipboard "secret"`; `winkey.log` gets
  `[CLIPBOARD]: secret` with the foreground header.
- Copy from an ignored process; no entry appears.
- Copy a 20 000-character string; only 16 384 characters are logged.
- With `format=json`, the record has `"type":"clipboard"` and parses with
  `ConvertFrom-Json`.

**Status:** implemented; live demo needs the desktop.

### 8. JSON-lines output

**Features:** `format=json`; escaped `title`/`process`/`text`/`type`; ISO 8601
timestamps.

**Proof:**
- `winkey.exe --self-test` with a JSON ini → PASS.
- Inspect a line: `{"ts":"...","type":"keys","title":"...","process":"...","pid":...,"text":"..."}`;
  `ConvertFrom-Json` succeeds.
- `config_test.exe` `test_json` checks quotes, backslashes and control
  characters.

**Status:** verified (self-test and a direct JSON probe).

### 9. Log rotation

**Features:** `.1` → `.2` → `.3`; `.3` discarded; driven by `max_size_kb`.

**Proof:**
- Set `max_size_kb=1`; generate more than 1 KiB; `dir winkey.log*` shows `.1`.
- Repeat twice: `.2` then `.3` appear; a fourth rotation replaces `.3` and
  shifts the rest.
- `config_test.exe` asserts `.1`, `.2`, `.3` and that `max_size_kb=0` disables
  rotation (C++ `config_test.cpp`; the C code shares the logic).

**Status:** C++ test verified; the C code shares the logic; live `dir` demo
optional.

### 10. Service status observability

**Features:** `svc.exe status` reports SCM state, service PID, wait
hint/checkpoint, start type, image path and payload PID.

**Proof:**
- Compare `svc.exe status` with `sc query tinky`: state and PID match.
- Compare `  service pid` with `(Get-Process svc).Id`.
- Compare `  payload: winkey.exe pid N` with `(Get-Process winkey).Id`.
- Stop/start and watch the state and PIDs change.

**Status:** verified in the VM.

If the bonus is capped at five ideas, a strong independent set is 1, 3, 4, 7
and 10; the rest stay documented and testable.

## Design decisions inside the modules

- **One key table.** Every key logged as a token — modifiers, `[ENTER]`, `[F5]` —
  is a row with a `kind` field. C looks it up with `find_key`, C++ with
  `std::ranges::find`. Adding a key is one line.
- **One command table.** `install` / `start` / `stop` / `delete` / `status` /
  `update` are `{name, arg, handler}` rows, and the usage text is generated from
  the same table.
- **One open/close path.** `with_service()` — a function pointer in C, a template
  taking a lambda in C++ — owns the SCM handles and the error reporting.
- **Named limits.** `TINKY_FLUSH_MIN` / `TINKY_RESTART_MAX` and friends instead
  of bare `250` / `60000` in the parser.
- **`list_has` scans in place.** No 512-byte scratch copy, so a long filter list
  can no longer be silently truncated.

## Size — measured

| | C | C++ |
|---|---|---|
| Source files | 7 | 7 |
| Total lines | 2 572 | 2 613 |
| Lines that are code | 2 031 | 2 134 |
| `svc.exe` | 158 720 B | 429 568 B |
| `winkey.exe` | 158 720 B | 430 592 B |
| Assertions | 41 | 41 |
| `/wd` suppressions | 6 | 8 |

The split costs ~100 lines against the single-header version and buys real
module boundaries. The C tree is also ~6 KB smaller per binary, because the
foundation is now compiled once instead of being duplicated into each unit.

## Libraries used

Everything is the standard library or the Windows SDK, so a machine with Visual
Studio Build Tools builds this with no extra install, and the binaries need
nothing at runtime (`/MT`, static CRT).

| Where | Uses |
|---|---|
| C paths | `pathcch.h` — `PathCchCombineEx`, `PathCchRemoveFileSpec` |
| C directories | `shlobj.h` — `SHCreateDirectoryExW` |
| C strings | `strsafe.h` — `StringCchPrintfW` / `StringCchCopyW` |
| C++ paths | `std::filesystem` |
| C++ text | `std::format`, `std::wstring`, `std::string_view`, `std::optional` |
| C++ algorithms | `std::ranges::find`, `std::any_of`, `std::find_if_not` |
| C++ ownership | move-only `handle` + `scope_exit` |

**WIL** would replace the hand-written ownership code (~200 lines in C++) with
Microsoft's `unique_handle` / `unique_token` / `impersonate_token`. It is not
vendored here: the build environment has no vcpkg or nuget. Dropping
`include/wil` into `cpp/` and swapping the types is mechanical.

## Verification status

Verified for **both** trees: clean `/Wall /WX` build with NMAKE, all 41
configuration assertions green, capture pipeline green through
`winkey.exe --self-test` in both text and JSON modes, live ini reload observed,
singleton enforced, three-deep log rotation (C++ test), generated usage text, and
an elevated Windows 11 VM cycle covering `install`, `start`, `status`, `stop`,
`update` (with the service both running and stopped) and `delete`.

Not verified in the VM: **live keyboard hook delivery** — the payload starts, but
no interactive user typed into it, and UIPI is still a factor. One real typing
cycle on the VM closes that gap.

## Development VM

The repository includes a Windows 11 Vagrant VM with MSVC, the Windows SDK and
NMAKE, plus a **Tinky Developer Prompt** that loads the toolchain and opens the
shared repository at `C:\workspace\tinky-winkey`.

```powershell
$env:VAGRANT_HOME = Join-Path $PWD '.vagrant-home'
vagrant up --provider=virtualbox
```

See [docs/DEV_VM.md](docs/DEV_VM.md) for requirements, lifecycle commands and
download troubleshooting.

## Documentation

| Document | Contents |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | session 0, token duplication, job objects, the hook budget and failure modes |
| [docs/CODE_GUIDE.md](docs/CODE_GUIDE.md) | module map and a function-by-function walkthrough |
| [docs/DEV_VM.md](docs/DEV_VM.md) | the Windows 11 development VM |
| [subject/en.subject.pdf](subject/en.subject.pdf) | the 42 subject statement (v2) |

## Which one to hand in

The C tree: smaller, already reviewed twice, and its binaries are a third of
the size. The C++ tree is the reference for the cleaner ownership model.
