$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$toolsRoot = 'C:\TinkyTools'
$installPath = 'C:\BuildTools'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
New-Item -ItemType Directory -Path $toolsRoot -Force | Out-Null

function Find-CompilerEnvironment {
    if (Test-Path $vswhere) {
        $installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($installation) {
            $candidate = Join-Path ($installation | Select-Object -First 1) 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { return $candidate }
        }
    }
    return $null
}

$vcvars = Find-CompilerEnvironment
if (-not $vcvars) {
    $installer = Join-Path $toolsRoot 'vs_buildtools.exe'
    Invoke-WebRequest -UseBasicParsing -Uri 'https://aka.ms/vs/17/release/vs_buildtools.exe' -OutFile $installer
    $signature = Get-AuthenticodeSignature -FilePath $installer
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
        throw 'The Build Tools installer does not have a valid Microsoft signature.'
    }
    $arguments = '--quiet --wait --norestart --nocache --installPath C:\BuildTools --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
    $process = Start-Process -FilePath $installer -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden
    if ($process.ExitCode -notin @(0, 3010)) {
        throw "Build Tools installation failed with exit code $($process.ExitCode). See %TEMP%\dd_* logs."
    }
    if ($process.ExitCode -eq 3010) {
        Write-Warning 'Build Tools requested a restart. Run vagrant reload after provisioning.'
    }
    $vcvars = Find-CompilerEnvironment
    if (-not $vcvars) { throw "MSVC was not found after installation in $installPath." }
}

@"
@echo off
call "$vcvars"
if errorlevel 1 exit /b 1
cd /d C:\workspace\tinky-winkey
"@ | Set-Content -LiteralPath "$toolsRoot\dev.cmd" -Encoding ASCII

# Verify CL, the Windows SDK/linker, and NMAKE together, outside the shared source tree.
$checkDir = Join-Path $toolsRoot 'toolchain-check'
New-Item -ItemType Directory -Path $checkDir -Force | Out-Null
'int main(void) { return 0; }' | Set-Content -LiteralPath "$checkDir\hello.c" -Encoding ASCII
@'
all:
	cl /nologo /Wall /WX hello.c /Fe:hello.exe
	hello.exe
'@ | Set-Content -LiteralPath "$checkDir\Makefile" -Encoding ASCII
@"
@echo off
call "$vcvars"
if errorlevel 1 exit /b 1
cd /d "$checkDir"
nmake /nologo /f Makefile
exit /b %errorlevel%
"@ | Set-Content -LiteralPath "$checkDir\check.cmd" -Encoding ASCII
& cmd.exe /d /c "$checkDir\check.cmd"
if ($LASTEXITCODE -ne 0) { throw "CL/NMAKE smoke check failed: $LASTEXITCODE" }

$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut('C:\Users\Public\Desktop\Tinky Developer Prompt.lnk')
$shortcut.TargetPath = "$env:SystemRoot\System32\cmd.exe"
$shortcut.Arguments = '/k C:\TinkyTools\dev.cmd'
$shortcut.WorkingDirectory = 'C:\workspace\tinky-winkey'
$shortcut.Save()
Write-Host 'Ready. Open Tinky Developer Prompt on the VM desktop, or run C:\TinkyTools\dev.cmd.'
