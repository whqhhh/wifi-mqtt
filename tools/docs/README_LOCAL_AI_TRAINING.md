# Local AI Training

Project:

`D:\esp-code\BLE-WIFI`

## Purpose

Train a compact linear classifier from:

`tools/telemetry_training_ready.csv`

Then export model parameters to:

`main/local_ai_trained_params.h`

Receiver firmware will use these params in `local_ai_model.c`.

## Feature Set

Current trained feature vector has 10 dimensions (engineered):

1. `temp_c`
2. `hum_rh`
3. `batt_mv`
4. `door_open`
5. `zone_abnormal_ratio`
6. `zone_consistency_score`
7. `zone_temp_max_deviation_c`
8. `zone_hum_max_deviation_rh`
9. `central_score`
10. `temp_hum_coupling`

## Run

Integrated menu:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Then choose:

`5. Train local model (from training_ready csv)`

Or directly run helper script (recommended):

```text
tools/launchers/quick/train_local_model_helper.bat
```

Integrated pipeline menu:

```text
tools/launchers/quick/local_ai_pipeline.bat
```

Pipeline command mode examples:

```powershell
tools\launchers\quick\local_ai_pipeline.bat stats_raw
tools\launchers\quick\local_ai_pipeline.bat stats_ready
tools\launchers\quick\local_ai_pipeline.bat start_logger 192.168.249.254 1883
tools\launchers\quick\local_ai_pipeline.bat prepare
tools\launchers\quick\local_ai_pipeline.bat prepare_train
```

Direct command:

```powershell
python D:\esp-code\BLE-WIFI\tools\train_local_ai_model.py
```

With explicit thresholds:

```powershell
python D:\esp-code\BLE-WIFI\tools\train_local_ai_model.py --min-samples 30 --min-classes 2
```

Disable class-balance (debug only):

```powershell
python D:\esp-code\BLE-WIFI\tools\train_local_ai_model.py --no-class-balance
```

## Data Requirements

1. Core fields must exist for each sample: `temp`, `hum`, `label_id`.
2. Non-core raw fields can be missing:
`batt_mv`, `door`, `zone_point_total`, `zone_point_abnormal`,
`zone_consistency_score`, `zone_temp_max_deviation`, `zone_hum_max_deviation`, `central_score`.
3. Missing non-core features are auto-imputed to `0.0` and recorded in training report.
4. At least 2 label classes are required (for example `normal` + `high`).
5. If data has only one class, training will stop with an explicit message.
6. Training uses class-balance by default for imbalanced datasets.
7. Training uses early-stop on validation loss to reduce overfit.

## Outputs

1. `tools/local_ai_model_artifact.json`
2. `tools/local_ai_model_report.json`
3. `main/local_ai_trained_params.h`

Report contains:

1. label distribution
2. dropped row reasons
3. imputed non-core feature counters
4. class weights
5. train/val metrics and confusion matrix
6. per-class precision/recall/f1

## Apply

After training, rebuild receiver firmware:

```powershell
idf.py build
idf.py flash monitor
```

## Safety Fallback

If no trained header is available, firmware keeps fallback mode:

`LOCAL_AI_TRAINED_MODEL_AVAILABLE = 0`

So current rule-based behavior is preserved.
