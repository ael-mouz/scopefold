# Bonus-part validation for Tinky Winky.
#
#   powershell -ExecutionPolicy Bypass -File docs\scripts\validate-bonus.ps1
#
# Exercises JSON, clipboard, filters, rotation, respawn, hot payload, update,
# rollback, live reload and failure actions, then removes everything.
# Relaunches itself elevated (UAC prompt). Use -Keep to keep the lab folder.

param([switch]$Keep)

$ErrorActionPreference = 'Continue'
. (Join-Path $PSScriptRoot 'common.ps1')

Assert-Elevated -Keep:$Keep
Assert-Build

function Restart-For {
    param([string]$Name)
    $ok = Restart-TinkyService
    Check $ok ($Name + ': service restarts')
    if (-not (Start-TestWindow)) {
        throw 'cannot activate the test window; is an interactive desktop available?'
    }
}

try {
    Initialize-Lab
    Write-TinkyIni
    & $script:SvcPath install | Out-Null
    Check (Start-TinkyService) 'service starts with the default config'
    if (-not (Start-TestWindow)) {
        throw 'cannot activate the test window; is an interactive desktop available?'
    }

    # ---- T1 JSON ----------------------------------------------------------
    Write-TinkyIni -Format json
    Restart-For 'T1'
    Clear-TinkyLog
    Type-Text "jsonline`n"
    Start-Sleep -Milliseconds 2500
    $line = ((Get-TinkyLog) -split "`r?`n" | Where-Object { $_ -match 'jsonline' } | Select-Object -Last 1)
    $parsed = $null
    try { $parsed = $line | ConvertFrom-Json } catch { }
    Check ($parsed -ne $null -and $parsed.type -eq 'keys' -and $parsed.text -match 'jsonline') 'T1 JSON record parses' $line

    # ---- T2 clipboard -----------------------------------------------------
    Write-TinkyIni
    Restart-For 'T2'
    Clear-TinkyLog
    $clipOk = Set-TinkyClipboard 'clipsecret'
    Start-Sleep -Milliseconds 2000
    $clipDetail = if ($clipOk) { '' } else { 'Set-Clipboard failed after retries' }
    Check ($clipOk -and ((Get-TinkyLog) -match 'clipsecret')) 'T2 clipboard captured' $clipDetail

    # ---- T3 process filter ------------------------------------------------
    Write-TinkyIni -IgnoreProc 'powershell.exe'
    Restart-For 'T3'
    Clear-TinkyLog
    Type-Text "procmiss`n"
    Start-Sleep -Milliseconds 2000
    Check (-not ((Get-TinkyLog) -match 'procmiss')) 'T3 ignore_processes blocks the foreground'

    # ---- T4 user filter ---------------------------------------------------
    Write-TinkyIni -IgnoreUser $env:USERNAME
    Restart-For 'T4'
    Clear-TinkyLog
    Type-Text "usermiss`n"
    Start-Sleep -Milliseconds 2000
    Check (-not ((Get-TinkyLog) -match 'usermiss')) 'T4 ignore_users blocks the account' $env:USERNAME

    # ---- T5 title allow-list ---------------------------------------------
    Write-TinkyIni -OnlyTitle 'Tinky'
    Restart-For 'T5'
    Clear-TinkyLog
    Type-Text "titlehit`n"
    Start-Sleep -Milliseconds 2000
    Check ((Get-TinkyLog) -match 'titlehit') 'T5 only_titles allows a matching window'

    # ---- T6 title allow-list block ---------------------------------------
    Write-TinkyIni -OnlyTitle 'ZZZNoMatch'
    Restart-For 'T6'
    Clear-TinkyLog
    Type-Text "titlemiss`n"
    Start-Sleep -Milliseconds 2000
    Check (-not ((Get-TinkyLog) -match 'titlemiss')) 'T6 only_titles blocks other windows'

    # ---- T7 title deny-list ----------------------------------------------
    Write-TinkyIni -IgnoreTitle 'Tinky'
    Restart-For 'T7'
    Clear-TinkyLog
    Type-Text "titledeny`n"
    Start-Sleep -Milliseconds 2000
    Check (-not ((Get-TinkyLog) -match 'titledeny')) 'T7 ignore_titles vetoes a matching window'

    # ---- T8 rotation ------------------------------------------------------
    Write-TinkyIni -MaxKb 1
    Restart-For 'T8'
    Clear-TinkyLog
    foreach ($i in 1..12) {
        Type-Text ('x' * 500)
        Start-Sleep -Milliseconds 850
    }
    Start-Sleep -Milliseconds 1500
    $archives = @('.1', '.2', '.3') | Where-Object { Test-Path ($script:LogPath + $_) }
    Check ($archives.Count -eq 3) 'T8 rotation keeps .1/.2/.3' ($archives -join ',')

    # ---- T9 crash respawn -------------------------------------------------
    Write-TinkyIni
    Restart-For 'T9'
    $before = (Get-Process winkey).Id
    Stop-Process -Id $before -Force
    Start-Sleep -Seconds 8
    $after = Get-Process winkey -ErrorAction SilentlyContinue
    Check ($after -ne $null -and $after.Id -ne $before -and (Get-SvcLog) -match 'respawn') `
        'T9 payload respawns after a crash' ($before.ToString() + ' -> ' + $after.Id)

    # ---- T10 hot payload --------------------------------------------------
    $pidBefore = (Get-Process winkey).Id
    Move-Item (Join-Path $script:TestDir 'winkey.exe') (Join-Path $script:TestDir 'winkey.old') -Force
    Copy-Item (Join-Path $BuildDir 'winkey.exe') (Join-Path $script:TestDir 'winkey.exe') -Force
    (Get-Item (Join-Path $script:TestDir 'winkey.exe')).LastWriteTime = Get-Date
    Start-Sleep -Seconds 8
    $payload = Get-Process winkey -ErrorAction SilentlyContinue
    Check ($payload -ne $null -and $payload.Id -ne $pidBefore -and (Get-SvcLog) -match 'hot restarting') `
        'T10 payload restarts when winkey.exe changes' ($pidBefore.ToString() + ' -> ' + $payload.Id)

    # ---- T11 service update ----------------------------------------------
    Copy-Item $script:SvcPath (Join-Path $script:TestDir 'svc-new.exe') -Force
    $newHash = (Get-FileHash (Join-Path $script:TestDir 'svc-new.exe')).Hash
    & $script:SvcPath update (Join-Path $script:TestDir 'svc-new.exe') | Out-Null
    Start-Sleep -Seconds 10
    $nowHash = (Get-FileHash $script:SvcPath).Hash
    Check ($nowHash -eq $newHash -and (Test-ServiceRunning) -and (Get-SvcLog) -match 'update: installed') `
        'T11 service image updated in place' $nowHash.Substring(0, 8)

    # ---- T12 rollback -----------------------------------------------------
    $goodHash = (Get-FileHash $script:SvcPath).Hash
    Copy-Item (Join-Path $env:WINDIR 'System32\cmd.exe') (Join-Path $script:TestDir 'bad.exe') -Force
    & $script:SvcPath update (Join-Path $script:TestDir 'bad.exe') | Out-Null
    Start-Sleep -Seconds 12
    $backHash = (Get-FileHash $script:SvcPath).Hash
    Check ($backHash -eq $goodHash -and (Test-ServiceRunning) -and (Get-SvcLog) -match 'did not start') `
        'T12 update rolls back when the new image cannot start' $backHash.Substring(0, 8)

    # ---- T13 live reload --------------------------------------------------
    Write-TinkyIni -Format text
    Restart-For 'T13'
    Clear-TinkyLog
    Type-Text "textbefore`n"
    Start-Sleep -Milliseconds 2000
    $beforeLog = Get-TinkyLog
    Write-TinkyIni -Format json
    Start-Sleep -Seconds 6
    Type-Text "jsonafter`n"
    Start-Sleep -Milliseconds 2500
    $afterLog = Get-TinkyLog
    $afterLine = ($afterLog -split "`r?`n" | Where-Object { $_ -match 'jsonafter' } | Select-Object -Last 1)
    $afterJson = $null
    try { $afterJson = $afterLine | ConvertFrom-Json } catch { }
    Check (($beforeLog -match 'textbefore') -and ($beforeLog -notmatch '"type"') -and `
           ($afterJson -ne $null) -and $afterJson.type -eq 'keys') 'T13 ini reload text -> json without restart'

    # ---- T14 failure actions ---------------------------------------------
    $failure = sc.exe qfailure tinky 2>&1 | Out-String
    Check ($failure -match 'RESTART' -and $failure -match '5000' -and $failure -match '10000') `
        'T14 SCM failure actions configured'
} catch {
    Check $false 'HARNESS' $_.Exception.Message
} finally {
    Cleanup-Lab -Keep:$Keep
}

Complete-Report
