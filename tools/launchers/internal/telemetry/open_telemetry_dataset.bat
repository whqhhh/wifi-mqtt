@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "CSV_PATH=%TOOLS_DIR%telemetry_dataset.csv"

if not exist "%CSV_PATH%" (
  echo telemetry_dataset.csv not found.
  echo Start telemetry logger first and wait for data to arrive.
  echo.
  pause
  exit /b 1
)

start "" "%CSV_PATH%"
endlocal
exit /b 0
