@echo off
rem ======================================================================
rem  Tinky Winky - build helper
rem
rem  Locates a Visual Studio installation (Build Tools or full IDE), loads
rem  the x64 developer environment, then runs NMAKE with /Wall /WX.
rem ======================================================================
setlocal EnableExtensions

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="

if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)

if not defined VCVARS (
    for %%p in (
        "%ProgramFiles%\Microsoft Visual Studio\18\BuildTools"
        "%ProgramFiles(x86)%\Microsoft Visual Studio\18\BuildTools"
        "%ProgramFiles%\Microsoft Visual Studio\18\Community"
        "%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools"
        "%ProgramFiles%\Microsoft Visual Studio\2022\Community"
    ) do (
        if not defined VCVARS if exist "%%~p\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%~p\VC\Auxiliary\Build\vcvars64.bat"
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

nmake /nologo /f Makefile %*
if errorlevel 1 (
    echo [-] Build failed.
    exit /b 1
)

echo [+] Build succeeded: build\svc.exe build\winkey.exe
exit /b 0
