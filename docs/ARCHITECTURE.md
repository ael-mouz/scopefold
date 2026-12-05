# Architecture

How the two binaries cooperate, and why each step is necessary.

## 1. The problem in one paragraph

A Windows service runs as `LocalSystem` in **session 0**. Session 0 has a
window station but no input desktop: there is no keyboard there. A low-level
keyboard hook (`WH_KEYBOARD_LL`) only observes input delivered to the session
in which it was installed. Therefore a service that installs the hook itself
captures nothing. The keylogger has to run **inside the interactive session**,
on its default desktop, while it is started and supervised by the service.

The subject hints at the solution with the yellow `winlogon.exe` note: take a
token from a process that already lives in the interactive session.

## 2. Trust and session layout

```
  session 0                       the interactive session (the user's desktop)
  ---------------------------     ---------------------------------
  services.exe                    explorer.exe   (medium IL)
        |                              |
        v                              v
  svc.exe  (LocalSystem)          winlogon.exe   (SYSTEM, owns the desktop)
        |                              |
        |  1. OpenProcess + OpenProcessToken (PROCESS_QUERY_LIMITED_INFORMATION)
        |  2. DuplicateTokenEx(..., TokenPrimary)
        |  3. ImpersonateLoggedOnUser     <-- "impersonate a SYSTEM token"
        |  4. CreateProcessAsUser(token, lpDesktop = winsta0\default)
        v                              v
        +-------------------------> winkey.exe (SYSTEM, interactive session)
                                       |
                                       +-- WH_KEYBOARD_LL hook
                                       +-- winkey.log
```

The job object lives in `svc.exe`. `winkey.exe` is assigned to it, and the job
is created with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, so the keylogger dies
when the job handle is closed for **any** reason: a clean stop, a crash of the
service, or a forced kill of `services.exe`.

## 3. Service startup sequence

`service_main` registers the control handler, reports `START_PENDING`, prepares
the runtime, reports `RUNNING`, and then calls `supervise`.

Runtime preparation, in order:

1. Resolves `svc.exe`'s directory; everything else (`tinky.ini`,
   `winkey.exe`, `svc.log`) is resolved relative to it.
2. Loads `tinky.ini`.
3. Creates the unnamed stop event, the named `Global\TinkyStopRequest` event
   (the polite "flush and exit" signal for the keylogger) and the job object.
4. Enables `SeAssignPrimaryTokenPrivilege`, `SeIncreaseQuotaPrivilege` and
   `SeImpersonatePrivilege`. The first two are needed by
   `CreateProcessAsUserW`; the third is needed by the
   `CreateProcessWithTokenW` fallback. Enabling them explicitly is more
   reliable than assuming they are already on.

`supervise` is a loop with three responsibilities: obtain a session, launch the
payload, keep it alive.

```
loop:
  wait for stop event (0 ms)            -> exit
  session = WTSGetActiveConsoleSessionId()
  if session == 0xFFFFFFFF              -> wait 3 s, retry (nobody logged in)
  token = open_system_token_for_session(session)
  if token fails                        -> wait 3 s, retry
  reset the stop event
  launch_keylogger(token)               -> CreateProcessAsUser, then
                                           AssignProcessToJobObject, ResumeThread
  RevertToSelf()
  wait on {stop event, child process} with a 2 s timeout
     stop event  -> signal the child, wait 1.5 s, TerminateJobObject, exit
     child died  -> close the handle, wait restart_delay_ms, relaunch
     timeout     -> if winkey.exe changed on disk, restart it (hot update)
```

## 4. Token duplication, step by step

```c
/* find a process that already lives in the target session */
pid = find_process_in_session(L"winlogon.exe", session_id);
process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
OpenProcessToken(process, TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY |
                          TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID, &token);
DuplicateTokenEx(token, MAXIMUM_ALLOWED, NULL,
                 SecurityImpersonation, TokenPrimary, &out);
ImpersonateLoggedOnUser(out);
```

Notes that matter:

- `DuplicateTokenEx` is required because a token obtained with
  `OpenProcessToken` is an **impersonation** token; `CreateProcessAsUser`
  needs a **primary** token. `TokenPrimary` is the whole point of the call.
- `ImpersonateLoggedOnUser` satisfies the subject's "impersonate a SYSTEM
  token" step. The impersonation is always paired with `RevertToSelf` on both
  the success and the failure path.
- The duplicated token carries `TokenSessionId` from `winlogon.exe`, which is
  why the child lands in the interactive session without an explicit
  `SetTokenInformation(TokenSessionId)` call.
- `CreateProcessAsUserW` can fail with `ERROR_PRIVILEGE_NOT_HELD` when
  `SeAssignPrimaryTokenPrivilege` is unavailable. The code then drops the
  impersonation with `RevertToSelf()` and retries with
  `CreateProcessWithTokenW`, which needs `SeImpersonatePrivilege` **on the
  caller's own process token**. Both privileges are enabled explicitly in
  `service_main`; dropping the impersonation first is essential, because
  while impersonating winlogon the effective token has every privilege
  disabled.

## 5. The job object

```c
job = CreateJobObjectW(NULL, NULL);
limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, ...);
...
AssignProcessToJobObject(job, child.hProcess);
```

This single object answers three requirements at once:

- "Only one instance of the keylogger can run": the payload is also guarded by
  the `Global\TinkyWinkeySingleton` mutex, so a second copy exits immediately.
- "On removal of the service, the keylogger must be killed": closing the job
  handle kills the process tree, even if the service was terminated with
  `TerminateProcess`. `svc.exe delete` additionally sweeps any stray
  `winkey.exe` whose image path matches the install directory.
- It bounds the damage of a keylogger that tries to outlive its supervisor.

## 6. The keylogger

### 6.1 Hook and message loop

```c
hook = SetWindowsHookExW(WH_KEYBOARD_LL, proc, hInstance, 0);
...
while (GetMessageW(&message, NULL, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
}
```

A low-level hook is delivered by the system to the thread that installed it, as
a message. Without a pump the callback never runs — this is the most common
reason a "working" keylogger logs nothing. The hook is installed after a
message-only window (`HWND_MESSAGE`) exists, which also gives the flush and
reload timers a home.

### 6.2 Foreground context

The expensive part of "who is the user typing to" is not `GetForegroundWindow`,
it is everything that follows: `GetWindowTextW` (which sends `WM_GETTEXT` to
another process and can therefore block), `OpenProcess`,
`QueryFullProcessImageNameW`, `OpenProcessToken` and `LookupAccountSidW` (which
can block for seconds against an unreachable domain controller). Doing that per
keystroke is how a low-level hook gets silently uninstalled.

So the context is cached and keyed on the foreground `HWND`. Each keydown costs
one `GetForegroundWindow` call; only when the window actually changes does the
hook pay for the full lookup:

```c
if (foreground != g_ctx.hwnd || !g_ctx.known) {
    flush_current();                 /* queue the pending block first */
    refresh_context(foreground);     /* expensive, once per window       */
}
```

The block is queued **before** the new context is stored, and each block carries
its own copy of the context, so the text typed in Notepad is never attributed to
the browser window that was focused afterwards. A block therefore covers one
window for as long as it stays focused, even if that window renames itself
(browser tab switch, editor save): the title in the header is the one captured
when the window gained focus.

`refresh_context` is also where the filters are applied: if the image name is in
`ignore_processes`, the account in `ignore_users`, or the sanitized title fails
`title_allowed`, the key is dropped until the window changes again. Title
entries are case-insensitive substrings: `only_titles` restricts capture to a
set of windows, `ignore_titles` vetoes matching ones, and the deny list wins.
The account lookup only happens when `ignore_users` is actually configured.

### 6.3 Conversion

```c
layout = GetKeyboardLayout(foreground_thread);
ToUnicodeEx(vkCode, scanCode, keyboard_state, buffer, ..., layout);
```

- The layout of the **foreground thread** is used, not the keylogger's own.
  Hooking into the interactive session as SYSTEM means the process may have a different
  layout from the user's window.
- `keyboard_state` is built from `GetAsyncKeyState` for Shift/Ctrl/Alt/Win and
  `GetKeyState` for the CapsLock/NumLock toggles. `ToUnicodeEx` needs the
  physical shift state, not the window's notion of it.
- A negative return value means a dead key (`^` on a French layout). The code
  consumes it with a second call so it does not silently combine with the next
  character.
- `Ctrl`/`Alt` combinations produce `[CTRL+S]` instead of the control character
  `0x13`. AltGr arrives as Ctrl+Alt and is deliberately excluded from that
  branch, so AZERTY `@` stays `@`.

### 6.4 Buffering and flushing

The hook runs under a hard deadline. Windows silently uninstalls a low-level
hook whose callback exceeds `LowLevelHooksTimeout` (a few hundred milliseconds),
with no error and no notification: the service keeps running and nothing is
logged. Two rules follow, and both are enforced in the code:

- **No disk I/O inside the callback.** Completed blocks are moved into a small
  in-memory ring (`QUEUE_SLOTS` entries) and written by the flush timer, which
  runs on the same thread but outside the callback. Only if the ring is full
  does a write happen inline, which means the timer has stopped keeping up.
- **Context is refreshed once per window, not per keystroke.** The callback
  calls `GetForegroundWindow` and compares it with the cached `HWND`. Only on a
  change does it pay for `GetWindowTextW`, `OpenProcess`,
  `QueryFullProcessImageNameW`, `OpenProcessToken` and `LookupAccountSidW`.
  That last one can block for seconds when a domain controller is unreachable,
  which is exactly how a keylogger loses its hook.

A block is queued when:

- the foreground window changes (queued *before* the new context is stored, so
  each block belongs to exactly one window),
- the keyboard has been idle for `flush_ms` (checked by a timer that ticks at
  half that interval, so the observed latency is not doubled),
- the buffer is nearly full,
- the process is asked to stop (named event → `WM_CLOSE` → `WM_DESTROY`),
- the console receives Ctrl+Break, logoff or shutdown.

Each block stores its own timestamp and context, so a block written late is
still attributed to the window it was typed in.

### 6.5 Clipboard capture

`winkey.exe` registers its message-only window with
`AddClipboardFormatListener`, so the system posts `WM_CLIPBOARDUPDATE` when the
clipboard changes. This path runs on the message-loop thread, never in the hook,
so it may write to disk directly. It reuses the same timestamp and foreground
context header, prefixed with `[CLIPBOARD]: `.

Two rules keep the two streams consistent:

- The pending keystroke block is flushed *before* the context is refreshed, so
  clipboard activity cannot re-attribute text typed in another window.
- Entries for a filtered process or user are dropped, exactly like keystrokes.

A snapshot is capped at 16 384 characters before conversion, so one large copy
cannot exhaust memory or push the log far past its size budget.

### 6.6 Text and JSON output

The default format stays locale-aware and human-readable, as the subject asks:
`GetDateFormatEx` / `GetTimeFormatEx` produce the user's date and time, and the
foreground thread's keyboard layout decides each character. Setting
`format=json` adds an alternative line-oriented format:

```json
{"ts":"2026-11-26T13:08:05","type":"keys","title":"Untitled - Notepad","process":"notepad.exe","pid":1234,"text":"hello[ENTER]"}
```

The timestamp is ISO 8601 instead of locale-formatted, because JSON consumers
need a stable format. Every string value is escaped for quotes, backslashes and
control characters; the C writer assembles one record in a heap block and writes
it with a single append, so a maximum-size clipboard snapshot never needs a giant
stack buffer. Clipboard records use `"type":"clipboard"` and pass through the
same filters as keystrokes.

### 6.7 Shutdown

`svc.exe` signals `Global\TinkyStopRequest` and waits 1.5 s before resorting to
`TerminateJobObject`. `winkey.exe` watches that event on a small thread and
posts `WM_CLOSE` to its own window, which flushes the buffer through the normal
path. This is why stopping the service does not lose the last few keystrokes.

## 7. Hot update

The bonus part suggests updating the service during its runtime. Two paths exist.

### 7.1 Payload hot-swap (best effort)

Replacing the keylogger normally needs no service restart. The supervisor
remembers `winkey.exe`'s `ftLastWriteTime` and relaunches when it changes:

1. The supervisor remembers `winkey.exe`'s `ftLastWriteTime`.
2. Every 2 s it compares the current stamp with the remembered one.
3. If it changed: signal the old keylogger to flush and exit, wait for it,
   terminate the job child, and relaunch from the new image.

`winkey.exe` reloads `tinky.ini` on its own every 5 s (comparing the write
time), so configuration changes never need a restart.

Windows locks a running executable, so replacing `winkey.exe` in place only
works while the payload is not running. The reliable update path is the service
replacement below; payload respawn after a crash is covered in §6.

### 7.2 Service binary update

A running executable cannot be renamed or replaced, so `svc.exe update
<new-svc.exe>` copies itself to `%TEMP%` and exits. The staged copy:

1. stops the service and waits for `STOPPED`;
2. renames `svc.exe` to `svc.exe.old`, then copies the new PE over `svc.exe`;
3. restarts the service if it was running;
4. on failure, restores `svc.exe.old` and starts the old image again.

The swap retries `ERROR_SHARING_VIOLATION` for a few seconds because the console
process may still be releasing the image. Non-PE sources and the running image
itself are rejected before the service is touched, and the update preserves the
running/stopped state.

## 8. Failure modes

| Situation | Behaviour |
|---|---|
| No user logged in | `WTSGetActiveConsoleSessionId` returns `0xFFFFFFFF`; retry every 3 s |
| `winlogon.exe` not found | logged to `svc.log`, retry |
| Token duplication denied | logged, retry; the service stays running |
| `CreateProcessAsUser` fails with `ERROR_PRIVILEGE_NOT_HELD` | falls back to `CreateProcessWithTokenW` |
| Keylogger crashes | job child dies, supervisor respawns after `restart_delay_ms` |
| Service crashes | job handle closes, keylogger dies with it |
| Log directory unwritable | block is dropped, nothing crashes |
| Two keyloggers started | second one sees the mutex and exits with code 0 |
| Fast user switch / logoff then logon | supervisor notices the console session changed and restarts the payload |
| Payload is a console image | launched with `CREATE_NO_WINDOW`, so no window appears on the user's desktop |
| `update` source is not a PE | rejected before the service is stopped |
| New service image fails to start | `svc.exe.old` is restored and the old service is started |
| Secure desktop (UAC prompt, Ctrl+Alt+Del) | not observed; separate desktop, by design |

## 9. What is intentionally absent

Hiding the service from `sc query` / `tasklist`, password-mask capture,
screen/microphone logging and a remote shell are **not** implemented. The
subject lists them as bonus ideas; they convert a Windows API exercise into a
credential-stealing implant with a command channel. The mandatory part and the
engineering bonuses above are complete without them.
