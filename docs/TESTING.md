# Quick test sheet

Copy-paste, elevated PowerShell, one check per block. Build once, test in a
throwaway folder, delete everything at the end.

## Setup

```powershell
cd C:\Users\aimen\OneDrive\Desktop\tinky-winkey\c
.\build.cmd

$dir = "$env:USERPROFILE\tinky-test"
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item .\build\svc.exe,.\build\winkey.exe,.\tinky.ini $dir -Force
cd $dir
```

## Mandatory

```powershell
# 1. install / start / status
.\svc.exe install
sc.exe query tinky          # STOPPED, TYPE 10 WIN32_OWN_PROCESS
.\svc.exe start
.\svc.exe status            # RUNNING, service pid, payload pid

# 2. payload is SYSTEM, in your session
Get-CimInstance Win32_Process -Filter "Name='winkey.exe'" |
  ForEach-Object { Invoke-CimMethod -InputObject $_ -MethodName GetOwner }   # NT AUTHORITY\SYSTEM

# 3. type "hello" + Enter in Notepad, wait 3 s
Get-Content .\winkey.log -Tail 3
# [..] - 'Untitled - Notepad' (notepad.exe, pid N)
# hello[ENTER]

# 4. single instance
$second = Start-Process .\winkey.exe -PassThru; Start-Sleep 2
(Get-Process winkey).Count      # 1
$second.HasExited               # True

# 5. stop kills payload
.\svc.exe stop
(Get-Process winkey -ErrorAction SilentlyContinue).Count   # 0

# 6. start again, then delete kills payload and unregisters
.\svc.exe start; Start-Sleep 3
.\svc.exe delete
sc.exe query tinky              # 1060
(Get-Process winkey -ErrorAction SilentlyContinue).Count   # 0
```

## Bonus

Each block: change the ini, restart the service, do the action, read the log.

```powershell
# JSON: one object per line
(Get-Content .\tinky.ini) -replace 'format=text','format=json' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type "jsonline" + Enter in Notepad, wait 2 s
Get-Content .\winkey.log -Tail 1 | ConvertFrom-Json    # ts, type=keys, title, process, pid, text

# clipboard
Set-Clipboard -Value 'clipsecret'; Start-Sleep 2
Select-String .\winkey.log -Pattern 'clipsecret'       # [CLIPBOARD]: clipsecret

# process filter
(Get-Content .\tinky.ini) -replace 'ignore_processes=.*','ignore_processes=notepad.exe' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type in Notepad -> nothing; type in another window -> logged

# user filter
(Get-Content .\tinky.ini) -replace 'ignore_users=.*','ignore_users=aimen' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type anywhere -> nothing

# title allow-list
(Get-Content .\tinky.ini) -replace 'only_titles=.*','only_titles=Notepad' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# Notepad logged, other windows not; only_titles=ZZZ logs nothing

# title deny-list
(Get-Content .\tinky.ini) -replace 'only_titles=.*','only_titles=' | Set-Content .\tinky.ini
(Get-Content .\tinky.ini) -replace 'ignore_titles=.*','ignore_titles=Notepad' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type in Notepad -> nothing

# rotation
(Get-Content .\tinky.ini) -replace 'max_size_kb=.*','max_size_kb=1' | Set-Content .\tinky.ini
(Get-Content .\tinky.ini) -replace 'ignore_titles=.*','ignore_titles=' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type 10+ long lines in Notepad, wait after each
Get-ChildItem .\winkey.log*                            # .1, .2, .3

# crash respawn
$before = (Get-Process winkey).Id; Stop-Process -Id $before -Force
Start-Sleep 8
(Get-Process winkey).Id                                # new pid
Select-String .\svc.log -Pattern 'respawn'

# hot payload restart
Move-Item .\winkey.exe .\winkey.old
Copy-Item C:\Users\aimen\OneDrive\Desktop\tinky-winkey\c\build\winkey.exe .\winkey.exe
(Get-Item .\winkey.exe).LastWriteTime = Get-Date
Start-Sleep 8
(Get-Process winkey).Id                                # new pid
Select-String .\svc.log -Pattern 'hot restarting'

# service update
Copy-Item .\svc.exe .\svc-new.exe
$new = (Get-FileHash .\svc-new.exe).Hash
.\svc.exe update .\svc-new.exe
Start-Sleep 10
(Get-FileHash .\svc.exe).Hash -eq $new                 # True
sc.exe query tinky                                      # RUNNING
Select-String .\svc.log -Pattern 'update: installed'

# update rollback
$good = (Get-FileHash .\svc.exe).Hash
Copy-Item $env:WINDIR\System32\cmd.exe .\bad.exe
.\svc.exe update .\bad.exe
Start-Sleep 12
(Get-FileHash .\svc.exe).Hash -eq $good                # True
Select-String .\svc.log -Pattern 'did not start'

# live reload (no restart)
(Get-Content .\tinky.ini) -replace 'format=json','format=text' | Set-Content .\tinky.ini
.\svc.exe stop; .\svc.exe start
# type "before" in Notepad, wait 2 s
(Get-Content .\tinky.ini) -replace 'format=text','format=json' | Set-Content .\tinky.ini
Start-Sleep 6
# type "after" in Notepad, wait 2 s
Select-String .\winkey.log -Pattern 'after'            # JSON line

# failure actions
sc.exe qfailure tinky                                   # RESTART 5000 / 10000 ms
```

## Clean up

```powershell
.\svc.exe stop
.\svc.exe delete
Get-Process winkey -ErrorAction SilentlyContinue | Stop-Process -Force
cd $env:USERPROFILE; Remove-Item .\tinky-test -Recurse -Force
```

Expected end state: `sc query tinky` returns `1060`, no `winkey.exe`, folder gone.
