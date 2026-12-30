@echo off
setlocal
cd /d "%~dp0"
if not exist "build\FluidLab.exe" (
    echo FluidLab.exe is missing. Run .\build.ps1 in PowerShell first.
    pause
    exit /b 1
)
for /f %%t in ('powershell.exe -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmmss-fff"') do set "stamp=%%t"
set "logdir=artifacts\run-%stamp%-%RANDOM%"
mkdir "%logdir%" || exit /b 1
set "log=%logdir%\run.log"
echo Log: "%CD%\%log%"
"build\FluidLab.exe" %* > "%log%" 2>&1
set "result=%ERRORLEVEL%"
>> "%log%" echo Exit code %result%
if not "%result%"=="0" (
    powershell.exe -NoProfile -Command "'0x{0:X8}' -f [int]$env:result" >> "%log%"
    type "%log%"
    echo Log: "%CD%\%log%"
    pause
)
exit /b %result%
