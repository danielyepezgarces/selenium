@echo off
net session >nul 2>&1
if %errorLevel% == 0 (
    echo Administrator permissions confirmed.
    powershell.exe -Command "Add-MpPreference -ExclusionPath 'C:\src', 'C:\thorium', 'C:\helium', 'S:\src', 'S:\thorium', \"$env:LOCALAPPDATA\Selenium\""
    echo.
    echo =========================================================
    echo  Folders C:\src, C:\thorium, C:\helium, S:\src, S:\thorium
    echo  and %LOCALAPPDATA%\Selenium have been excluded.
    echo =========================================================
    timeout /t 3
) else (
    powershell -Command "Start-Process cmd -ArgumentList '/c %~fn0' -Verb RunAs"
)
