@echo off
setlocal EnableExtensions
title BLE-WIFI Local AI Pipeline

set "SCRIPT_DIR=%~dp0"
set "INTERNAL_DIR=%SCRIPT_DIR%..\internal\telemetry"

if /I "%~1"=="stats_raw" goto stats_raw_once
if /I "%~1"=="stats_ready" goto stats_ready_once
if /I "%~1"=="prepare_train" goto helper_once
if /I "%~1"=="prepare" goto prepare_once
if /I "%~1"=="train" goto train_once
if /I "%~1"=="start_logger" goto start_logger_once
if /I "%~1"=="stop_logger" goto stop_logger_once

:menu
cls
echo ==========================================
echo BLE-WIFI Local AI Pipeline (All In One)
echo ==========================================
echo.
echo 1. Start telemetry logger
echo 2. Stop telemetry logger
echo 3. Open raw dataset (telemetry_dataset.csv)
echo 4. Prepare training dataset
echo 5. Train local model (from training_ready csv)
echo 6. One-click prepare + check + train
echo 7. Show raw dataset label stats
echo 8. Show training_ready label stats
echo 9. Timed collect then one-click train
echo 0. Exit
echo.
set /p "choice=Select: "

if "%choice%"=="1" goto start_logger
if "%choice%"=="2" goto stop_logger
if "%choice%"=="3" goto open_raw
if "%choice%"=="4" goto prepare
if "%choice%"=="5" goto train_only
if "%choice%"=="6" goto helper
if "%choice%"=="7" goto stats_raw
if "%choice%"=="8" goto stats_ready
if "%choice%"=="9" goto timed_collect_train
if "%choice%"=="0" goto end

echo.
echo Invalid option.
pause
goto menu

:start_logger
set "BLE_WIFI_BROKER="
set "BLE_WIFI_BROKER_PORT="
set /p "BROKER_HOST=Broker host [default 192.168.249.254]: "
set /p "BROKER_PORT=Broker port [default 1883]: "
if "%BROKER_HOST%"=="" set "BROKER_HOST=192.168.249.254"
if "%BROKER_PORT%"=="" set "BROKER_PORT=1883"
set "BLE_WIFI_BROKER=%BROKER_HOST%"
set "BLE_WIFI_BROKER_PORT=%BROKER_PORT%"
call "%INTERNAL_DIR%\start_telemetry_logger.bat"
echo.
pause
goto menu

:stop_logger
call "%INTERNAL_DIR%\stop_telemetry_logger.bat"
echo.
pause
goto menu

:open_raw
call "%INTERNAL_DIR%\open_telemetry_dataset.bat"
echo.
pause
goto menu

:prepare
set "BLE_WIFI_ALLOW_WEAK_LABEL="
set /p "USE_WEAK=Allow weak label fallback? [Y/n]: "
if /I "%USE_WEAK%"=="N" (
  set "BLE_WIFI_ALLOW_WEAK_LABEL=0"
) else (
  set "BLE_WIFI_ALLOW_WEAK_LABEL=1"
)
call "%INTERNAL_DIR%\prepare_training_dataset.bat"
echo.
pause
goto menu

:train_only
call "%INTERNAL_DIR%\train_local_ai_model.bat"
echo.
pause
goto menu

:helper
call "%SCRIPT_DIR%train_local_model_helper.bat"
echo.
pause
goto menu

:stats_raw
powershell -NoProfile -Command "$p='D:\esp-code\BLE-WIFI\tools\telemetry_dataset.csv'; if(!(Test-Path $p)){Write-Host 'raw dataset not found'; exit 1}; $d=Import-Csv $p; Write-Host ('rows=' + $d.Count); Write-Host ''; Write-Host 'label distribution'; $d|Group-Object label|Sort-Object Name|Format-Table Name,Count -AutoSize"
echo.
pause
goto menu

:stats_ready
powershell -NoProfile -Command "$p='D:\esp-code\BLE-WIFI\tools\telemetry_training_ready.csv'; if(!(Test-Path $p)){Write-Host 'training_ready dataset not found'; exit 1}; $d=Import-Csv $p; Write-Host ('rows=' + $d.Count); Write-Host ''; Write-Host 'label distribution'; $d|Group-Object label|Sort-Object Name|Format-Table Name,Count -AutoSize; Write-Host ''; Write-Host 'label_id distribution'; $d|Group-Object label_id|Sort-Object Name|Format-Table Name,Count -AutoSize"
echo.
pause
goto menu

:timed_collect_train
set "BLE_WIFI_BROKER="
set "BLE_WIFI_BROKER_PORT="
set /p "BROKER_HOST=Broker host [default 192.168.249.254]: "
set /p "BROKER_PORT=Broker port [default 1883]: "
set /p "MINUTES=Collect minutes [default 10]: "
if "%BROKER_HOST%"=="" set "BROKER_HOST=192.168.249.254"
if "%BROKER_PORT%"=="" set "BROKER_PORT=1883"
if "%MINUTES%"=="" set "MINUTES=10"
echo(%MINUTES%| findstr /R "^[0-9][0-9]*$" >nul
if errorlevel 1 set "MINUTES=10"
if %MINUTES% LSS 1 set "MINUTES=10"
set /a "SECONDS=%MINUTES%*60"

set "BLE_WIFI_BROKER=%BROKER_HOST%"
set "BLE_WIFI_BROKER_PORT=%BROKER_PORT%"
call "%INTERNAL_DIR%\start_telemetry_logger.bat"
echo.
echo Collecting telemetry for %MINUTES% minute(s)...
timeout /t %SECONDS% /nobreak >nul
call "%INTERNAL_DIR%\stop_telemetry_logger.bat"
echo.
echo Collection finished. Start one-click prepare + train...
call "%SCRIPT_DIR%train_local_model_helper.bat"
echo.
pause
goto menu

:end
endlocal
exit /b 0

:start_logger_once
set "BLE_WIFI_BROKER="
set "BLE_WIFI_BROKER_PORT="
if "%~2"=="" (set "BROKER_HOST=192.168.249.254") else (set "BROKER_HOST=%~2")
if "%~3"=="" (set "BROKER_PORT=1883") else (set "BROKER_PORT=%~3")
set "BLE_WIFI_BROKER=%BROKER_HOST%"
set "BLE_WIFI_BROKER_PORT=%BROKER_PORT%"
call "%INTERNAL_DIR%\start_telemetry_logger.bat"
goto end

:stop_logger_once
call "%INTERNAL_DIR%\stop_telemetry_logger.bat"
goto end

:prepare_once
if /I "%~2"=="strict" (
  set "BLE_WIFI_ALLOW_WEAK_LABEL=0"
) else (
  set "BLE_WIFI_ALLOW_WEAK_LABEL=1"
)
call "%INTERNAL_DIR%\prepare_training_dataset.bat"
goto end

:train_once
call "%INTERNAL_DIR%\train_local_ai_model.bat"
goto end

:helper_once
call "%SCRIPT_DIR%train_local_model_helper.bat"
goto end

:stats_raw_once
powershell -NoProfile -Command "$p='D:\esp-code\BLE-WIFI\tools\telemetry_dataset.csv'; if(!(Test-Path $p)){Write-Host 'raw dataset not found'; exit 1}; $d=Import-Csv $p; Write-Host ('rows=' + $d.Count); Write-Host ''; Write-Host 'label distribution'; $d|Group-Object label|Sort-Object Name|Format-Table Name,Count -AutoSize"
goto end

:stats_ready_once
powershell -NoProfile -Command "$p='D:\esp-code\BLE-WIFI\tools\telemetry_training_ready.csv'; if(!(Test-Path $p)){Write-Host 'training_ready dataset not found'; exit 1}; $d=Import-Csv $p; Write-Host ('rows=' + $d.Count); Write-Host ''; Write-Host 'label distribution'; $d|Group-Object label|Sort-Object Name|Format-Table Name,Count -AutoSize; Write-Host ''; Write-Host 'label_id distribution'; $d|Group-Object label_id|Sort-Object Name|Format-Table Name,Count -AutoSize"
goto end
