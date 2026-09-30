@echo off
net session >nul 2>&1
if %errorLevel% == 0 (
    echo Permisos de administrador confirmados.
    powershell.exe -Command "Add-MpPreference -ExclusionPath 'C:\src', 'C:\thorium', 'C:\helium'"
    echo.
    echo =========================================================
    echo  Las carpetas C:\src, C:\thorium y C:\helium han sido
    echo  excluidas de Windows Defender correctamente.
    echo =========================================================
    timeout /t 3
) else (
    powershell -Command "Start-Process cmd -ArgumentList '/c %~fn0' -Verb RunAs"
)
