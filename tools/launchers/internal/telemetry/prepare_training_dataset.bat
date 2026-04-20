@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "PY_EXE=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "INPUT_CSV=%TOOLS_DIR%telemetry_dataset.csv"
set "OUTPUT_CSV=%TOOLS_DIR%telemetry_training_ready.csv"
set "SUMMARY_JSON=%TOOLS_DIR%telemetry_training_summary.json"
set "EXTRA_ARGS=--allow-weak-label"

if /I "%BLE_WIFI_ALLOW_WEAK_LABEL%"=="0" set "EXTRA_ARGS="

if not exist "%INPUT_CSV%" (
  echo telemetry_dataset.csv not found.
  echo.
  echo Run this first:
  echo   1. start telemetry logger
  echo   2. let device data accumulate
  echo   3. open telemetry_dataset.csv and fill label
  echo.
  pause
  exit /b 1
)

echo Prepare training dataset...
echo Input  : %INPUT_CSV%
echo Output : %OUTPUT_CSV%
echo Summary: %SUMMARY_JSON%
if not "%EXTRA_ARGS%"=="" echo Mode   : allow weak label
if "%EXTRA_ARGS%"=="" echo Mode   : strict label only
echo.

"%PY_EXE%" "%TOOLS_DIR%prepare_training_dataset.py" --input "%INPUT_CSV%" --output "%OUTPUT_CSV%" --summary "%SUMMARY_JSON%" %EXTRA_ARGS%
if errorlevel 1 (
  echo.
  echo Prepare training dataset failed.
  pause
  exit /b 1
)

echo.
echo Prepare training dataset done.
echo You can inspect:
echo   %OUTPUT_CSV%
echo   %SUMMARY_JSON%
echo.
pause
endlocal
exit /b 0
