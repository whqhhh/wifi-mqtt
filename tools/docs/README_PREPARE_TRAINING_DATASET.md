# Prepare Training Dataset

Project:

`D:\esp-code\BLE-WIFI`

## Purpose

This script converts:

`tools/telemetry_dataset.csv`

into a cleaner training-ready table:

`tools/telemetry_training_ready.csv`

It does:

1. keep only usable rows
2. require labels by default
3. optionally derive weak labels
4. convert categorical risk fields into integers
5. export a summary json

## Run

Default:

```powershell
python D:\esp-code\BLE-WIFI\tools\prepare_training_dataset.py
```

One-click:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`4. Prepare training dataset`

Allow weak labels:

```powershell
python D:\esp-code\BLE-WIFI\tools\prepare_training_dataset.py --allow-weak-label
```

Custom paths:

```powershell
python D:\esp-code\BLE-WIFI\tools\prepare_training_dataset.py --input D:\esp-code\BLE-WIFI\tools\telemetry_dataset.csv --output D:\esp-code\BLE-WIFI\tools\telemetry_training_ready.csv --summary D:\esp-code\BLE-WIFI\tools\telemetry_training_summary.json
```

## Recommended flow

1. collect telemetry with `telemetry_logger.py`
2. open `telemetry_dataset.csv`
3. fill `label`
4. run `prepare_training_dataset.py`
5. inspect:
   - `telemetry_training_ready.csv`
   - `telemetry_training_summary.json`
6. run local model training
7. only then flash receiver with updated params

If you do not want to use the terminal for step 2, run:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`3. Open telemetry dataset csv`

It will open:

`tools/telemetry_dataset.csv`

with the system default csv application.

After preparation is done, continue with:

`tools/docs/README_LOCAL_AI_TRAINING.md`

## Label rule

Recommended labels:

1. `normal`
2. `warn`
3. `high`

If `--allow-weak-label` is enabled, the script will derive missing labels from:

1. `central_risk_level`
2. `local_ai_risk_level`
3. `risk_level`
4. `central_score`

This is only for quick prototyping.
Manual labels are still preferred.

