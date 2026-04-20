@echo off
setlocal

set "LOGGER_TITLE=BLE-WIFI TELEMETRY LOGGER"

echo Stopping telemetry logger windows if they exist...
taskkill /FI "WINDOWTITLE eq %LOGGER_TITLE%" /T /F >nul 2>nul

echo Done.

endlocal
