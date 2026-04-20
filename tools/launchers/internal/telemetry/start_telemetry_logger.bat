@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "PY_EXE=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "LOGGER_TITLE=BLE-WIFI TELEMETRY LOGGER"

set "BROKER_HOST=%BLE_WIFI_BROKER%"
if "%BROKER_HOST%"=="" set "BROKER_HOST=192.168.249.254"

set "BROKER_PORT=%BLE_WIFI_BROKER_PORT%"
if "%BROKER_PORT%"=="" set "BROKER_PORT=1883"

echo Start telemetry logger...
echo Broker: %BROKER_HOST%:%BROKER_PORT%
echo JSONL : %TOOLS_DIR%telemetry_log.jsonl
echo CSV   : %TOOLS_DIR%telemetry_dataset.csv
echo.

start "%LOGGER_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& "%PY_EXE%" telemetry_logger.py --broker %BROKER_HOST% --port %BROKER_PORT%

echo Telemetry logger window started.
echo.
echo If receiver uses another broker, set env first:
echo   set BLE_WIFI_BROKER=127.0.0.1
echo   set BLE_WIFI_BROKER_PORT=1883

endlocal
