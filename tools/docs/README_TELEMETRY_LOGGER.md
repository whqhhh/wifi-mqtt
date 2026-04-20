# Telemetry Logger

Project:

`D:\esp-code\BLE-WIFI`

## Purpose

This script subscribes to:

`esp32/+/telemetry`

It does two things:

1. appends the full raw payload to a local `jsonl` file
2. appends training-oriented feature rows to a local `csv` file

This is the recommended local data collection entry point for training the
central receiver side local AI model.

## Run

Default broker:

```powershell
python D:\esp-code\BLE-WIFI\tools\telemetry_logger.py
```

The script now auto-detects a reachable broker.
Current default candidate order:

1. `127.0.0.1:1883`
2. `192.168.249.254:1883`

One-click start:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`1. Start telemetry logger`

Specify broker and port:

```powershell
python D:\esp-code\BLE-WIFI\tools\telemetry_logger.py --broker 192.168.249.254 --port 1883
```

Specify custom output files:

```powershell
python D:\esp-code\BLE-WIFI\tools\telemetry_logger.py --jsonl D:\esp-code\BLE-WIFI\tools\telemetry_log.jsonl --csv D:\esp-code\BLE-WIFI\tools\telemetry_dataset.csv
```

## Output files

Raw jsonl:

`tools/telemetry_log.jsonl`

Training csv:

`tools/telemetry_dataset.csv`

## CSV fields

Main fields include:

1. `device_id`
2. `source_id`
3. `zone_key`
4. `temp`
5. `hum`
6. `door`
7. `batt_mv`
8. `zone_point_total`
9. `zone_point_abnormal`
10. `zone_consistency_score`
11. `zone_temp_max_deviation`
12. `zone_hum_max_deviation`
13. `risk_level`
14. `central_risk_level`
15. `central_score`
16. `local_ai_risk_level`
17. `local_ai_score`
18. `label`
19. `label_source`
20. `notes`

## Recommended collection flow

1. start local broker
2. start BLE-WIFI receiver
3. run `telemetry_logger.py`
4. let devices run through:
   - normal state
   - door disturbance
   - mild abnormal state
   - strong abnormal state
5. stop collection after enough samples
6. open `telemetry_dataset.csv`
7. fill `label` with:
   - `normal`
   - `warn`
   - `high`

If you prefer not to open the csv from terminal, run:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`3. Open telemetry dataset csv`

After labeling, run:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`4. Prepare training dataset`

## Broker note

The logger must connect to the same MQTT broker instance used by:

1. BLE-WIFI receiver
2. dashboard
3. consumer tools if they are running

If your receiver uses another broker, set these first:

```powershell
set BLE_WIFI_BROKER=127.0.0.1
set BLE_WIFI_BROKER_PORT=1883
```

Then run:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

If you need to stop logging, choose:

`2. Stop telemetry logger`

If connection fails, the script now prints Chinese diagnostics for:

1. port not listening
2. broker address mismatch
3. timeout / network unreachable

## Notes

1. `jsonl` is the full raw backup
2. `csv` is the training-friendly flattened table
3. keep collecting normal data, not only abnormal events

