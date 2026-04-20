@echo off
setlocal

set "TOOLS_DIR=%~dp0..\..\..\"
set "CONSUMER_TITLE=BLE-WIFI Cloud Consumer"
set "API_TITLE=BLE-WIFI Cloud API"
set "IDF_PY=D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe"
set "PY_EXE=python"
set "BROKER_HOST=192.168.249.254"
set "BROKER_PORT=1883"

if exist "%IDF_PY%" (
  set "PY_EXE=%IDF_PY%"
)

if not "%1"=="" (
  set "BROKER_HOST=%1"
)
if not "%2"=="" (
  set "BROKER_PORT=%2"
)

echo Starting BLE-WIFI cloud tools...
echo Python: %PY_EXE%
echo MQTT Broker: %BROKER_HOST%:%BROKER_PORT%
echo.
call :warn_broker_conflict
call :warn_loopback_choice "%BROKER_HOST%"

start "%CONSUMER_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& "%PY_EXE%" cloud_event_consumer.py --broker %BROKER_HOST% --port %BROKER_PORT%
start "%API_TITLE%" cmd /k cd /d "%TOOLS_DIR%" ^&^& "%PY_EXE%" cloud_event_api.py

echo.
echo Cloud consumer and API windows have been started.
echo Dashboard Cloud API Base should be: http://127.0.0.1:8765
echo If receiver uses another broker, run:
echo   tools\launchers\quick\start_local_ai_stack.bat
echo.
pause
goto :eof

:warn_broker_conflict
tasklist | findstr /I "mosquitto.exe" >nul
if %errorlevel%==0 (
  tasklist | findstr /I "node.exe" >nul
  if %errorlevel%==0 (
    echo [warn] both mosquitto and node broker are running.
    echo [warn] receiver, consumer, and dashboard must use the same MQTT instance.
    echo [warn] if receiver uses LAN IP such as 192.168.249.254, avoid consumer=127.0.0.1 unless they are truly the same broker.
    echo.
  )
)
goto :eof

:warn_loopback_choice
set "CHECK_HOST=%~1"
if /I "%CHECK_HOST%"=="127.0.0.1" (
  echo [warn] consumer is being pointed to 127.0.0.1.
  echo [warn] if ESP32 receiver uses your PC LAN IP, this may attach consumer to a different broker instance.
  echo.
)
goto :eof
