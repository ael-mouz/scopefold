# C++ implementation

The same service and keylogger as [`../c`](../c), in C++20 with the same
toolchain (CL, NMAKE, `/Wall /WX`) and the same behaviour. See the
[root README](../README.md) for the measured comparison.

## Layout

```
src/tinky.hpp    foundation interface
                   handle / scope_exit      ownership, no manual CloseHandle
                   win32_error              exception type for startup paths
                   text::                   UTF-8, locale date/time, JSON values
                   paths::                  std::filesystem helpers
                   log_file / trace         append, rotation, svc.log
                   console::                output that survives redirection
src/tinky.cpp    foundation implementation
src/config.hpp   config type, filter predicates and loader
src/config.cpp   ini parsing, validation, clamping
src/svc.cpp      service: commands, tokens, supervision, self-update, rich status
src/winkey.cpp   keylogger: hook, context cache, conversion, clipboard, log queue
tests/config_test.cpp   configuration, filtering and log rotation tests
```

Only the `handle` and `scope_exit` templates live in the header, because a
template cannot be defined in a `.cpp`. Everything else is declared in the
header and defined in the matching source file.

The token types (`token`, `impersonation`, `system_token_for_session`,
`enable_privilege`) are in `svc.cpp`, not in the shared header: the keylogger and
the tests never touch them.

## Build and test

```bat
build.cmd
build.cmd test
winkey.exe --config tinky.ini --self-test
```

`--self-test` drives the real capture pipeline with synthetic keystrokes, so it
works without a keyboard or an interactive desktop. It writes to
`<log>.selftest` and removes it.

## Design notes specific to this tree

- **The hook callback never touches the disk.** Completed blocks go into a
  `std::deque`; the timer writes them. The foreground context is cached on the
  `HWND`, so `OpenProcess` / `LookupAccountSidW` run once per window, not per
  keystroke.
- **Clipboard and keyboard share one context path.** `WM_CLIPBOARDUPDATE` runs
  on the message loop, flushes the pending keystroke block before refreshing the
  foreground context, and drops entries from filtered processes/users. One
  snapshot is capped at 16 384 characters.
- **`update` stages a temporary copy of `svc.exe`.** The console process exits,
  the copy stops the service, swaps the image with a short sharing-retry,
  restarts it, and restores `svc.exe.old` if the new image does not start.
- **Title filters share that context.** `only_titles` restricts capture to
  matching windows; `ignore_titles` vetoes them. Both are case-insensitive
  substring matches on the sanitized foreground title, and a deny wins.
- **`format=json` writes one escaped object per line.** `text::json_escape`
  quotes-safe every text field; timestamps use ISO 8601 rather than the user's
  locale, so the file stays valid JSON regardless of regional settings.
- **`on_key_down` is `noexcept`** and wraps the real work in `swallow()`: an
  exception escaping a `WH_KEYBOARD_LL` callback would terminate the process.
- **Errors are split by context.** Startup paths throw `win32_error`, caught in
  `service_main` / `wmain`; hook and window-procedure paths never throw.
- **`impersonation` is a scope guard.** `revert()` reverts and disarms, which is
  what makes the `CreateProcessWithTokenW` fallback safe: that API checks
  `SeImpersonatePrivilege` on the caller's token, so the impersonation has to be
  dropped first and must not be reverted twice afterwards.
- **The child's session is verified** with `ProcessIdToSessionId`, because
  `CreateProcessWithTokenW` ignores the token's session id. A payload in
  session 0 would never see input, so that is a launch failure.
- **One key table**, looked up with `std::ranges::find`, replaces the switch
  statements that classified keys.
- **`svc.exe status` is more than a state string:** it reads
  `QueryServiceStatusEx` for the service PID, `QueryServiceConfigW` for the
  start type and image path, and scans for the payload's PID.
