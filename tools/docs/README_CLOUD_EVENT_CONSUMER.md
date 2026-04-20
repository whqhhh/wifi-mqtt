# cloud_event minimal consumer

Project:
`D:\esp-code\BLE-WIFI`

## Purpose

This script subscribes to:

`esp32/{device_id}/cloud_event`

It does three things:

1. Prints a short event summary in the terminal
2. Appends the full payload to a local `jsonl` file
3. Persists events into a local SQLite database

This is the minimum cloud-side entry point for the new high priority event channel.

## Install

```powershell
pip install -r D:\esp-code\BLE-WIFI\tools\requirements-cloud.txt
```

## Run

Default broker:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py
```

The script now auto-detects a reachable broker.
Current default candidate order:

1. `127.0.0.1:1883`
2. `192.168.249.254:1883`

Specify broker and port:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py --broker broker.emqx.io --port 1883
```

Specify jsonl output file:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py --output D:\esp-code\BLE-WIFI\tools\cloud_event_log.jsonl
```

Specify SQLite database path:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py --db D:\esp-code\BLE-WIFI\tools\cloud_event.db
```

## Output files

JSONL log:

```text
tools/cloud_event_log.jsonl
```

SQLite database:

```text
tools/cloud_event.db
```

## SQLite table

The script creates this table automatically:

`cloud_events`

Main fields:

1. `event_key`: dedupe key
2. `device_id`: source device
3. `source_id`: sender-side identity (used for multi-sender correlation)
4. `zone_key`: source zone identifier reported by the sender
5. `source_ts`: device source timestamp
6. `risk_level`: current risk
7. `reason_code` / `reason_text`: anomaly reason
8. `priority`: cloud review priority
9. `route`: cloud route
10. `trigger_type`: threshold / ai / hybrid
11. `flow_status`: default `pending`
12. `payload_json`: full raw payload
13. `cloud_assessment`: cloud-side assessment result
14. `cloud_confidence`: cloud-side confidence score
15. `cloud_reason`: cloud-side review reason
16. `cloud_action`: cloud-side suggested action
17. `cloud_feature_summary`: short rolling-window feature summary
18. `cloud_feature_json`: structured cloud-side feature payload

## Why SQLite is useful here

JSONL is good for raw logs, but weak for:

1. Query by device
2. Query by time range
3. Track pending / reviewing / closed states
4. Count daily high risk events
5. Avoid duplicated events

SQLite gives a lightweight local event store without deploying a full database service.

## Cloud-side secondary review

The consumer now runs a minimal cloud-side rule engine before writing the event.

Current cloud review output includes:

1. repeated persistent anomaly without door disturbance
2. possible operation disturbance caused by door activity
3. joint temperature and humidity abnormality
4. immediate manual inspection recommendation for high risk events
5. zone-wide environment abnormality inferred from multiple nearby devices
6. same-zone multi-device correlated abnormality for recent warn/high events
7. short-window environmental fluctuation feature extraction
8. operation-driven fluctuation detection using door-open ratio + rise slope
9. unstable environment judgement using rolling temperature/humidity span
10. long-window drift risk judgement (6-hour trend slope based)
11. zone-baseline deviation judgement (device vs zone long-window average)

## Optional model-enhanced review

The consumer now also supports an optional model-enhanced review layer.

This layer is additive:

1. the rule engine still runs first
2. the model layer runs after the rule engine
3. model outputs are stored separately in SQLite

Related fields:

1. `model_provider`
2. `model_name`
3. `model_status`
4. `model_assessment`
5. `model_confidence`
6. `model_reason`
7. `model_action`
8. `model_reviewed_at`
9. `model_raw_json`

Enable mock mode:

```powershell
$env:BLE_WIFI_LLM_ENABLE="1"
$env:BLE_WIFI_LLM_MODE="mock"
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py
```

Enable a real OpenAI-compatible endpoint:

```powershell
$env:BLE_WIFI_LLM_ENABLE="1"
$env:BLE_WIFI_LLM_MODE="openai_compatible"
$env:BLE_WIFI_LLM_BASE_URL="http://your-host/v1"
$env:BLE_WIFI_LLM_API_KEY="your-key"
$env:BLE_WIFI_LLM_MODEL="your-model-name"
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py
```

If not enabled, the consumer keeps using the existing rule-only path.

If your `cloud_event.db` already exists, restart the consumer once.
The script will extend the table automatically with the new cloud review fields.

## Next expansion

1. Query recent events:

```powershell
python D:\esp-code\BLE-WIFI\tools\query_cloud_events.py
```

2. Query by device:

```powershell
python D:\esp-code\BLE-WIFI\tools\query_cloud_events.py --device ESP_A1B2C3
```

3. Query by status:

```powershell
python D:\esp-code\BLE-WIFI\tools\query_cloud_events.py --status pending
```

4. Query by risk:

```powershell
python D:\esp-code\BLE-WIFI\tools\query_cloud_events.py --risk high
```

5. Start local HTTP API for dashboard sync:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_api.py
```

Default API base:

```text
http://127.0.0.1:8765
```

6. Update event status by row id:

```powershell
python D:\esp-code\BLE-WIFI\tools\update_cloud_event_status.py --id 12 --status reviewing
```

7. Update event status by event_key:

```powershell
python D:\esp-code\BLE-WIFI\tools\update_cloud_event_status.py --event-key "esp32/ESP_A1B2C3/cloud_event|ESP_A1B2C3|1710000000000|273|high" --status closed
```

8. Replace SQLite with a server database later if needed

## Dashboard usage

If you want the dashboard to show:

1. cloud review decision
2. cloud review reason
3. cloud review action

you must keep these two local tools running:

1. `cloud_event_consumer.py`
2. `cloud_event_api.py`

You can start them manually:

```powershell
python D:\esp-code\BLE-WIFI\tools\cloud_event_consumer.py
python D:\esp-code\BLE-WIFI\tools\cloud_event_api.py
```

Or use the one-click batch file:

```text
tools/launchers/internal/cloud/start_cloud_tools.bat
```

If you want the full local path including local broker, use:

```text
tools/launchers/quick/start_local_ai_stack.bat
```

In that mode:

1. local consumer uses `127.0.0.1:1883`
2. ESP32 receiver should still use your PC LAN IP such as `192.168.249.254:1883`

To stop the tool windows:

```text
tools/launchers/internal/cloud/stop_cloud_tools.bat
```

Recommended order:

1. start BLE-WIFI receiver device
2. run `launchers\internal\cloud\start_cloud_tools.bat`
3. open `dashboard.html`
4. set dashboard Cloud API Base to `http://127.0.0.1:8765`

