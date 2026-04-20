@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "PY_EXE=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "INPUT_CSV=%TOOLS_DIR%telemetry_training_ready.csv"
set "ARTIFACT_JSON=%TOOLS_DIR%local_ai_model_artifact.json"
set "REPORT_JSON=%TOOLS_DIR%local_ai_model_report.json"
set "C_HEADER=%TOOLS_DIR%..\main\local_ai_trained_params.h"

if not exist "%INPUT_CSV%" (
  echo telemetry_training_ready.csv not found.
  echo.
  echo Run this first:
  echo   1. collect telemetry
  echo   2. label data
  echo   3. prepare training dataset
  echo.
  pause
  exit /b 1
)

echo Train local AI model...
echo Input   : %INPUT_CSV%
echo Artifact: %ARTIFACT_JSON%
echo Report  : %REPORT_JSON%
echo Header  : %C_HEADER%
echo.

"%PY_EXE%" "%TOOLS_DIR%train_local_ai_model.py" --input "%INPUT_CSV%" --artifact-json "%ARTIFACT_JSON%" --report-json "%REPORT_JSON%" --c-header "%C_HEADER%"
if errorlevel 1 (
  echo.
  echo Train local AI model failed.
  pause
  exit /b 1
)

echo.
echo Train local AI model done.
echo Rebuild receiver firmware to apply new params.
echo.
pause
endlocal
exit /b 0
