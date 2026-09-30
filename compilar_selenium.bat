@echo off
title Centro de Compilacion y Gestion de Selenium (AVX2 + Helium)
color 0B

:: ==============================================================================
:: Variables de Entorno
:: ==============================================================================
set DEPOT_TOOLS_UPDATE=0
set DEPOT_TOOLS_WIN_TOOLCHAIN=0
set vs2022_install=C:\Program Files\Microsoft Visual Studio\2022\Community
set THOR_DIR=C:\thorium
set PATH=C:\src\depot_tools;C:\Program Files\Git\cmd;C:\Users\Daniel Yepez Garces\AppData\Local\Programs\Python\Python314;%PATH%
set SRC_DIR=C:\src\chromium\src
set OUT_DIR=C:\src\chromium\src\out\thorium
set CMD_MODE=0

:: Si se paso un parametro por linea de comandos, procesarlo directamente
if "%1"=="1" (set TARGET=chrome & set AUTO_LAUNCH=0 & set CMD_MODE=1 & goto :EJECUTAR_COMPILACION)
if "%1"=="2" (set TARGET=chrome & set AUTO_LAUNCH=1 & set CMD_MODE=1 & goto :EJECUTAR_COMPILACION)
if "%1"=="3" (set TARGET=mini_installer & set AUTO_LAUNCH=0 & set CMD_MODE=1 & goto :EJECUTAR_COMPILACION)
if "%1"=="4" (set CMD_MODE=1 & goto :EJECUTAR_DRY_RUN)
if "%1"=="5" (set CMD_MODE=1 & goto :LIBERAR_LOCK)
if "%1"=="6" (set CMD_MODE=1 & goto :LANZAR_DIRECTO)
if "%1"=="7" exit /b 0
if not "%1"=="" (
    set TARGET=%1
    set AUTO_LAUNCH=0
    set CMD_MODE=1
    goto :EJECUTAR_COMPILACION
)

:MENU
cls
color 0B
echo ==============================================================================
echo           CENTRO DE CONTROL Y COMPILACION: SELENIUM BROWSER
echo ==============================================================================
echo.
echo  Selecciona la operacion que deseas realizar:
echo.
echo    [1] Compilar Selenium (chrome)           - Actualizacion rapida / incremental
echo    [2] Compilar y Abrir Selenium             - Compila y lanza selenium.exe al terminar
echo    [3] Generar Instalador (mini_installer)   - Crea el instalador independiente (.exe)
echo    [4] Verificacion rapida (Dry Run -n)      - Revisa que archivos faltan sin compilar
echo    [5] Desbloquear Ninja (.ninja_lock)       - Cierra procesos colgados y libera el lock
echo    [6] Abrir Selenium directamente           - Ejecuta out\thorium\selenium.exe ya compilado
echo    [7] Salir
echo.
echo ==============================================================================
set /p OPCION=" Ingresa tu opcion (1-7) y presiona Enter: "

if "%OPCION%"=="1" (
    set TARGET=chrome
    set AUTO_LAUNCH=0
    goto :EJECUTAR_COMPILACION
)
if "%OPCION%"=="2" (
    set TARGET=chrome
    set AUTO_LAUNCH=1
    goto :EJECUTAR_COMPILACION
)
if "%OPCION%"=="3" (
    set TARGET=mini_installer
    set AUTO_LAUNCH=0
    goto :EJECUTAR_COMPILACION
)
if "%OPCION%"=="4" (
    goto :EJECUTAR_DRY_RUN
)
if "%OPCION%"=="5" (
    goto :LIBERAR_LOCK
)
if "%OPCION%"=="6" (
    goto :LANZAR_DIRECTO
)
if "%OPCION%"=="7" (
    exit /b 0
)

echo.
echo  [ERROR] Opcion no valida. Presiona cualquier tecla para reintentar...
pause >nul
goto :MENU

:EJECUTAR_COMPILACION
cls
color 0A
echo ==============================================================================
echo  INICIANDO COMPILACION: Target = %TARGET%
echo ==============================================================================
echo  [INFO] Directorio: %SRC_DIR%
echo  [INFO] Siso/Ninja compilando con AVX2 + Helium...
echo ==============================================================================
echo.

cd /d "%SRC_DIR%"
:: Cerrar instancias abiertas para no bloquear archivos .pak ni .dll
taskkill /F /IM selenium.exe >nul 2>&1
taskkill /F /IM thorium.exe >nul 2>&1

call C:\src\depot_tools\autoninja.bat -C out\thorium %TARGET%

if %ERRORLEVEL% EQU 0 (
    echo.
    echo ==============================================================================
    echo  [EXITO] Operacion finalizada con exito!
    echo ==============================================================================
    if "%TARGET%"=="mini_installer" (
        if exist "%OUT_DIR%\thorium_AVX2_mini_installer.exe" (
            copy /y "%OUT_DIR%\thorium_AVX2_mini_installer.exe" "%OUT_DIR%\selenium_AVX2_installer.exe" >nul 2>&1
        )
        echo  Instalador generado en: %OUT_DIR%\selenium_AVX2_installer.exe
    ) else (
        echo  Ejecutable listo en:    %OUT_DIR%\selenium.exe
    )
    echo ==============================================================================
    
    if "%AUTO_LAUNCH%"=="1" (
        echo.
        echo [INFO] Iniciando Selenium Browser automaticamente...
        cd /d "%OUT_DIR%"
        start "" "selenium.exe"
    )
) else (
    color 0C
    echo.
    echo ==============================================================================
    echo  [AVISO] La compilacion se ha detenido o ha ocurrido un error.
    echo  Revisa las lineas rojas/errores de arriba para mas detalle.
    echo ==============================================================================
)

echo.
if "%CMD_MODE%"=="1" exit /b 0
pause
goto :MENU

:EJECUTAR_DRY_RUN
cls
color 0E
echo ==============================================================================
echo  VERIFICACION RAPIDA (DRY RUN): Comprobando estado del grafo...
echo ==============================================================================
cd /d "%SRC_DIR%"
call C:\src\depot_tools\autoninja.bat -C out\thorium -n chrome
echo.
if "%CMD_MODE%"=="1" exit /b 0
pause
goto :MENU

:LIBERAR_LOCK
cls
color 0E
echo ==============================================================================
echo  LIBERANDO BLOQUEOS Y PROCESOS ZOMBIES
echo ==============================================================================
echo  Cerrando procesos siso, ninja, clang-cl si estan colgados...
taskkill /F /IM siso.exe >nul 2>&1
taskkill /F /IM ninja.exe >nul 2>&1
if exist "%OUT_DIR%\.ninja_lock" (
    del /f /q "%OUT_DIR%\.ninja_lock"
    echo  [OK] Archivo .ninja_lock eliminado.
) else (
    echo  [OK] No habia archivo .ninja_lock bloqueado.
)
echo.
echo  Listo! El entorno de compilacion esta completamente desbloqueado.
echo.
if "%CMD_MODE%"=="1" exit /b 0
pause
goto :MENU

:LANZAR_DIRECTO
cls
echo [INFO] Lanzando Selenium Browser...
cd /d "%OUT_DIR%"
if exist "selenium.exe" (
    start "" "selenium.exe"
) else (
    echo [ERROR] No se encontro selenium.exe en %OUT_DIR%. Debes compilarlo primero (Opcion 1).
    if "%CMD_MODE%"=="1" exit /b 1
    pause
)
if "%CMD_MODE%"=="1" exit /b 0
goto :MENU
