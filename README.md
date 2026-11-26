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

Bonuses that are ordinary engineering: live configuration reload, runtime
payload hot-swap, application/user/window-title filtering, clipboard capture,
optional JSON-lines logging, three-deep log rotation, job-object lifetime, SCM
failure actions, respawn of a crashed payload, graceful flush on stop, and a
`status` command that reports the service PID, start type, image path and
payload PID.

Not implemented, in both trees: hiding the service from `sc` / `tasklist`,
password-mask capture, screen/microphone logging, and a remote shell. Those
would turn the exercise into a self-hiding credential stealer with a command
channel.

## Design decisions inside the modules

- **One key table.** Every key logged as a token — modifiers, `[ENTER]`, `[F5]` —
  is a row with a `kind` field. C looks it up with `find_key`, C++ with
  `std::ranges::find`. Adding a key is one line.
- **One command table.** `install` / `start` / `stop` / `delete` / `status` are
  `{name, handler}` rows, and the usage text is generated from the same table.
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
| Total lines | 2 334 | 2 402 |
| Lines that are code | 1 824 | 1 941 |
| `svc.exe` | 154 624 B | 419 840 B |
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
singleton enforced, three-deep log rotation (C++ test), generated usage text. The
clipboard listener and the richer `status` output compile in both trees but need
an interactive desktop and an installed service respectively, so the self-test
does not exercise them.

Not verifiable without an elevated interactive session, for both: **live
keyboard hook delivery** and **service install/start/stop/delete**. This
development session is low integrity with no `explorer.exe`, and installing a
service needs elevation. One elevated cycle on the Windows 10+ VM closes that
gap.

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
