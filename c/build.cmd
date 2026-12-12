@echo off
rem Keep compiler temporaries inside the project: some environments deny
rem cl.exe access to the user's %TEMP%, which breaks every compile.
set "BUILDTMP=%~dp0build-tmp"
if not exist "%BUILDTMP%" mkdir "%BUILDTMP%" >nul 2>&1
set "TMP=%BUILDTMP%"
set "TEMP=%BUILDTMP%"
rem ======================================================================
rem  Tinky Winky - build helper
rem
rem  Works from an ordinary PowerShell or cmd prompt: finds a Visual
rem  Studio installation (Build Tools or full IDE), loads the x64
rem  developer environment, then runs NMAKE with /Wall /WX.
rem
rem  Usage:  build.cmd            build
rem          build.cmd re         clean, then build
rem ======================================================================
setlocal EnableExtensions EnableDelayedExpansion

set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)

if not defined VCVARS (
    for %%y in (2017 2019 2022 18) do (
        for %%e in (BuildTools Community Professional Enterprise) do (
            if not defined VCVARS if exist "%ProgramFiles%\Microsoft Visual Studio\%%y\%%e\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles%\Microsoft Visual Studio\%%y\%%e\VC\Auxiliary\Build\vcvars64.bat"
            if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\%%y\%%e\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\%%y\%%e\VC\Auxiliary\Build\vcvars64.bat"
        )
    )
)

if not defined VCVARS (
    echo [-] Could not find vcvars64.bat.
    echo     Install "Visual Studio Build Tools" with the C++ workload.
    exit /b 1
)

echo [*] Using %VCVARS%
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [-] vcvars64.bat failed.
    exit /b 1
)

rem A Visual Studio 2019 install does not always see a Windows SDK that was
rem installed separately: INCLUDE then has the CRT but no "um" directory and
rem <windows.h> is missing. Probe with one real compile; on failure, re-run
rem vcvarsall with the SDK version named explicitly.
set "PROBE=%BUILDTMP%\tinky_sdk_probe.c"
set "SDKOK="
echo #include ^<windows.h^> > "%PROBE%"
cl /nologo /c /Fo"%BUILDTMP%\tinky_sdk_probe.obj" "%PROBE%" >nul 2>&1
if not errorlevel 1 set "SDKOK=1"

if not defined SDKOK (
    set "SDKVER="
    for /d %%v in ("%ProgramFiles(x86)%\Windows Kits\10\Include\10.*") do set "SDKVER=%%~nxv"
    if defined SDKVER (
        set "VCVARSALL=%VCVARS:vcvars64.bat=vcvarsall.bat%"
        echo [*] Loading Windows SDK !SDKVER!
        call "!VCVARSALL!" x64 !SDKVER! >nul
        cl /nologo /c /Fo"%BUILDTMP%\tinky_sdk_probe.obj" "%PROBE%" >nul 2>&1
        if not errorlevel 1 set "SDKOK=1"
    )
)

del "%PROBE%" "%BUILDTMP%\tinky_sdk_probe.obj" >nul 2>&1
if not defined SDKOK (
    echo [-] The Windows SDK headers are not visible to the compiler.
    echo     Install the Windows 10/11 SDK and try again.
    exit /b 1
)

nmake /nologo /f Makefile %*
if errorlevel 1 (
    echo [-] Build failed.
    exit /b 1
)

echo [+] Build succeeded: build\svc.exe build\winkey.exe
exit /b 0
