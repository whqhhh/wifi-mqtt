@echo off
setlocal EnableExtensions
title BLE-WIFI Toolbox

set "TOOLS_DIR=%~dp0"
set "LAUNCHER_DIR=%TOOLS_DIR%launchers"
set "INTERNAL_LAUNCHER_DIR=%LAUNCHER_DIR%\internal"
for %%I in ("%TOOLS_DIR%..") do set "PROJECT_DIR=%%~fI"
set "IDF_PY=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "PY_EXE=python"
if exist "%IDF_PY%" set "PY_EXE=%IDF_PY%"

:menu
cls
echo ==========================================
echo BLE-WIFI Toolbox
echo ==========================================
echo.
echo Project : %PROJECT_DIR%
echo Python  : %PY_EXE%
echo.
call :warn_broker_conflict
echo [Broker]
echo 1. Start local MQTT broker
echo 2. Stop local MQTT broker
echo.
echo [Cloud Review]
echo 3. Start cloud tools [LAN broker] [rule only]
echo 4. Start cloud tools [LAN broker] [mock model]
echo 5. Start cloud tools [local broker] [rule only]
echo 6. Start cloud tools [local broker] [mock model]
echo 7. Start cloud tools [LAN broker] [real model]
echo 8. Start cloud tools [local broker] [real model]
echo 9. Stop cloud tools
echo 10. Query latest cloud events
echo 11. Show usage
echo 12. Test real model connection
echo.
echo [Telemetry And Training]
echo 13. Start telemetry logger
echo 14. Stop telemetry logger
echo 15. Open telemetry dataset csv
echo 16. Prepare training dataset
echo 17. One-click local model training helper
echo 18. Open local AI pipeline (all-in-one menu)
echo.
echo 0. Exit
echo.
set /p "choice=Select: "

if "%choice%"=="1" goto start_local_broker
if "%choice%"=="2" goto stop_local_broker
if "%choice%"=="3" goto start_cloud_lan_rule
if "%choice%"=="4" goto start_cloud_lan_mock
if "%choice%"=="5" goto start_cloud_local_rule
if "%choice%"=="6" goto start_cloud_local_mock
if "%choice%"=="7" goto start_cloud_lan_real
if "%choice%"=="8" goto start_cloud_local_real
if "%choice%"=="9" goto stop_cloud
if "%choice%"=="10" goto query_events
if "%choice%"=="11" goto usage
if "%choice%"=="12" goto test_real_model
if "%choice%"=="13" goto start_telemetry_logger
if "%choice%"=="14" goto stop_telemetry_logger
if "%choice%"=="15" goto open_telemetry_dataset
if "%choice%"=="16" goto prepare_training_dataset
if "%choice%"=="17" goto train_local_model_helper
if "%choice%"=="18" goto local_ai_pipeline
if "%choice%"=="0" goto end

echo.
echo Invalid option.
pause
goto menu

:start_local_broker
call "%INTERNAL_LAUNCHER_DIR%\broker\start_local_broker.bat"
goto menu

:stop_local_broker
call "%INTERNAL_LAUNCHER_DIR%\broker\stop_local_broker.bat"
goto menu

:start_cloud_lan_rule
call :start_cloud "192.168.249.254" "1883" "0" "mock"
goto menu

:start_cloud_lan_mock
call :start_cloud "192.168.249.254" "1883" "1" "mock"
goto menu

:start_cloud_local_rule
call :start_cloud "127.0.0.1" "1883" "0" "mock"
goto menu

:start_cloud_local_mock
call :start_cloud "127.0.0.1" "1883" "1" "mock"
goto menu

:start_cloud_lan_real
call :start_cloud_real "192.168.249.254" "1883"
goto menu

:start_cloud_local_real
call :start_cloud_real "127.0.0.1" "1883"
goto menu

:stop_cloud
call "%INTERNAL_LAUNCHER_DIR%\cloud\stop_cloud_tools.bat"
goto menu

:query_events
cls
echo Query latest 10 cloud events...
echo.
"%PY_EXE%" "%TOOLS_DIR%query_cloud_events.py" --limit 10
echo.
pause
goto menu

:test_real_model
cls
echo Test real model connection...
echo.
"%PY_EXE%" "%TOOLS_DIR%test_model_bridge.py"
echo.
pause
goto menu

:start_telemetry_logger
call "%INTERNAL_LAUNCHER_DIR%\telemetry\start_telemetry_logger.bat"
goto menu

:stop_telemetry_logger
call "%INTERNAL_LAUNCHER_DIR%\telemetry\stop_telemetry_logger.bat"
goto menu

:open_telemetry_dataset
call "%INTERNAL_LAUNCHER_DIR%\telemetry\open_telemetry_dataset.bat"
goto menu

:prepare_training_dataset
call "%INTERNAL_LAUNCHER_DIR%\telemetry\prepare_training_dataset.bat"
goto menu

:train_local_model_helper
call "%LAUNCHER_DIR%\quick\train_local_model_helper.bat"
goto menu

:local_ai_pipeline
call "%LAUNCHER_DIR%\quick\local_ai_pipeline.bat"
goto menu

:usage
cls
echo ==========================================
echo Usage
echo ==========================================
echo.
echo Local broker flow:
echo   Step 1: choose 1
echo   Step 2: choose 5, 6, or 8
echo.
echo LAN broker flow:
echo   Choose 3, 4, or 7
echo.
echo Rule only:
echo   current cloud rule review only
echo.
echo Mock model:
echo   enable demo model bridge for pipeline verification
echo.
echo Real model:
echo   edit tools\model_env.local.bat first, then choose 7 or 8
echo.
echo Local AI data collection:
echo   13 = start telemetry logger
echo   15 = open telemetry_dataset.csv and fill label
echo   16 = prepare training dataset
echo   17 = one-click local model training helper
echo   18 = local AI pipeline all-in-one menu
echo.
echo Label values:
echo   normal / warn / high
echo.
echo Dashboard Cloud API Base:
echo   http://127.0.0.1:8765
echo.
pause
goto menu

:start_cloud
set "BROKER_HOST=%~1"
set "BROKER_PORT=%~2"
set "LLM_ENABLE=%~3"
set "LLM_MODE=%~4"

cls
echo Start cloud tools...
echo Broker   : %BROKER_HOST%:%BROKER_PORT%
echo LLM      : %LLM_ENABLE%
echo LLM mode : %LLM_MODE%
echo.
call :warn_loopback_choice "%BROKER_HOST%"

set "CONSUMER_TITLE=BLE-WIFI Cloud Consumer"
set "API_TITLE=BLE-WIFI Cloud API"

start "%CONSUMER_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& set BLE_WIFI_LLM_ENABLE=%LLM_ENABLE% ^&^& set BLE_WIFI_LLM_MODE=%LLM_MODE% ^&^& set BLE_WIFI_BROKER=%BROKER_HOST% ^&^& set BLE_WIFI_BROKER_PORT=%BROKER_PORT% ^&^& "%PY_EXE%" cloud_event_consumer.py --broker %BROKER_HOST% --port %BROKER_PORT%
start "%API_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& "%PY_EXE%" cloud_event_api.py

echo Cloud tools started.
echo Dashboard Cloud API Base: http://127.0.0.1:8765
echo.
pause
goto :eof

:start_cloud_real
set "BROKER_HOST=%~1"
set "BROKER_PORT=%~2"
set "MODEL_ENV=%TOOLS_DIR%model_env.local.bat"

if not exist "%MODEL_ENV%" (
  echo model_env.local.bat not found.
  echo Please create or edit: %MODEL_ENV%
  pause
  goto :eof
)

call "%MODEL_ENV%"

if "%BLE_WIFI_LLM_ENABLE%"=="" set "BLE_WIFI_LLM_ENABLE=1"
if "%BLE_WIFI_LLM_MODE%"=="" set "BLE_WIFI_LLM_MODE=openai_compatible"

cls
echo Start cloud tools with real model...
echo Broker   : %BROKER_HOST%:%BROKER_PORT%
echo Base URL : %BLE_WIFI_LLM_BASE_URL%
echo Model    : %BLE_WIFI_LLM_MODEL%
echo.
call :warn_loopback_choice "%BROKER_HOST%"

if "%BLE_WIFI_LLM_API_KEY%"=="" (
  echo BLE_WIFI_LLM_API_KEY is empty.
  echo Edit: %MODEL_ENV%
  pause
  goto :eof
)

set "CONSUMER_TITLE=BLE-WIFI Cloud Consumer"
set "API_TITLE=BLE-WIFI Cloud API"

start "%CONSUMER_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& call "%MODEL_ENV%" ^&^& set BLE_WIFI_BROKER=%BROKER_HOST% ^&^& set BLE_WIFI_BROKER_PORT=%BROKER_PORT% ^&^& "%PY_EXE%" cloud_event_consumer.py --broker %BROKER_HOST% --port %BROKER_PORT%
start "%API_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& "%PY_EXE%" cloud_event_api.py

echo Cloud tools started in real-model mode.
echo Dashboard Cloud API Base: http://127.0.0.1:8765
echo.
pause
goto :eof

:end
endlocal
exit /b 0

:warn_broker_conflict
tasklist | findstr /I "mosquitto.exe" >nul
if %errorlevel%==0 (
  tasklist | findstr /I "node.exe" >nul
  if %errorlevel%==0 (
    echo [warn] mosquitto and node broker are both running.
    echo [warn] keep receiver, consumer, and dashboard on the same broker address.
    echo.
  )
)
goto :eof

:warn_loopback_choice
set "CHECK_HOST=%~1"
if /I "%CHECK_HOST%"=="127.0.0.1" (
  echo [warn] selected broker host is 127.0.0.1.
  echo [warn] if receiver uses LAN IP, this may split telemetry and ACK into different brokers.
  echo.
)
goto :eof
