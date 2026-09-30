# Monitor de Compilación en Tiempo Real - Selenium AVX2
param(
    [int]$EstimatedTotal = 0
)

$outDir = "C:\src\chromium\src\out\thorium"
$ninjaLog = Join-Path $outDir ".ninja_log"
$startTime = Get-Date

Clear-Host
try { $host.UI.RawUI.WindowTitle = "⚡ Monitor de Compilación - Selenium x64 AVX2" } catch {}

function Get-DoneActions {
    param([string]$path)
    if (-not (Test-Path $path)) { return 0 }
    try {
        $count = 0
        $fileStream = [System.IO.File]::Open($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
        $reader = New-Object System.IO.StreamReader($fileStream)
        while ($reader.ReadLine() -ne $null) { $count++ }
        $reader.Close()
        $fileStream.Close()
        return $count
    } catch {
        return 0
    }
}

function Get-ObjCount {
    param([string]$dir)
    if (-not (Test-Path $dir)) { return 0 }
    try {
        return (Get-ChildItem -Path $dir -Filter "*.obj" -Recurse -ErrorAction SilentlyContinue).Count
    } catch {
        return 0
    }
}

while ($true) {
    $now = Get-Date
    $elapsed = $now - $startTime
    $elapsedStr = "{0:d2}:{1:d2}:{2:d2}" -f [int]$elapsed.TotalHours, $elapsed.Minutes, $elapsed.Seconds
    
    # 1. Conteo de acciones y objetos
    $ninjaActions = Get-DoneActions $ninjaLog
    $objDir = Join-Path $outDir "obj"
    $objCount = Get-ObjCount $objDir
    $doneActions = [math]::Max($ninjaActions, $objCount)
    
    # Objetivo total para el navegador completo (chrome -> selenium.exe)
    $targetTotal = 35759
    $remaining = [math]::Max(0, $targetTotal - $doneActions)
    $percent = [math]::Min(100.0, [math]::Round(($doneActions / $targetTotal) * 100, 1))
    
    # 2. Barra de progreso visual
    $barWidth = 28
    $filled = [int](($percent / 100) * $barWidth)
    $empty = $barWidth - $filled
    $bar = ("#" * $filled) + ("-" * $empty)
    
    # 3. Procesos de compiladores
    $clangProcs = Get-Process -Name "clang-cl" -ErrorAction SilentlyContinue
    $rustProcs = Get-Process -Name "rustc" -ErrorAction SilentlyContinue
    $lldProcs = Get-Process -Name "lld-link" -ErrorAction SilentlyContinue
    $sisoProcs = Get-Process -Name "siso" -ErrorAction SilentlyContinue
    
    $compilersCount = 0
    $compilersRamMB = 0
    
    $allProcs = @()
    if ($clangProcs) { $allProcs += $clangProcs }
    if ($rustProcs) { $allProcs += $rustProcs }
    if ($lldProcs) { $allProcs += $lldProcs }
    
    if ($allProcs.Count -gt 0) {
        $compilersCount = $allProcs.Count
        $totalBytes = ($allProcs | Measure-Object -Property WorkingSet64 -Sum).Sum
        $compilersRamMB = [math]::Round($totalBytes / 1MB, 0)
    }
    
    # 4. Memoria del Sistema Total
    $os = Get-CimInstance Win32_OperatingSystem
    $sysTotalGB = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1)
    $sysFreeGB = [math]::Round($os.FreePhysicalMemory / 1MB, 1)
    $sysUsedGB = [math]::Round($sysTotalGB - $sysFreeGB, 1)
    
    # 5. Estado
    $phase = "Compilando C++/C con Clang"
    if ($lldProcs) {
        $phase = "Enlazando binarios (ThinLTO LLD)"
    } elseif ($rustProcs) {
        $phase = "Compilando modulos Rust"
    } elseif ($clangProcs) {
        $phase = "Compilando con Clang AVX2"
    } elseif ($sisoProcs) {
        $phase = "Siso: Planificando dependencias"
    } else {
        $phase = "En espera / Finalizando etapa"
    }

    try { [Console]::SetCursorPosition(0, 0) } catch { Clear-Host }
    Write-Host "==========================================================================" -ForegroundColor Cyan
    Write-Host "            MONITOR DE COMPILACION EN TIEMPO REAL: SELENIUM               " -ForegroundColor Green
    Write-Host "==========================================================================" -ForegroundColor Cyan
    Write-Host ("  Tiempo transcurrido : {0}   |  Fase: {1}" -f $elapsedStr, $phase) -ForegroundColor White
    Write-Host "--------------------------------------------------------------------------" -ForegroundColor DarkCyan
    Write-Host ("  Progreso            : [{0}] {1,5:N1}%" -f $bar, $percent) -ForegroundColor Yellow
    Write-Host ("  Acciones completadas: {0,6}  |  Restantes: {1,6}  |  Objetos .obj: {2,5}" -f $doneActions, $remaining, $objCount) -ForegroundColor White
    Write-Host "--------------------------------------------------------------------------" -ForegroundColor DarkCyan
    Write-Host ("  Hilos compiladores  : {0,2}/12 activos  (Clang / Rust / LLD)" -f $compilersCount) -ForegroundColor Green
    Write-Host ("  RAM de Compiladores : {0,5} MB ({1:N1} GB)" -f $compilersRamMB, ($compilersRamMB / 1024)) -ForegroundColor White
    Write-Host ("  RAM Total Sistema   : {0:N1} GB en uso  /  {1:N1} GB totales" -f $sysUsedGB, $sysTotalGB) -ForegroundColor Cyan
    Write-Host "==========================================================================" -ForegroundColor Cyan
    Write-Host "  Nota: Clang asigna RAM dinamicamente. Al compilar Blink, V8 y ThinLTO," -ForegroundColor Gray
    Write-Host "  el uso de RAM aumentara automaticamente a 12-16+ GB segun se necesite." -ForegroundColor Gray
    Write-Host "  Presiona Ctrl+C en cualquier momento para cerrar este monitor." -ForegroundColor DarkGray
    Write-Host "==========================================================================" -ForegroundColor Cyan

    Start-Sleep -Seconds 2
}
