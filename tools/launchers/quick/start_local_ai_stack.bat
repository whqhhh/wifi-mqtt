@echo off
setlocal EnableExtensions
title BLE-WIFI Local Runtime Starter

set "SCRIPT_DIR=%~dp0"
set "TOOLS_DIR=%SCRIPT_DIR%..\..\"
for %%I in ("%TOOLS_DIR%") do set "TOOLS_DIR=%%~fI"
set "BROKER_DIR=%TOOLS_DIR%local_broker"
set "PY_EXE=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "NODE_EXE=D:\nodejs\node.exe"
set "MODEL_ENV=%TOOLS_DIR%model_env.local.bat"

set "BROKER_HOST=192.168.249.254"
set "BROKER_PORT=1883"
set "WS_PORT=8083"
set "API_PORT=8765"

set "BROKER_TITLE=BLE-WIFI Local MQTT Broker"
set "CONSUMER_TITLE=BLE-WIFI Cloud Consumer"
set "API_TITLE=BLE-WIFI Cloud API"
set "LOGGER_TITLE=BLE-WIFI Telemetry Logger"

echo ==========================================
echo BLE-WIFI Local Runtime Starter
echo ==========================================
echo.
echo This script will start:
echo 1. Local MQTT broker
echo 2. Cloud API
echo 3. Cloud consumer
echo 4. Telemetry logger
echo.
echo Receiver MQTT target should be:
echo   mqtt://%BROKER_HOST%:%BROKER_PORT%
echo Dashboard MQTT target should be:
echo   ws://%BROKER_HOST%:%WS_PORT%/mqtt
echo Dashboard Cloud API Base should be:
echo   http://127.0.0.1:%API_PORT%
echo.

sc query mosquitto | findstr /I "RUNNING" >nul 2>nul
if %errorlevel%==0 (
  echo [warn] mosquitto service is still running.
  echo [warn] stop it first or you may reconnect to the wrong broker.
  echo.
)

taskkill /FI "WINDOWTITLE eq %BROKER_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %CONSUMER_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %API_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %LOGGER_TITLE%" /T /F >nul 2>nul

echo Starting local broker...
if exist "%NODE_EXE%" (
  start "%BROKER_TITLE%" /D "%BROKER_DIR%" cmd /k "%NODE_EXE% broker.js"
) else (
  start "%BROKER_TITLE%" /D "%BROKER_DIR%" cmd /k "node broker.js"
)
powershell -NoProfile -Command "$ok=$false; for($i=0;$i -lt 6;$i++){ $r=Test-NetConnection -ComputerName '%BROKER_HOST%' -Port %BROKER_PORT% -WarningAction SilentlyContinue; if($r.TcpTestSucceeded){$ok=$true; break}; Start-Sleep -Seconds 1 }; if($ok){exit 0}else{exit 1}" >nul 2>nul
if not %errorlevel%==0 (
  echo [error] Broker did not open %BROKER_HOST%:%BROKER_PORT%.
  echo Check the broker window first.
  pause
  exit /b 1
)
powershell -NoProfile -Command "$ok=$false; for($i=0;$i -lt 4;$i++){ $r=Test-NetConnection -ComputerName '%BROKER_HOST%' -Port %WS_PORT% -WarningAction SilentlyContinue; if($r.TcpTestSucceeded){$ok=$true; break}; Start-Sleep -Seconds 1 }; if($ok){exit 0}else{exit 1}" >nul 2>nul
if not %errorlevel%==0 (
  echo [warn] WebSocket port %WS_PORT% is not open yet.
  echo Dashboard may not connect until the broker window is healthy.
  echo.
)

echo Starting cloud API...
start "%API_TITLE%" cmd /k "cd /d %TOOLS_DIR% && \"%PY_EXE%\" cloud_event_api.py"
powershell -NoProfile -Command "$ok=$false; for($i=0;$i -lt 4;$i++){ $r=Test-NetConnection -ComputerName '127.0.0.1' -Port %API_PORT% -WarningAction SilentlyContinue; if($r.TcpTestSucceeded){$ok=$true; break}; Start-Sleep -Seconds 1 }; if($ok){exit 0}else{exit 1}" >nul 2>nul
if not %errorlevel%==0 (
  echo [warn] Cloud API port %API_PORT% is not open yet.
  echo.
)

echo Starting cloud consumer...
if exist "%MODEL_ENV%" (
  start "%CONSUMER_TITLE%" cmd /k "cd /d %TOOLS_DIR% && call \"%MODEL_ENV%\" && set BLE_WIFI_BROKER=%BROKER_HOST% && set BLE_WIFI_BROKER_PORT=%BROKER_PORT% && \"%PY_EXE%\" -u cloud_event_consumer.py --broker %BROKER_HOST% --port %BROKER_PORT%"
) else (
  start "%CONSUMER_TITLE%" cmd /k "cd /d %TOOLS_DIR% && set BLE_WIFI_BROKER=%BROKER_HOST% && set BLE_WIFI_BROKER_PORT=%BROKER_PORT% && \"%PY_EXE%\" -u cloud_event_consumer.py --broker %BROKER_HOST% --port %BROKER_PORT%"
)

echo Starting telemetry logger...
start "%LOGGER_TITLE%" cmd /k "cd /d %TOOLS_DIR% && set BLE_WIFI_BROKER=%BROKER_HOST% && set BLE_WIFI_BROKER_PORT=%BROKER_PORT% && \"%PY_EXE%\" -u telemetry_logger.py --broker %BROKER_HOST% --port %BROKER_PORT%"

echo.
echo Runtime windows started.
echo.
echo Expected checks:
echo 1. Broker window prints MQTT TCP listening on 0.0.0.0:%BROKER_PORT%
echo 2. Broker window prints MQTT WebSocket listening on 0.0.0.0:%WS_PORT%
echo 3. Consumer window prints MQTT connected broker=%BROKER_HOST%:%BROKER_PORT%
echo 4. Logger window prints MQTT connected broker=%BROKER_HOST%:%BROKER_PORT%
echo 5. Browser uses ws://%BROKER_HOST%:%WS_PORT%/mqtt
echo 6. Browser Cloud API Base uses http://127.0.0.1:%API_PORT%
echo.
pause
endlocal
exit /b 0
