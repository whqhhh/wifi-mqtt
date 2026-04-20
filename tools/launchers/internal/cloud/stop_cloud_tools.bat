@echo off
setlocal

echo Stopping BLE-WIFI cloud tool windows...
taskkill /FI "WINDOWTITLE eq BLE-WIFI Cloud Consumer" /T /F >nul 2>nul
taskkill /FI "WINDOWTITLE eq BLE-WIFI Cloud API" /T /F >nul 2>nul

echo.
echo Stop command sent.
echo If a window was not started by toolbox.bat or quick launcher, close it manually.
echo.
pause
