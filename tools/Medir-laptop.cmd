@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 2
if not exist "lab_3d.exe" (
  echo No esta lab_3d.exe junto a esta prueba. Extraiga primero el paquete portable completo.
  popd
  exit /b 2
)
rem --quick: 30 frames; --batch: 90 frames without an interactive pause.
if /i not "%~1"=="" if /i not "%~1"=="--quick" if /i not "%~1"=="--batch" (popd & exit /b 2)
set "frames=90"
if /i "%~1"=="--quick" set "frames=30"
set "salida=resultados-laptop-%RANDOM%-%RANDOM%"
mkdir "%salida%" || (popd & exit /b 2)
set "QT_FORCE_STDERR_LOGGING=1"
set "QSG_INFO=1"
set "QSG_RHI_BACKEND=d3d11"
set "QT_SCALE_FACTOR=1"
echo Midiendo la escala de pantalla de la laptop...
start "" /b /wait "lab_3d.exe" --benchmark 800x600 --frames 30 --quality light --preset 0 --clean --capture-session --no-control-server --ai-memory-vault --ai-config "%salida%\local.json" --bench-out "%salida%\escala.json" > "%salida%\escala.log" 2>&1
if errorlevel 1 goto :fallo
if not exist "%salida%\escala.json" goto :fallo
set "QT_SCALE_FACTOR="
for /f "usebackq delims=" %%D in (`powershell.exe -NoProfile -Command "$r=ConvertFrom-Json -InputObject (Get-Content -Raw -LiteralPath '%salida%\escala.json'); if($r.device_pixel_ratio -gt 0){(1.0/[double]$r.device_pixel_ratio).ToString([Globalization.CultureInfo]::InvariantCulture)}"`) do set "QT_SCALE_FACTOR=%%D"
if not defined QT_SCALE_FACTOR goto :fallo
echo Midiendo la escena 3D local. Deje terminar esta ventana.
for %%R in (1280x720 1920x1080) do (
  for %%Q in (light high) do (
    call :medir %%R %%Q || goto :fallo
  )
)
powershell.exe -NoLogo -NoProfile -NonInteractive -Command ^
  "$ErrorActionPreference='Stop';" ^
  "function Read-Trace($name) { Get-Content -LiteralPath (Join-Path $env:salida ($name+'.json')) -Raw -Encoding UTF8 | ConvertFrom-Json };" ^
  "function Confirm-Gpu($r) {" ^
  " if ($r.gpu_verified -isnot [bool] -or !$r.gpu_verified -or $r.gpu_verification -cne 'qt-device-dxgi-luid' -or" ^
  "     $r.gpu_backend -cne 'd3d11' -or $r.gpu_luid -cnotmatch '^[0-9a-f]{16}$' -or $r.gpu_luid -match '^0+$' -or" ^
  "     $null -eq $r.active_dxgi_adapter_index -or $r.gpu_software -isnot [bool] -or $r.gpu_software -or !$r.gpu_name) { throw 'Adaptador de Qt no verificado' };" ^
  " $seen=@($r.dxgi_adapters | Where-Object { $_.index -eq $r.active_dxgi_adapter_index -or $_.luid -ceq $r.gpu_luid });" ^
  " if ($seen.Count -ne 1 -or $seen[0].index -ne $r.active_dxgi_adapter_index -or $seen[0].luid -cne $r.gpu_luid -or" ^
  "     $seen[0].name -cne $r.gpu_name -or $seen[0].software -isnot [bool] -or $seen[0].software) { throw 'Inventario DXGI distinto' };" ^
  "};" ^
  "function Confirm-Trace($r,$dpi,$res,$grade,$n) {" ^
  " Confirm-Gpu $r;" ^
  " if ($r.gpu_luid -cne $dpi.gpu_luid -or $r.gpu_name -cne $dpi.gpu_name) { throw 'Cambio de GPU' };" ^
  " if ($r.window_pixels -ne $res -or $r.resolution -ne $res -or [Math]::Abs([double]$r.device_pixel_ratio - 1) -gt .001 -or" ^
  "     $r.graphics_quality -ne $grade -or $r.benchmark_workload -ne 'Mesa/preset0/orbit+GPE/v1' -or" ^
  "     $r.frames_measured -ne $n -or $r.frame_times_order -ne 'chronological' -or $r.frame_times_ms.Count -ne $n -or" ^
  "     $r.scene_pixels -notmatch '^[1-9][0-9]*x[1-9][0-9]*$') { throw ('Trazado incompatible: '+$res+' '+$grade) };" ^
  " $times=[double[]]$r.frame_times_ms.Clone(); $sum=0.0;" ^
  " foreach($t in $times) { if (!($t -gt 0) -or [double]::IsInfinity($t)) { throw 'Intervalo de cuadro invalido' }; $sum+=$t };" ^
  " [Array]::Sort($times);" ^
  " $stats=@{ avg_fps=(1000.0*$n/$sum); min_fps=(1000.0/$times[-1]); p95_ms=$times[[Math]::Floor(.95*$n)]; p99_ms=$times[[Math]::Floor(.99*$n)] };" ^
  " foreach($k in $stats.Keys) { if ($null -eq $r.$k -or !([Math]::Abs([double]$r.$k - $stats[$k]) -lt .00001)) { throw ('Metrica no coincide: '+$k) } };" ^
  " $scene=$r.scene_pixels.Split('x'); $window=$res.Split('x');" ^
  " if ([int]$scene[0] -gt [int]$window[0] -or [int]$scene[1] -gt [int]$window[1]) { throw 'Escena mayor que la ventana' };" ^
  "};" ^
  "$dpi=Read-Trace 'escala'; Confirm-Gpu $dpi;" ^
  "Write-Host ('GPU: '+$dpi.gpu_name+' / D3D11 / LUID '+$dpi.gpu_luid);" ^
  "foreach($res in '1280x720','1920x1080') { foreach($grade in 'light','high') {" ^
  " $r=Read-Trace ($res+'-'+$grade); Confirm-Trace $r $dpi $res $grade ([int]$env:frames);" ^
  " if ($r.gpu_request_honored -eq $false) { Write-Warning 'Qt no uso el adaptador solicitado. Se informa el observado.' };" ^
  " Write-Host ($res+' '+$grade+' / escena '+$r.scene_pixels+' / FPS '+[Math]::Round($r.avg_fps,2)+' / minimo '+[Math]::Round($r.min_fps,2)+' / p95 ms '+[Math]::Round($r.p95_ms,2)+' / p99 ms '+[Math]::Round($r.p99_ms,2));" ^
  "} };" ^
  "Write-Host 'GPU y trazas verificadas. Esto no certifica fluidez ni mide porcentaje de uso de GPU.';"
if errorlevel 1 goto :fallo
echo Resultados: "%CD%\%salida%"
if "%~1"=="" pause
popd
exit /b 0

:medir
echo Probando %1 / %2...
start "" /b /wait "lab_3d.exe" --benchmark %1 --frames %frames% --quality %2 --preset 0 --clean --capture-session --no-control-server --ai-memory-vault --ai-config "%salida%\local.json" --bench-out "%salida%\%1-%2.json" > "%salida%\%1-%2.log" 2>&1
if errorlevel 1 exit /b 1
if not exist "%salida%\%1-%2.json" exit /b 1
exit /b 0

:fallo
echo No termino una pasada. Consulte los archivos .log en "%salida%".
if "%~1"=="" pause
popd
exit /b 1
