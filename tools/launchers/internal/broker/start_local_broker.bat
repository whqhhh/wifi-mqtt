@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "BASE_DIR=%TOOLS_DIR%local_broker"
set "BROKER_TITLE=BLE-WIFI Local MQTT Broker"

echo Starting local MQTT broker...
start "%BROKER_TITLE%" cmd /k "cd /d %BASE_DIR% && node broker.js"
echo.
echo Local broker window started.
echo MQTT TCP: 1883
echo MQTT WebSocket: 8083
echo.
pause
