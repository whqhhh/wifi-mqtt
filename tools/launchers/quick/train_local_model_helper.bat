@echo off
setlocal EnableExtensions EnableDelayedExpansion
title BLE-WIFI Local Model Trainer Helper

set "SCRIPT_DIR=%~dp0"
set "TOOLS_DIR=%SCRIPT_DIR%..\..\"
for %%I in ("%TOOLS_DIR%") do set "TOOLS_DIR=%%~fI"
set "PY_EXE=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
if not exist "%PY_EXE%" set "PY_EXE=python"

set "RAW_CSV=%TOOLS_DIR%telemetry_dataset.csv"
set "READY_CSV=%TOOLS_DIR%telemetry_training_ready.csv"
set "SUMMARY_JSON=%TOOLS_DIR%telemetry_training_summary.json"
set "ARTIFACT_JSON=%TOOLS_DIR%local_ai_model_artifact.json"
set "REPORT_JSON=%TOOLS_DIR%local_ai_model_report.json"
set "HEADER_FILE=%TOOLS_DIR%..\main\local_ai_trained_params.h"

set "MIN_SAMPLES=30"
set "MIN_CLASSES=2"
set "PREPARE_ARGS=--allow-weak-label"

echo ==========================================
echo BLE-WIFI Local Model Trainer Helper
echo ==========================================
echo.
echo Python   : %PY_EXE%
echo Raw CSV  : %RAW_CSV%
echo Ready CSV: %READY_CSV%
echo.

if not exist "%RAW_CSV%" (
  echo [error] telemetry_dataset.csv not found.
  echo Please start telemetry logger first and collect data.
  echo.
  pause
  exit /b 1
)

set /p "USE_WEAK=Use weak label fallback during prepare? [Y/n]: "
if /I "%USE_WEAK%"=="N" set "PREPARE_ARGS="

set /p "MIN_SAMPLES_INPUT=Min samples for training [default 30]: "
if not "%MIN_SAMPLES_INPUT%"=="" set "MIN_SAMPLES=%MIN_SAMPLES_INPUT%"

set /p "MIN_CLASSES_INPUT=Min label classes [default 2]: "
if not "%MIN_CLASSES_INPUT%"=="" set "MIN_CLASSES=%MIN_CLASSES_INPUT%"

echo(%MIN_SAMPLES%| findstr /R "^[0-9][0-9]*$" >nul
if errorlevel 1 set "MIN_SAMPLES=30"
if %MIN_SAMPLES% LSS 1 set "MIN_SAMPLES=30"

echo(%MIN_CLASSES%| findstr /R "^[0-9][0-9]*$" >nul
if errorlevel 1 set "MIN_CLASSES=2"
if %MIN_CLASSES% LSS 1 set "MIN_CLASSES=2"

echo.
echo Selected thresholds:
echo min_samples = %MIN_SAMPLES%
echo min_classes = %MIN_CLASSES%
echo.

echo.
echo [1/3] Prepare training dataset...
"%PY_EXE%" "%TOOLS_DIR%prepare_training_dataset.py" --input "%RAW_CSV%" --output "%READY_CSV%" --summary "%SUMMARY_JSON%" %PREPARE_ARGS%
if errorlevel 1 (
  echo.
  echo [error] Prepare training dataset failed.
  pause
  exit /b 1
)

if not exist "%READY_CSV%" (
  echo.
  echo [error] training_ready csv not generated.
  pause
  exit /b 1
)

for /f %%A in ('powershell -NoProfile -Command "$d = Import-Csv '%READY_CSV%'; $d.Count"') do set "ROW_COUNT=%%A"
for /f %%A in ('powershell -NoProfile -Command "$d = Import-Csv '%READY_CSV%'; $set = New-Object 'System.Collections.Generic.HashSet[string]'; foreach($row in $d){ [void]$set.Add([string]$row.label_id) }; $set.Count"') do set "CLASS_COUNT=%%A"

if "%ROW_COUNT%"=="" set "ROW_COUNT=0"
if "%CLASS_COUNT%"=="" set "CLASS_COUNT=0"
echo(%ROW_COUNT%| findstr /R "^[0-9][0-9]*$" >nul
if errorlevel 1 set "ROW_COUNT=0"
echo(%CLASS_COUNT%| findstr /R "^[0-9][0-9]*$" >nul
if errorlevel 1 set "CLASS_COUNT=0"

echo.
echo [2/3] Training data check:
echo rows   = %ROW_COUNT%
echo classes= %CLASS_COUNT%
echo.
powershell -NoProfile -Command "Import-Csv '%READY_CSV%' | Group-Object label_id | Sort-Object Name | Format-Table Name,Count -AutoSize"
echo.

if %ROW_COUNT% LSS %MIN_SAMPLES% (
  echo [error] Not enough samples for training.
  echo Required = %MIN_SAMPLES%, current = %ROW_COUNT%.
  echo Keep collecting data, then run this script again.
  echo.
  pause
  exit /b 1
)

if %CLASS_COUNT% LSS %MIN_CLASSES% (
  echo [error] Label diversity is too low.
  echo Required classes = %MIN_CLASSES%, current classes = %CLASS_COUNT%.
  echo Example target: normal + high.
  echo Current dataset cannot train a useful classifier.
  echo.
  pause
  exit /b 1
)

echo [3/3] Train local AI model...
"%PY_EXE%" "%TOOLS_DIR%train_local_ai_model.py" --input "%READY_CSV%" --artifact-json "%ARTIFACT_JSON%" --report-json "%REPORT_JSON%" --c-header "%HEADER_FILE%" --min-samples %MIN_SAMPLES% --min-classes %MIN_CLASSES%
if errorlevel 1 (
  echo.
  echo [error] Model training failed.
  echo Check report and data distribution:
  echo   %SUMMARY_JSON%
  echo   %REPORT_JSON%
  echo.
  pause
  exit /b 1
)

echo.
echo Training completed.
echo Output files:
echo   %ARTIFACT_JSON%
echo   %REPORT_JSON%
echo   %HEADER_FILE%
echo.
echo Next step:
echo   idf.py build flash monitor
echo.
pause
endlocal
exit /b 0
