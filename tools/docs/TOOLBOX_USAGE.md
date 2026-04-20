# BLE-WIFI Toolbox Usage

Tool path:

`D:\esp-code\BLE-WIFI\tools\toolbox.bat`

One-click full local stack:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\start_local_ai_stack.bat`

One-click stop:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\stop_local_ai_stack.bat`

Integrated training and collection pipeline:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\local_ai_pipeline.bat`

`start_local_ai_stack.bat` current stable behavior:

1. start local MQTT broker
2. wait for `192.168.249.254:1883`
3. start cloud API on `127.0.0.1:8765`
4. start cloud consumer on `192.168.249.254:1883`
5. start telemetry logger on `192.168.249.254:1883`

## What it does

This toolbox groups common local operations into one menu:

1. start local MQTT broker
2. stop local MQTT broker
3. start cloud tools with LAN broker
4. start cloud tools with local broker
5. switch between rule-only, mock-model, and real-model modes
6. stop cloud tools
7. query latest cloud events
8. test real model connectivity

## How to run

In PowerShell:

```powershell
D:\esp-code\BLE-WIFI\tools\toolbox.bat
```

## Common flows

### Local broker

1. choose `1`
2. choose `5`, `6`, or `8`

### LAN broker

1. choose `3`, `4`, or `7`

## Modes

### Rule only

Only runs the current cloud rule review.

### Mock model

Runs the demo model bridge to verify the model result pipeline.

### Real model

Runs the real OpenAI-compatible model bridge.

For the current Volcengine VEI example, edit:

`D:\esp-code\BLE-WIFI\tools\model_env.local.bat`

Fill these values:

1. `BLE_WIFI_LLM_BASE_URL`
2. `BLE_WIFI_LLM_API_KEY`
3. `BLE_WIFI_LLM_MODEL`

Current recommended values:

```bat
set "BLE_WIFI_LLM_BASE_URL=https://ai-gateway.vei.volces.com/v1"
set "BLE_WIFI_LLM_MODEL=doubao-seed-1.6-thinking"
```

Real model trigger policy:

1. always run for `high` risk events
2. run for `review_needed + high/urgent priority`
3. run for `review_needed + ai/hybrid trigger`
4. low-risk events are marked as `skipped`

Test flow:

1. fill `tools/model_env.local.bat`
2. run `toolbox.bat`
3. choose `12`

## Dashboard

Cloud API Base:

`http://127.0.0.1:8765`

