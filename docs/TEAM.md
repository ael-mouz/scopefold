# Splitting the project between several people

The code is three modules with a one-way dependency, so it splits cleanly along
file boundaries. Nobody should need to edit a file owned by someone else.

```
tinky.c / config.c   (foundation + configuration)   <- no dependency on the rest
        ^
        |
   svc.c     winkey.c     (independent of each other)
```

## The three tracks

### Track 1 — Service and SCM (`src/svc.c`, first half)

**Owns:** `wmain`, `dispatch`, `service_main`, `control`, `report`,
`supervise`, the job object, and the commands `install`, `start`, `stop`,
`delete`, `status`.

**Must know**
- How the SCM works: `OpenSCManager`, `CreateService`, `OpenService`,
  `StartService`, `ControlService`, `CloseServiceHandle`, `SetServiceStatus`,
  `RegisterServiceCtrlHandlerEx`.
- The service state machine: `START_PENDING` → `RUNNING` → `STOP_PENDING` →
  `STOPPED`, and that `dwCheckPoint`/`dwWaitHint` must move.
- Why the service is `LocalSystem`, and why it runs in session 0.
- `SERVICE_TABLE_ENTRY` and `StartServiceCtrlDispatcher` (the "no arguments"
  entry path).
- Job objects: `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, `AssignProcessToJobObject`.
- `QueryServiceStatusEx`, `QueryServiceConfig`, failure actions.

**Definition of done**
`install`, `start`, `status`, `stop`, `delete` work from an elevated prompt; a
second `start` is harmless; `delete` leaves `sc query tinky` at 1060; `status`
prints state, PID, start type, image path and payload PID.

**Demo questions you should answer**
- Why does the service need `RegisterServiceCtrlHandlerEx`, and what happens if
  `SetServiceStatus` is not called within the SCM timeout?
- What kills the keylogger when the service is deleted? Show the line.
- Why is `dwCheckPoint` reset to 0 in `SERVICE_RUNNING`?

---

### Track 2 — Token, session and launch (`src/svc.c`, second half)

**Owns:** `enable_privilege`, `pid_in_session`, `system_token`, `launch`,
`kill_child`, `file_stamp`, plus `update` (`module_path`, `is_pe_image`,
`move_with_retry`, `apply_update`, `cmd_update`).

**Must know**
- Access tokens: primary vs impersonation, `OpenProcessToken`,
  `DuplicateTokenEx(..., TokenPrimary)`, `ImpersonateLoggedOnUser`,
  `RevertToSelf`.
- Why `winlogon.exe` is the source: it lives in the interactive session and runs
  as SYSTEM.
- `CreateProcessAsUser` vs `CreateProcessWithToken`; which privilege each needs
  (`SeAssignPrimaryTokenPrivilege` vs `SeImpersonatePrivilege`), and why
  `RevertToSelf` must happen before the fallback.
- Session ids: `ProcessIdToSessionId`, `WTSGetActiveConsoleSessionId`,
  `winsta0\default`.
- Why the child is created `CREATE_SUSPENDED` (assign to job first) and with
  `CREATE_NO_WINDOW`.
- Updating a running image: rename, copy, sharing violations, rollback.

**Definition of done**
The payload runs as `NT AUTHORITY\SYSTEM` in the console session (verify with
`Get-CimInstance Win32_Process | Invoke-CimMethod GetOwner`), the service logs
`payload started: pid N`, and `svc.exe update` swaps the binary and rolls back
when the new image cannot start.

**Demo questions you should answer**
- Why can a service not simply install the keyboard hook itself?
- What exactly does `DuplicateTokenEx` add that `OpenProcessToken` lacks?
- What happens if the payload lands in session 0 anyway?
- Why is `svc.exe` copied to `%TEMP%` before it replaces itself?

---

### Track 3 — Keylogger (`src/winkey.c`)

**Owns:** the hook and message loop, the context cache, key conversion, the
block queue, the log writer, clipboard, rotation, the ini reload, and the
single-instance mutex.

**Must know**
- `WH_KEYBOARD_LL`, `KBDLLHOOKSTRUCT`, `CallNextHookEx`, `HC_ACTION`, and that
  the hook is delivered as a message — a message pump is mandatory.
- Why the callback must not block: Windows silently removes slow low-level hooks
  (`LowLevelHooksTimeout`).
- `GetForegroundWindow`, `GetWindowTextW`, `GetWindowThreadProcessId`,
  `QueryFullProcessImageNameW`, `OpenProcessToken` + `LookupAccountSidW`.
- `ToUnicodeEx`, `GetKeyboardLayout(thread)`, dead keys, AltGr.
- Buffering: `block`, `context`, the ring, `flush_ms`, timers.
- `AddClipboardFormatListener`, `WM_CLIPBOARDUPDATE`, `CF_UNICODETEXT`.
- Log rotation and the JSON writer.

**Definition of done**
Typing in Notepad produces one block with the correct title, process, PID,
locale timestamp and `[ENTER]`/`[TAB]` tokens; filters suppress the right
windows; clipboard copies appear; rotation produces `.1/.2/.3`; editing
`tinky.ini` changes behaviour within 5 s.

**Demo questions you should answer**
- What happens if the hook callback writes to disk?
- Why is the context cached per foreground window instead of per keystroke?
- How does the code make sure text typed in window A is not attributed to
  window B?
- Where do dead keys go, and why is `ToUnicodeEx` called twice?
- How is a second keylogger prevented from running?

---

### Track 4 — Foundation, build and validation (`src/tinky.c`, `src/config.c`, `Makefile`)

**Owns:** `tinky.h`, `tinky.c`, `config.h`, `config.c`, `Makefile`, `build.cmd`,
`tinky.ini`, and the verification report.

**Must know**
- The shared contract: every name and limit in `tinky.h`.
- Path handling: `PathCchCombineEx`, `PathCchRemoveFileSpec`,
  `SHCreateDirectoryExW`, long paths.
- UTF-8 conversion (`WideCharToMultiByte`) and append-only writes.
- `GetPrivateProfileStringW` and the absent-vs-empty sentinel.
- Clamping and defaults; comma list scanning; case-insensitive matching.
- The build: `cl /Wall /WX`, NMAKE syntax, which warnings need `/wd`, static
  CRT, and why `UNICODE` is defined in the header.
- How to run the live SCM cycle and record evidence.

**Definition of done**
Clean `/Wall /WX` build from the repository root, correct defaults, filters and
JSON escaping, and a verification table with commands and observed output.

**Demo questions you should answer**
- Why does `GetPrivateProfileStringW` need a sentinel to tell absent from empty?
- What does `/Wall /WX` change, and why are the `/wd` switches legitimate?
- Why is `/MT` used?
- What happens if `tinky.ini` is missing or has garbage values?

---

## Shared knowledge (everyone)

- The subject: mandatory items and bonus ideas; bonus only counts if mandatory is
  perfect.
- Session 0 has no input desktop; the interactive session does.
- The two binaries and the contract between them: service name `tinky`, payload
  `winkey.exe`, config `tinky.ini`, stop event `Global\TinkyStopRequest`, mutex
  `Global\TinkyWinkeySingleton`.
- The log line format and where the log lives.
- How to build (`nmake` at the root) and how to run the elevated cycle.

## Suggested order of work

1. **Foundation first (Track 4).** Until `tinky.h`, `config.c` and the Makefile
   exist, nobody else can compile.
2. **Service skeleton (Track 1)** with a stub payload: install/start/stop/delete
   and the SCM loop.
3. **Token and launch (Track 2)**, once the skeleton runs: payload as SYSTEM in
   the console session.
4. **Keylogger (Track 3)** against the real service.
5. **Bonuses and validation (all),** then the verification table.

## Milestones and hand-offs

| Milestone | Produces | Unblocks |
|---|---|---|
| M1 | `tinky.h`, `config.c`, Makefile, empty `svc.c`/`winkey.c` | everyone |
| M2 | service installs, starts, stops, deletes; logs a message | token work |
| M3 | payload launched as SYSTEM in the console session | keylogger work |
| M4 | keystrokes, context, filters, log | bonus work |
| M5 | clipboard, JSON, rotation, reload, update, respawn | validation |
| M6 | verification table, docs | turn-in |

## Working rules

- One owner per file. `svc.c` is the only file two people might want; split it by
  function, not by editing simultaneously. If that becomes painful, move the
  token/launch block into `src/security.c` — the Makefile needs one new rule.
- Rebase on `main` before pushing; never force-push.
- Every merge must build with `/Wall /WX` and run the SCM cycle, even if the
  change looks local.
- The person who writes a function documents its failure mode in
  `docs/ARCHITECTURE.md` §8.

## Two-person split (the one to use)

The four tracks collapse like this: A takes Tracks 1 + 2 and the build/release
half of Track 4; B takes Track 3 and the foundation/config half of Track 4.

### Ownership

| | You (A) — service and release | Your friend (B) — keylogger and data |
|---|---|---|
| Files | `src/svc.c`, `Makefile`, `build.cmd` | `src/winkey.c`, `src/tinky.c`, `src/tinky.h`, `src/config.c`, `src/config.h`, `tinky.ini` |
| Also owns | the release: build, flags, packaging, `docs/TESTING.md` runs | the log format, filters, JSON, clipboard, docs examples |
| Reviews | the update/rollback path, SCM states, `status` | log format, filter semantics, rotation edge cases |

### Mandatory checks

| Requirement | Owner |
|---|---|
| C only, CL + NMAKE, `/Wall /WX`, 0 warnings | A |
| binary `svc`, service `tinky` | A |
| `install` / `start` / `stop` / `delete` | A |
| impersonate a SYSTEM token | A |
| launch the keylogger in the background | A |
| only one keylogger instance | B |
| keylogger killed on removal | A |
| `winkey` name, foreground detection | B |
| low-level hook, every keystroke | B |
| timestamp + process + keys, human readable | B |
| locale-aware date | B |

### Bonus checks

| Bonus | Owner |
|---|---|
| hot service update | A |
| update rollback | A |
| crash respawn | A |
| hot payload restart | A |
| SCM failure actions | A |
| `status` command | A |
| clipboard capture | B |
| process filter | B |
| user filter | B |
| title allow-list | B |
| title deny-list | B |
| JSON output | B |
| rotation | B |
| live ini reload | B |

Count: A owns 12 checks, B owns 13. Both must be able to run the full mandatory
block, because the evaluator may ask either of you to start from `install`.

### What you focus on (A)

- SCM lifecycle and the service state machine (`START_PENDING` → `RUNNING` →
  `STOP_PENDING` → `STOPPED`, checkpoints, wait hints).
- Tokens and sessions: why session 0 has no keyboard, `DuplicateTokenEx` to a
  primary token, `ImpersonateLoggedOnUser` / `RevertToSelf`, the
  `CreateProcessAsUser` → `CreateProcessWithToken` fallback, and the session
  verification after launch.
- Job object (`KILL_ON_JOB_CLOSE`) and the orphan sweep in `delete`.
- Replacing a running image: staging in `%TEMP%`, rename, copy, rollback on a
  1053 failure, preserving the running/stopped state.
- Failure actions, `status` fields, and reading `svc.log`.

Must demo without notes: install → start → status (payload PID) → SYSTEM owner →
stop → delete → 1060; `sc qfailure`; update with a new image; rollback with
`cmd.exe`; kill the payload and show the respawn; replace `winkey.exe` and show
the hot restart.

### What your friend focuses on (B)

- `WH_KEYBOARD_LL` and the message pump; why the callback must not block
  (`LowLevelHooksTimeout`).
- Foreground context caching: one `GetForegroundWindow` per key, expensive
  lookups only on window change.
- Key conversion: `ToUnicodeEx`, the foreground thread's layout, dead keys,
  AltGr, `[CTRL+X]`.
- Buffering: `block` carries its own context, queue + timer flush, the
  `flush_ms` idle rule.
- Filters: process, user, title allow/deny, deny wins, absent-vs-empty ini.
- Clipboard listener, JSON escaping, rotation `.1/.2/.3`, live reload, the
  single-instance mutex.

Must demo without notes: type in Notepad and show the block; each filter; one
clipboard copy; a JSON line parsed with `ConvertFrom-Json`; rotation files; an
ini edit applied without restart; a second `winkey.exe` exiting.

### Shared

- Everyone reads the subject and can explain the mandatory part.
- Everyone can build (`c\build.cmd`), run the mandatory block from
  [docs/TESTING.md](TESTING.md), and clean up (`stop`, `delete`, no processes).
- Before a demo, both of you run the mandatory block once on the machine that
  will be used, so a forgotten `install` cannot derail the evaluation.

## Peer-evaluation prep

Each owner should be able to, without notes:

1. Explain the requirement and point at the code that satisfies it.
2. Demo it live.
3. Name the failure mode and how the code reacts.
4. Change one behaviour on request (a filter value, a delay, a log field) without
   breaking the others.
