# Validation scripts

Two PowerShell scripts that reproduce the README's verification table. They
install the service, drive the binaries, print `PASS`/`FAIL` per check, and clean
up after themselves.

| Script | Covers | Runtime |
|---|---|---|
| `validate-mandatory.ps1` | build artifacts, install/start/status, SYSTEM payload, keystroke capture, single instance, stop/delete | ~50 s |
| `validate-bonus.ps1` | JSON, clipboard, filters, rotation, respawn, hot payload, update, rollback, live reload, failure actions | ~3 min |

## Run

```powershell
cd C:\Users\aimen\OneDrive\Desktop\tinky-winkey
powershell -ExecutionPolicy Bypass -File docs\scripts\validate-mandatory.ps1
powershell -ExecutionPolicy Bypass -File docs\scripts\validate-bonus.ps1
```

The scripts relaunch themselves elevated, so expect a UAC prompt. Run them from
an interactive session with a logged-in user: a service alone cannot see the
keyboard.

They need `c\build\svc.exe`; build first with `c\build.cmd` if it is missing.

## What they do to the machine

- Create `%USERPROFILE%\tinky-validation`, copy `svc.exe`, `winkey.exe` there.
- Install the `tinky` service pointed at that folder, then remove it.
- Show a small `Tinky Test Window` (WinForms, owned by the script) and type into it with `SendInput` — the real `WH_KEYBOARD_LL` path, with a foreground process the script controls.
- Write a report to `%USERPROFILE%\tinky-validation-report.txt`.

The folder is deleted at the end. Pass `-Keep` to keep it, including `winkey.log`
and `svc.log`, for inspection:

```powershell
powershell -ExecutionPolicy Bypass -File docs\scripts\validate-bonus.ps1 -Keep
```

## Output

```
[PASS] install registers service tinky
[PASS] start launches the payload
[PASS] payload runs as SYSTEM :: NT AUTHORITY\SYSTEM
...
[+] ALL PASS (18 checks). Report: C:\Users\aimen\tinky-validation-report.txt
```

Exit code `0` means every check passed, `1` means at least one failed (details in
the report and in the console).

## Notes

- The keystroke checks use an injected keyboard (`SendInput`), not a physical
  one; the hook path is identical.
- If another `tinky` service or a stray `winkey.exe` exists, the script removes
  it first.
- `common.ps1` holds the shared helpers and is dot-sourced by both scripts.
