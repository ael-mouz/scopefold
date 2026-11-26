# Code guide

How the project is put together, what every function does, and why the pieces are
ordered the way they are. For the "why" of the Windows design (session 0, tokens)
see [`ARCHITECTURE.md`](ARCHITECTURE.md).

---

## 1. The two binaries

| Binary | Runs as | Session | Responsibility |
|---|---|---|---|
| `svc.exe` | `LocalSystem`, started by the SCM | 0 | register the service, steal a SYSTEM token from the interactive session, launch and supervise the payload |
| `winkey.exe` | SYSTEM (the duplicated token) | 1 (the user's desktop) | install the keyboard hook, track the foreground window, write the log |

They are two programmes because a service cannot see the keyboard: session 0 has
no input desktop. `svc.exe` exists to bridge that gap, and that is the only
reason `CreateProcessAsUser` and `DuplicateTokenEx` appear at all.

---

## 2. Module map

```
                    +-------------------+
                    |   svc.exe         |
                    +---------+---------+
                              |
        +---------------------+----------------------+
        |                                            |
   config.c  <-- tinky.c -->                    (same two modules)
   tinky.ini parsing    paths + output
        |                                            |
        +---------------------+----------------------+
                              |
                    +---------v---------+
                    |   winkey.exe      |
                    +-------------------+
```

Compiled once, linked into every binary:

| Module | Header | Source | Owns |
|---|---|---|---|
| foundation | `tinky.h` | `tinky.c` | shared names, buffer limits, tunables, path helpers, UTF-8 file append, `trace`, console output |
| configuration | `config.h` | `config.c` | `tinky_config`, the `tinky.ini` parser, clamping, `list_has` |

One translation unit per binary:

| Binary | Source | Owns |
|---|---|---|
| service | `svc.c` | SCM commands, tokens, session lookup, process launch, supervision loop |
| keylogger | `winkey.c` | hook, context cache, key conversion, block queue, log writing |

Dependency direction is strictly one way:

```
svc.c    ->  config.h  ->  tinky.h
winkey.c ->  config.h  ->  tinky.h
config.c ->  tinky.h
tinky.c  ->  (Win32 only)
```

Nothing in the foundation knows about the service or the keylogger, and neither
binary includes the other's code.

---

## 3. Shared constants (`tinky.h`)

| Name | Value | Used by |
|---|---|---|
| `TINKY_SERVICE` | `L"tinky"` | SCM registration, `sc` lookups |
| `TINKY_PAYLOAD` | `L"winkey.exe"` | service launch, orphan sweep |
| `TINKY_INI` | `L"tinky.ini"` | both binaries |
| `TINKY_LOG` / `TINKY_SVC_LOG` | `winkey.log` / `svc.log` | keylogger / service trace |
| `TINKY_MUTEX` | `Global\TinkyWinkeySingleton` | single-instance rule |
| `TINKY_STOP` | `Global\TinkyStopRequest` | polite "flush and exit" signal |
| `TINKY_DESKTOP` | `winsta0\default` | the desktop the payload is created on |
| `TINKY_PATH` / `TINKY_NAME` / `TINKY_LIST` | 1024 / 128 / 512 | buffer contracts |

Tunables (an enum, so defaults and clamps cannot drift apart):
`TINKY_LOG_KIB_DEFAULT/MAX`, `TINKY_FLUSH_DEFAULT/MIN/MAX`,
`TINKY_RESTART_DEFAULT/MIN/MAX`.

---

## 4. Foundation module — `tinky.c`

### Functions

| Function | Contract |
|---|---|
| `BOOL file_exists(path)` | `GetFileAttributesW` succeeds. Directories count. |
| `BOOL make_dir(dir)` | `SHCreateDirectoryExW` creates intermediates; "already exists" is success; otherwise the final `file_exists` decides. |
| `BOOL make_parent(file)` | Copies the path, `PathCchRemoveFileSpec`, then `make_dir`. Used before opening a log outside the install directory. |
| `BOOL module_dir(module, out, cch)` | `GetModuleFileNameW` then `PathCchRemoveFileSpec`. Everything else in both binaries is resolved relative to this. |
| `BOOL path_join(out, cch, dir, name)` | `PathCchCombineEx` with `PATHCCH_ALLOW_LONG_PATHS`; handles `C:\`, UNC and trailing separators. |
| `BOOL append_text(path, text)` | Converts to UTF-8, opens with `FILE_APPEND_DATA`/`OPEN_ALWAYS`, writes, closes. Returns FALSE without throwing when the file cannot be opened. |
| `BOOL json_escape(out, cch, text)` | Escapes one string as JSON string contents (no quotes): quotes, backslashes, common control characters and `\uXXXX` for other controls. |
| `BOOL append_json_record(path, when, type, title, process, pid, text)` | Escapes every text field into one heap block, formats the whole JSON object and appends it with a single `append_text` call. |
| `void json_timestamp(out, cch, when)` | Locale-independent ISO 8601 timestamp for JSON records. |
| `void console_write(stream, text)` | `WriteConsoleW` when attached to a console, otherwise UTF-8 bytes on the redirected handle. This is why `svc.exe status > file` is readable. |
| `void console_vwrite(stream, fmt, args)` | Formats into a stack buffer with `StringCchVPrintfW`, then `console_write`. |
| `void console_out(fmt, ...)` / `console_err(fmt, ...)` | Wrappers over `console_vwrite` for stdout / stderr. |
| `void trace(path, fmt, ...)` | Timestamps a line, appends it to `svc.log` and mirrors it to the debugger. No-op when `path` is empty. |

### Notes

- Everything here is stateless; there is no global in this module.
- `append_text` is the only file-writing primitive both binaries share. The
  keylogger calls it from the timer, never from the hook.

---

## 5. Configuration module — `config.c`

### The parsed shape

```c
typedef struct tinky_config {
    wchar_t path[TINKY_PATH];             /* absolute log file path          */
    DWORD   max_kb;                       /* rotate above this, 0 = never    */
    DWORD   flush_ms;                     /* idle time before a block ends   */
    DWORD   restart_ms;                   /* payload respawn delay           */
    BOOL    hot_update;                   /* restart payload when replaced   */
    BOOL    capture_modifiers;            /* log [SHIFT] when pressed alone  */
    BOOL    json_output;                  /* JSON lines instead of text      */
    wchar_t ignore_processes[TINKY_LIST]; /* comma separated, may be empty   */
    wchar_t ignore_users[TINKY_LIST];
    wchar_t ignore_titles[TINKY_LIST];    /* title substrings to skip        */
    wchar_t only_titles[TINKY_LIST];      /* when set, capture only these    */
} tinky_config;
```

### Functions

| Function | Contract |
|---|---|
| `static BOOL ini_str(ini, section, key, out, cch)` | Reads one value. `GetPrivateProfileStringW` returns 0 for both "absent" and "empty", so a sentinel default (`L"\x01"`) separates them: **FALSE = key absent**, **TRUE = present, possibly empty**. This is what lets `ignore_processes=` clear the list while an omitted key keeps the default. |
| `static DWORD ini_num(ini, section, key, fallback)` | `ini_str` then `wcstoul` with an end pointer. Trailing garbage, empty values and overflow all fall back. |
| `static DWORD clamp_num(v, low, high)` | Range clamp used for every numeric key. |
| `static next_token(list, &token, &length)` | Shared comma-list scanner: trims spaces/tabs in place and yields the next non-empty token, or NULL. |
| `BOOL list_has(list, item)` | Case-insensitive whole-token membership, built on `next_token`. |
| `BOOL list_contains(list, item)` | Case-insensitive substring membership, built on the same scanner — used for window titles. |
| `BOOL title_allowed(cfg, title)` | `only_titles` restricts capture when non-empty; `ignore_titles` always vetoes. Both use `list_contains`. |
| `void config_load(cfg, ini, base)` | Zeroes the struct, installs the defaults, and if the ini exists, overrides from it, clamping every number. A missing ini is not an error. |

### How a load proceeds

```
config_load
   defaults        path = <base>\winkey.log, 1 MiB, 2 s, 3 s, hot on, capture on, text format, no title filters,
                   ignore_processes = "svc.exe,winkey.exe"
   ini exists?     no  -> return defaults
   [logging] path          (empty means "keep the default")
   [logging] max_size_kb   clamped 0 .. 1 MiB
   [logging] flush_ms      clamped 250 .. 60 000
   [logging] format        "json" enables JSON lines; anything else is text
   [service] restart_delay_ms  clamped 500 .. 60 000
   [filter]  ignore_processes  (present-but-empty clears)
   [filter]  ignore_users
   [filter]  ignore_titles     (substrings, deny wins)
   [filter]  only_titles       (substrings, empty allows all)
   [service] hot_update        (0 disables)
   [keys]    capture_modifiers (0 disables)
```

---

## 6. Service — `svc.c`

### State

```c
static wchar_t g_dir[], g_ini[], g_payload[], g_trace[];  /* resolved once     */
static tinky_config g_cfg;
static SERVICE_STATUS_HANDLE g_handle;                     /* SCM status pipe   */
static SERVICE_STATUS        g_status;
static HANDLE g_stop;    /* set by the control handler                  */
static HANDLE g_signal;  /* named, the payload watches it               */
static HANDLE g_job;     /* KILL_ON_JOB_CLOSE owns the payload lifetime */
static HANDLE g_child;   /* the running payload                         */
```

Timings: `TINKY_STOP_TIMEOUT` 10 s, `TINKY_SESSION_POLL` 3 s,
`TINKY_SUPERVISE_TICK` 2 s, `TINKY_EXIT_WAIT` 1.5 s.

### Functions, in call order

| Function | Contract |
|---|---|
| `wmain(argc, argv)` | No arguments -> the SCM started us, call `dispatch()`. Otherwise look `argv[1]` up in `k_commands` and run it, else print `usage()`. |
| `dispatch()` | Builds the `SERVICE_TABLE_ENTRYW` and calls `StartServiceCtrlDispatcherW`. FALSE means this process was **not** started by the SCM. |
| `service_main(argc, argv)` | Registers `control`, reports `START_PENDING`, resolves paths, loads config, creates the two events and the job, enables privileges, reports `RUNNING`, then calls `supervise()`. On an exception it reports `STOPPED` with `ERROR_SERVICE_SPECIFIC_ERROR`. |
| `control(code, ...)` | `STOP`/`SHUTDOWN` -> report `STOP_PENDING`, set `g_signal` and `g_stop`. `INTERROGATE` -> `NO_ERROR`. Anything else -> `ERROR_CALL_NOT_IMPLEMENTED`. |
| `supervise()` | The loop described below. Only returns when a stop was requested. |
| `system_token(session, out)` | Finds `winlogon.exe` in `session`, opens it with `PROCESS_QUERY_LIMITED_INFORMATION`, takes its token with `TOKEN_DUPLICATE|TOKEN_QUERY|TOKEN_ASSIGN_PRIMARY|TOKEN_ADJUST_DEFAULT|TOKEN_ADJUST_SESSIONID`, then `DuplicateTokenEx(..., TokenPrimary)` and `ImpersonateLoggedOnUser`. Returns a Win32 code; the caller owns `*out` and must `RevertToSelf()`. |
| `pid_in_session(exe, session)` | Toolhelp snapshot; first process whose image name matches and whose `ProcessIdToSessionId` equals `session`. 0 when none. |
| `launch(token, session, info)` | Builds `"<payload>" --config "<ini>"`, starts it with `lpDesktop = winsta0\default` and `CREATE_NO_WINDOW|CREATE_SUSPENDED`, verifies with `ProcessIdToSessionId` that it really landed in `session`, assigns it to the job, and resumes it. |
| `report(state, wait_hint)` | Fills `g_status` (type, state, checkpoint, accepted controls) and pushes it with `SetServiceStatus`. |
| `kill_child()` | `TerminateJobObject(g_job)` then closes `g_child`. |
| `file_stamp(path)` | `ftLastWriteTime` as a 64-bit value, 0 when unreadable. Compared to detect a replaced payload; best effort, because a running image cannot be replaced. |
| `enable_privilege(name)` | `OpenProcessToken` + `LookupPrivilegeValueW` + `AdjustTokenPrivileges`. Silent on failure. |
| `open_sc(access)` | `OpenSCManagerW`, reporting a failure. |
| `with_service(access, action)` | Opens the SCM, opens the service, runs `action(handle)`, closes both exactly once. `install` opens its own handles; the other commands use this. |
| `wait_state(service, wanted, timeout)` | Polls `QueryServiceStatus` every 200 ms. |
| `scan_payload(payload, terminate)` | One Toolhelp scan for `winkey.exe` processes whose full image path equals the payload. Terminates every match, or returns the first PID. |
| `kill_orphans(payload)` | `scan_payload(payload, TRUE)`: sweeps stragglers the job object did not catch. |
| `payload_pid()` | `scan_payload(payload, FALSE)`: read-only health check used by `status`. |
| `state_name(state)` / `start_name(start)` | Tables/switch that turn SCM numeric values into display strings. |
| `cmd_install()` | Quotes the current exe path, `CreateServiceW(... SERVICE_AUTO_START ..., L"LocalSystem")`, sets failure actions (restart 5 s, restart 10 s, none) and a description. |
| `action_start` / `action_stop` / `action_delete` / `action_status` | The actual command bodies, each taking an already-open service handle. `action_status` uses `QueryServiceStatusEx` for the PID, `QueryServiceConfigW` for start type and image path, then `payload_pid()` for keylogger health. |
| `cmd_start` / `cmd_stop` / `cmd_delete` / `cmd_status` | One line each: pair the action with the access rights it needs. `status` asks for `SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG`. |
| `module_path()` / `absolute_path(path)` | Resolve the running `svc.exe` and the update source to absolute paths. |
| `is_pe_image(path)` | Reads the DOS header and NT signature; rejects a non-executable update source. |
| `move_with_retry(from, to)` | `MoveFileExW` with a short retry on sharing violations while the console updater is still exiting. |
| `apply_update(image, source, dir, pid)` | Staged-copy body: stop, back up to `.old`, copy the new image, restart; restores `.old` when a step fails. |
| `cmd_update(source)` | `update <new-svc.exe>`: validate, stage a copy in `%TEMP%`, spawn it, then exit so the copy can replace `svc.exe`. |
| `usage()` | Prints the command list **generated from** `k_commands`. |

### `supervise()` — the heart of the service

```
loop
  stop requested?                         -> return
  session = WTSGetActiveConsoleSessionId
  session is 0 or 0xFFFFFFFF?             -> wait 3 s, retry (nobody logged in)
  system_token(session) fails?            -> wait 3 s, retry
  launch(token, session) fails?           -> RevertToSelf, close token, wait restart_ms, retry
  success: RevertToSelf, close token
           g_child = process, stamp = file_stamp(payload)

  inner loop, every 2 s:
    stop event      -> signal the payload, wait 1.5 s, kill_child, return
    payload exited  -> close handle, wait restart_ms, relaunch
    wait failed     -> kill_child, relaunch
    session changed -> signal, wait, kill_child, relaunch
    payload updated -> signal, wait, kill_child, relaunch
```

### Why the launch looks the way it does

1. **`CreateProcessAsUserW` first**, because it is the only API that creates the
   child *in the token's session*. It needs `SeAssignPrimaryTokenPrivilege`,
   which is enabled in `service_main`.
2. **Fallback to `CreateProcessWithTokenW`** on `ERROR_PRIVILEGE_NOT_HELD` /
   `ERROR_ACCESS_DENIED`. That API checks `SeImpersonatePrivilege` on the
   *caller's* token, and while impersonating winlogon the effective token has all
   privileges disabled — so `RevertToSelf()` happens first.
3. **Session verification afterwards**, because `CreateProcessWithTokenW`
   ignores the token's session and would happily create the payload in session 0,
   where it can never see input. A payload in the wrong session is terminated and
   the launch reports failure instead of claiming success.
4. **`CREATE_SUSPENDED`** so the process is assigned to the job before it runs.
5. **`CREATE_NO_WINDOW`** so no console window appears on the user's desktop.

---

## 7. Keylogger — `winkey.c`

### State

```c
static tinky_config g_cfg;
static wchar_t      g_dir[], g_ini[];
static block        g_current;              /* the block being typed into   */
static block        g_queue[QUEUE_SLOTS];   /* finished, not yet written    */
static int          g_head, g_count;        /* ring head and occupancy      */
static context      g_ctx;                  /* cached foreground window     */
static DWORD        g_last_input;           /* tick of the last keystroke   */
static HWND         g_window;               /* message-only window          */
static HHOOK        g_hook;
static HANDLE       g_stop;                 /* the named stop event         */
static FILETIME     g_stamp;                /* mtime of tinky.ini           */
static BOOL         g_verbose;
```

### The two data types that matter

```c
typedef struct {                       typedef struct {
    wchar_t    text[2048];                 HWND    hwnd;      /* cache key  */
    size_t     len;                        DWORD   pid;
    DWORD      pid;                        DWORD   thread;    /* HKL source */
    SYSTEMTIME when;                       BOOL    known;
    wchar_t    title[256];                 BOOL    muted;     /* filtered?  */
    wchar_t    process[128];               wchar_t title[256];
} block;                                   wchar_t process[128];
                                           wchar_t user[128];
                                       } context;
```

A `block` carries **its own copy of the context**, so a block written minutes
later is still attributed to the window it was typed in. That is the whole point
of the queue: the hook may not touch the disk, so blocks wait here with their
context attached.

### Functions

| Function | Contract |
|---|---|
| `int wmain(argc, argv)` | Resolves `tinky.ini`, parses `--config` / `--verbose` / `--self-test`, loads config. `--self-test` runs the pipeline and exits. Otherwise: single-instance mutex, create the message-only window, register the console handler, create the stop event plus its watcher thread, install the hook, arm the two timers, pump messages. On exit: unhook, flush, close. |
| `static int self_test()` | Redirects the log to `<path>.selftest`, feeds eight synthetic `KBDLLHOOKSTRUCT`s through `handle_key`, flushes everything, and checks that the file contains `hello[ENTER][BACKSPACE][TAB]`. Restores the path. |
| `keyboard_hook(code, wparam, lparam)` | `WH_KEYBOARD_LL` callback. On `HC_ACTION` + `WM_KEYDOWN`/`WM_SYSKEYDOWN` calls `handle_key`, then `CallNextHookEx`. |
| `handle_key(info)` | One key down: skip `VK_PROCESSKEY`, apply the filters, look the key up in `k_keys`, otherwise handle F-keys, then Ctrl/Alt combos, then convert to text. |
| `muted()` | Reads `GetForegroundWindow`; if it differs from the cached one, flushes the current block **first** and refreshes the context. Returns the cached "filtered?" flag. |
| `refresh_context(fg)` | The expensive path, once per window switch: title, process name, and (only when a user filter exists) the owning account. Computes `muted`, including `title_allowed`. |
| `process_name(pid, out, cch)` | `OpenProcess` + `QueryFullProcessImageNameW` + basename. |
| `account_name(pid, out, cch)` | `OpenProcessToken(TOKEN_QUERY)` + `GetTokenInformation(TokenUser)` + `LookupAccountSidW`. |
| `find_key(vk)` | Linear scan of `k_keys`. |
| `to_text(info, layout, out, cch)` | Builds the keyboard state from `GetAsyncKeyState`, calls `ToUnicodeEx` with the **foreground thread's** layout, consumes dead keys, NUL-terminates. |
| `key_name(info, out, cch)` | `MapVirtualKeyW(VK_TO_CHAR)` for printable keys, `GetKeyNameTextW` (scan code + extended bit) otherwise. Used for `[CTRL+X]`. |
| `append(text)` | Appends to `g_current`, flushing first when the buffer would overflow; records `g_last_input`. |
| `flush_current()` | If the block has text: drop the oldest queue entry when full, copy the block plus the current context into the ring. **Memory only.** |
| `write_queue()` | Drains the ring through `write_block`. |
| `write_record(when, type, title, process, pid, text)` | Rotates once, then writes either the locale header + text + CRLF or one escaped JSON object, depending on `format`. |
| `write_block(item)` | Calls `write_record` with type `keys`; called from the timer, never the hook. |
| `rotate_if_needed()` | Rotates the log through `.1`, `.2` and `.3` when it exceeds `max_kb`; `.3` is deleted. |
| `handle_clipboard(window)` | `WM_CLIPBOARDUPDATE` handler: opens the clipboard (three attempts), reads `CF_UNICODETEXT`, caps it at 16 384 characters and hands the wide text to `write_clipboard`. |
| `write_clipboard(text)` | Flushes the pending keystroke block, refreshes the context, drops the entry when filtered, then calls `write_record` with type `clipboard`. |
| `flush_interval()` | `max(flush_ms / 2, 250)`; the timer ticks at half the idle threshold so the observed latency is not doubled. |
| `reload()` | If `tinky.ini`'s mtime changed: reload the config, create the new log directory, invalidate the context cache, re-arm the timer. |
| `window_proc(...)` | `WM_TIMER` -> idle check then `write_queue()`; reload timer -> `reload()`; `WM_CLOSE` -> destroy; `WM_DESTROY` -> flush and quit. |
| `stop_watcher(thread arg)` | Waits on `g_stop`, then posts `WM_CLOSE` to the window. |
| `console_control(type)` | Ctrl+C / Ctrl+Break / logoff / shutdown -> post `WM_CLOSE`, so the buffer is flushed. |
| `contains(path, needle)` | Reads a UTF-8 file and searches it; used by the self test. |

### The key table

```c
typedef enum { KEY_MODIFIER, KEY_LABEL } key_kind;

typedef struct { key_kind kind; UINT vk; const wchar_t *name; } key_entry;

static const key_entry k_keys[] = { /* 31 rows: modifiers then named keys */ };
```

`KEY_MODIFIER` rows are only emitted when `capture_modifiers` is on;
`KEY_LABEL` rows are always emitted. Adding a key is one row.

### `handle_key()` decision order

```
VK_PROCESSKEY (IME)                -> ignore
foreground window filtered         -> ignore
key is in k_keys                   -> append its label (modifiers may be off)
VK_F1 .. VK_F24                    -> append "[Fn]"
Ctrl XOR Alt, Win not held         -> append "[CTRL+x]" / "[ALT+x]"
otherwise                          -> ToUnicodeEx with the foreground layout
```

AltGr arrives as Ctrl+Alt and is deliberately excluded from the combo branch, so
a French layout writes `@` rather than `[CTRL+ALT+0]`.

### The hook budget

Windows silently removes a low-level hook whose callback exceeds
`LowLevelHooksTimeout` (a few hundred milliseconds) — no error, just silence.
Two rules follow and are enforced structurally:

1. **No disk I/O in the callback.** `flush_current` only moves memory; the timer
   calls `write_queue`.
2. **No per-keystroke process lookup.** `muted()` costs one
   `GetForegroundWindow`; `OpenProcess` / `LookupAccountSidW` run once per window
   change. `LookupAccountSidW` can block for seconds against an unreachable
   domain controller.

---

## 8. End-to-end flows

### Start

```
SCM ──> svc.exe (no args) ──> dispatch() ──> service_main
          register control handler
          report START_PENDING
          resolve dir/ini/payload/log
          config_load
          create g_stop, g_signal, g_job(KILL_ON_JOB_CLOSE)
          enable SeAssignPrimaryToken / SeIncreaseQuota / SeImpersonate
          report RUNNING
          supervise()
                  WTSGetActiveConsoleSessionId -> 1
                  winlogon.exe in session 1 -> token -> DuplicateTokenEx
                  ImpersonateLoggedOnUser
                  CreateProcessAsUser("winkey.exe --config ...", winsta0\default)
                  verify session == 1, assign to job, resume
                  RevertToSelf
```

### A keystroke

```
user presses 'A'
  -> WH_KEYBOARD_LL -> handle_key
       muted()?          one GetForegroundWindow, cached context
       find_key(VK_A)?   no
       F-key?            no
       ctrl/alt?         no
       ToUnicodeEx(VK_A, scan, state, layout of foreground thread) -> "a"
       append("a")       memory only
  -> ... after flush_ms of idle ...
       WM_TIMER -> flush_current() -> write_queue() -> write_block()
       -> "[11/16/2026 5:20:27 PM] - 'Untitled - Notepad' (notepad.exe, pid 4028)"
          "a"
```

### Stop

```
svc.exe stop -> SCM -> control(SERVICE_CONTROL_STOP)
                    report STOP_PENDING
                    SetEvent(g_signal)     the keylogger's named stop event
                    SetEvent(g_stop)       the supervisor's own event
supervise sees WAIT_OBJECT_0 -> wait up to 1.5 s for the child to exit
keylogger's stop_watcher sees g_signal -> PostMessage(WM_CLOSE)
window_proc WM_DESTROY -> flush_current + write_queue -> PostQuitMessage
supervise -> kill_child (TerminateJobObject) -> return
service_main -> report STOPPED
```

If the child refuses to exit, `TerminateJobObject` ends it. If the *service* is
killed, the job handle closes and the child dies with it.

### Delete

```
svc.exe delete -> stop if running -> DeleteService -> kill_orphans(payload)
```

### Update

```
svc.exe update new.exe
  validate source (PE, not the running svc.exe)
  stage %TEMP%\tinky-update-<pid>.exe; spawn it; print "Update scheduled"; exit

staged copy
  stop the service if running, wait STOPPED
  rename svc.exe -> svc.exe.old, copy new.exe -> svc.exe (retry sharing)
  start the service if it was running, wait RUNNING
  on failure: stop, restore svc.exe.old, start the old image
  on success: delete svc.exe.old
  schedule the staged copy itself for deletion at reboot
```

The update command returns before the swap finishes; `svc.log` records
`update: installed ...` and `status` shows the restarted service.

---

## 9. Ownership and lifetime rules

| Object | Owner | Released by |
|---|---|---|
| `g_child` | service | `kill_child()`, or the "payload exited" branch |
| job object | service | process exit (closes the handle → kills the payload) |
| duplicated token | `system_token` caller | `CloseHandle` right after `launch` |
| impersonation | `launch` | `RevertToSelf()` on both the success and error paths |
| `SC_HANDLE`s | each command | `with_service` / `cmd_install` |
| log file | nobody | opened and closed per block |
| queue entries | keylogger | `write_queue` |

In the C++ tree the same rules are enforced by types: `handle` cannot be copied,
`impersonation`'s destructor reverts.

---

## 10. Failure behaviour

| Situation | What happens |
|---|---|
| Nobody logged in | `WTSGetActiveConsoleSessionId` returns `0xFFFFFFFF`; retry every 3 s |
| `winlogon.exe` not found | logged to `svc.log`, retry |
| Token duplication denied | logged, retry; the service stays up |
| `CreateProcessAsUser` denied | `RevertToSelf`, retry with `CreateProcessWithTokenW` |
| Payload lands in the wrong session | terminated, launch reported as failed |
| Payload crashes | job child dies, supervisor respawns after `restart_delay_ms` |
| Service crashes | job handle closes, payload dies |
| Config unreadable | defaults are used; the keylogger keeps running |
| Log directory missing | `make_dir` creates it before the first write |
| Two keyloggers started | second sees the mutex and exits 0 |
| Hook too slow | *(Windows removes it silently — prevented by the two hook rules)* |
| Secure desktop (UAC, Ctrl+Alt+Del) | not observed; separate desktop by design |

---

## 11. C++ tree — same map, different tools

| C | C++ | Difference |
|---|---|---|
| `tinky.c` | `tinky.cpp` + `tinky.hpp` | `handle` and `scope_exit` own resources; `std::filesystem` for paths; `std::format` for strings |
| `config.c` | `config.cpp` + `config.hpp` | `std::optional` replaces the sentinel; `std::vector<std::wstring>` replaces comma strings |
| `svc.c` | `svc.cpp` | `token` / `impersonation` are classes; `with_service` takes a lambda instead of a function pointer |
| `winkey.c` | `winkey.cpp` | `std::deque<block>` replaces the ring; `std::ranges::find` replaces the manual scan; the hook path is `noexcept` |

Function-by-function correspondence is one to one; the names are identical apart
from C++ methods being members of `supervisor` / `keylogger`.

---

## 12. Suggested reading order

1. `tinky.h` — the vocabulary (names, limits).
2. `config.h` → `config.c` — the data the rest of the program reads.
3. `svc.c`: `wmain` → `dispatch` → `service_main` → `supervise` → `launch` →
   `system_token`. That chain is the whole service.
4. `winkey.c`: `wmain` → `keyboard_hook` → `handle_key` → `append` →
   `flush_current` → `write_block`.
5. `ARCHITECTURE.md` for the session/token reasoning.
6. The C++ tree only if you want the RAII comparison.

---

## 13. Glossary

| Term | Meaning here |
|---|---|
| **SCM** | Service Control Manager, the process that starts/stops `svc.exe` |
| **session 0** | the non-interactive session services run in; no keyboard |
| **winsta0\default** | the window station + desktop the logged-in user sees |
| **token** | the security context of a process; `TokenPrimary` can start a process |
| **impersonation** | temporarily adopting another token on the current thread |
| **job object** | kernel grouping with `KILL_ON_JOB_CLOSE`, used as a lifetime leash |
| **LL hook** | `WH_KEYBOARD_LL`, a system-wide keyboard hook delivered to the installing thread |
| **HKL** | keyboard layout handle; decides which character a physical key produces |
| **dead key** | a key that composes with the next one (`^` + `e` → `ê`) |
| **block** | one log entry: context + keystrokes, written when the window changes or the user pauses |
