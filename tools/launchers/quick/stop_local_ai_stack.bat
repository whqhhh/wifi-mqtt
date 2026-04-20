@echo off
setlocal EnableExtensions
title BLE-WIFI Local Runtime Stopper

set "BROKER_TITLE=BLE-WIFI Local MQTT Broker"
set "CONSUMER_TITLE=BLE-WIFI Cloud Consumer"
set "API_TITLE=BLE-WIFI Cloud API"
set "LOGGER_TITLE=BLE-WIFI Telemetry Logger"

echo ==========================================
echo BLE-WIFI Local Runtime Stopper
echo ==========================================
echo.
echo Stopping BLE-WIFI runtime windows...

taskkill /FI "WINDOWTITLE eq %BROKER_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %CONSUMER_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %API_TITLE%" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq %LOGGER_TITLE%" /T /F >nul 2>nul

echo.
echo Stop command sent.
echo If a window was not started by BLE-WIFI scripts, close it manually.
echo.
pause
endlocal
exit /b 0
