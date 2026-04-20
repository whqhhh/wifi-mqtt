@echo off
setlocal

set "BROKER_TITLE=BLE-WIFI Local MQTT Broker"

echo Stopping local MQTT broker window...
taskkill /FI "WINDOWTITLE eq %BROKER_TITLE%" /T /F
echo.
echo If no window matched, close it manually.
pause
