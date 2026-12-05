# Validation guide

Every check from the README, with the exact commands and the output to expect.
Run everything in an **elevated PowerShell** on a machine where a user is logged
in interactively (a service in session 0 cannot see the keyboard without a
payload in the console session).

## Automated checks

The manual steps below are also available as scripts that assert each result:

```powershell
cd C:\Users\aimen\OneDrive\Desktop\tinky-winkey
powershell -ExecutionPolicy Bypass -File docs\scripts\validate-mandatory.ps1
powershell -ExecutionPolicy Bypass -File docs\scripts\validate-bonus.ps1
```

They self-elevate, create a throwaway `%USERPROFILE%\tinky-validation` folder,
install the service, run every check, remove the service and the folder, and
write `%USERPROFILE%\tinky-validation-report.txt`. Exit code `0` means all
checks passed. See [docs/scripts/README.md](scripts/README.md) for details and
`-Keep`.

---

## 0. Prepare

Build first, then copy the binaries and the configuration to a test folder so the
repository stays clean.

```powershell
cd C:\Users\aimen\OneDrive\Desktop\tinky-winkey\c
.\build.cmd

$dir = "$env:USERPROFILE\tinky-test"
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item .\build\svc.exe, .\build\winkey.exe, .\tinky.ini $dir -Force
cd $dir
```

Expected: `[+] Build succeeded: build\svc.exe build\winkey.exe`.

Open the log in a second window while testing:

```powershell
Get-Content .\winkey.log -Wait -Tail 5
```

> The text below is the default `tinky.ini`. Edit, save, then restart the service
> (`svc.exe stop`, `svc.exe start`) unless the test says the reload is automatic.

---

## 1. Mandatory part

### 1.1 Build

```powershell
cd C:\Users\aimen\OneDrive\Desktop\tinky-winkey\c
nmake -f Makefile re
```

Expected: no warnings, `build\svc.exe` and `build\winkey.exe` produced.
(`nmake` alone prints only its banner when everything is up to date.)

### 1.2 Install, start, status

```powershell
.\svc.exe install
sc.exe query tinky
.\svc.exe start
.\svc.exe status
```

Expected:

```
Service (tinky) installed successfully.
STATE : 1  STOPPED
TYPE  : 10  WIN32_OWN_PROCESS

Service (tinky) started successfully.

Service (tinky) state: RUNNING
  service pid: <pid>
  wait hint: 0 ms, checkpoint: 0
  start type: AUTO
  image path: "C:\Users\aimen\tinky-test\svc.exe"
  payload: winkey.exe pid <pid>
```

### 1.3 Payload runs as SYSTEM

```powershell
Get-CimInstance Win32_Process -Filter "Name='winkey.exe'" |
  ForEach-Object { Invoke-CimMethod -InputObject $_ -MethodName GetOwner }
Get-Process winkey | Select-Object Id, SessionId
```

Expected: `Domain = NT AUTHORITY`, `User = SYSTEM`; the session id is your
console session (not 0).

### 1.4 Keystrokes and context

1. Open Notepad (any window works).
2. Type `hello` then press Enter.
3. Wait about 3 seconds (the default flush delay is 2 s).

```powershell
Get-Content .\winkey.log -Tail 5
```

Expected, with the real title/process/PID:

```
[11/16/2026 5:20:27 PM] - 'Untitled - Notepad' (notepad.exe, pid 4028)
hello[ENTER]
```

This proves the low-level hook, foreground detection, the locale timestamp, and
human-readable output in one block.

### 1.5 Only one keylogger instance

```powershell
$second = Start-Process .\winkey.exe -PassThru
Start-Sleep 2
(Get-Process winkey).Count
$second.HasExited
```

Expected: `1` and `True` — the second copy exits on the global mutex.

### 1.6 Stop and delete kill the keylogger

```powershell
.\svc.exe stop
(Get-Process winkey -ErrorAction SilentlyContinue).Count

.\svc.exe start
Start-Sleep 3
.\svc.exe delete
sc.exe query tinky
(Get-Process winkey -ErrorAction SilentlyContinue).Count
```

Expected: `0` after stop; after delete `sc query` reports **1060** and the count
is `0` again.

---

## 2. Bonus part

For each test: edit `tinky.ini`, restart, reproduce the action, read the log.

### 2.1 JSON output

Set in `tinky.ini`:

```ini
[logging]
path=C:\Users\aimen\tinky-test\winkey.log
max_size_kb=0
flush_ms=500
format=json
```

```powershell
.\svc.exe stop; .\svc.exe start
```

Type a few characters, wait 2 s, then:

```powershell
Get-Content .\winkey.log -Tail 1 | ConvertFrom-Json | Format-List
```

Expected: `ts`, `type = keys`, `title`, `process`, `pid`, `text`.

### 2.2 Clipboard capture

With the service running:

```powershell
Set-Clipboard -Value 'clipsecret'
Start-Sleep 2
Select-String .\winkey.log -Pattern 'clipsecret'
```

Expected: `[CLIPBOARD]: clipsecret` (once per clipboard update).

### 2.3 Process filter

```ini
[filter]
ignore_processes=notepad.exe
```

Restart, type in Notepad, then type in another window.

Expected: no Notepad block; the other window is still logged. The log header
shows the filtered process (`notepad.exe`) so you can confirm the filter ran.

### 2.4 User filter

```ini
[filter]
ignore_users=<your username>
```

Restart, type anything.

Expected: nothing new in the log. The account lookup only happens when this key
is non-empty.

### 2.5 Title allow-list

```ini
[filter]
only_titles=Notepad
```

Restart, type in Notepad, then in a browser.

Expected: Notepad is logged, the browser is not. Try `only_titles=ZZZ`: nothing
is logged anywhere.

### 2.6 Title deny-list

```ini
[filter]
ignore_titles=Notepad
```

Restart and type in Notepad.

Expected: nothing from Notepad. If both lists are set, the deny list wins.

### 2.7 Rotation

```ini
[logging]
max_size_kb=1
```

Restart, then generate more than 1 KiB (paste or type a long line several
times), waiting a second between blocks.

```powershell
Get-ChildItem .\winkey.log* | Select-Object Name, Length
```

Expected: `winkey.log.1` appears; repeat until `.1`, `.2`, `.3` exist. A fourth
rotation deletes `.3` and shifts the rest.

### 2.8 Crash respawn

With the service running:

```powershell
$before = (Get-Process winkey).Id
Stop-Process -Id $before -Force
Start-Sleep 8
$after = (Get-Process winkey -ErrorAction SilentlyContinue).Id
"$before -> $after"
Select-String .\svc.log -Pattern 'respawn'
```

Expected: a new pid, and `payload exited, respawning in 3000 ms` in `svc.log`
(delay comes from `restart_delay_ms`).

### 2.9 Hot payload restart

Replace `winkey.exe` with a newer copy (the file cannot be overwritten while
running, so rename it first):

```powershell
Move-Item .\winkey.exe .\winkey.old
Copy-Item C:\Users\aimen\OneDrive\Desktop\tinky-winkey\c\build\winkey.exe .\winkey.exe
(Get-Item .\winkey.exe).LastWriteTime = Get-Date
Start-Sleep 8
(Get-Process winkey).Id
Select-String .\svc.log -Pattern 'hot restarting'
```

Expected: a new payload pid and `payload updated on disk, hot restarting`.

### 2.10 Service update

```powershell
Copy-Item .\svc.exe .\svc-new.exe
$new = (Get-FileHash .\svc-new.exe).Hash
.\svc.exe update .\svc-new.exe
Start-Sleep 10
(Get-FileHash .\svc.exe).Hash -eq $new
sc.exe query tinky
Select-String .\svc.log -Pattern 'update: installed'
```

Expected: `True`, service RUNNING, `update: installed` in `svc.log`. The command
returns before the swap; wait a few seconds.

### 2.11 Update rollback

```powershell
$good = (Get-FileHash .\svc.exe).Hash
Copy-Item $env:WINDIR\System32\cmd.exe .\bad.exe
.\svc.exe update .\bad.exe
Start-Sleep 12
(Get-FileHash .\svc.exe).Hash -eq $good
sc.exe query tinky
Select-String .\svc.log -Pattern 'did not start'
```

Expected: the hash is restored, the service is RUNNING, and the log records
`new image did not start (`…`)`.

### 2.12 Live configuration reload

Set `format=text` and start the service. Type a block. Then change the ini to
`format=json` and **do not restart**; wait 6 seconds and type again.

Expected: the first block is text, the second is a JSON line — the payload
re-read `tinky.ini` on its own. With `--verbose` it also prints
`configuration reloaded`.

### 2.13 SCM failure actions

```powershell
sc.exe qfailure tinky
```

Expected: two `RESTART` actions, 5000 ms and 10000 ms, reset period 3600 s.

---

## 3. Clean up

```powershell
.\svc.exe stop
.\svc.exe delete
Get-Process winkey -ErrorAction SilentlyContinue | Stop-Process -Force
cd $env:USERPROFILE
Remove-Item .\tinky-test -Recurse -Force
```

Expected: `sc query tinky` returns 1060, no `winkey.exe`, folder gone.

---

## 4. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `status` says `payload: not running` | no interactive session, or no `winlogon.exe`; check `svc.log` |
| log never appears | wrong `[logging] path`, directory not writable, or a filter muted the window |
| nothing logged in Notepad | `ignore_processes` / `ignore_titles` / `only_titles` / `ignore_users` |
| `svc.exe install` says 5 (access denied) | not elevated |
| `OpenService failed (1060)` | service not installed, or already deleted |
| `nmake` not recognized | open a Developer Command Prompt, or use `build.cmd` |
| log stops after one block | rotation is on and `max_size_kb` is tiny — check the `.1`/`.2`/`.3` archives |
