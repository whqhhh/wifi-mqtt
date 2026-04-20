#!/usr/bin/env python3
"""
Prepare a clean training dataset from telemetry_dataset.csv.

Main goals:
1. keep only usable rows
2. convert numeric/categorical fields
3. require labels or optionally derive weak labels
4. export a compact training csv
5. print and save label/source statistics
"""

from __future__ import annotations

import argparse
import csv
import json
import pathlib
from collections import Counter
from typing import Any


LABEL_TO_ID = {
    "normal": 0,
    "warn": 1,
    "high": 2,
}

CATEGORICAL_MAPS = {
    "door": {"0": 0, "1": 1, "false": 0, "true": 1},
    "zone_gateway_risk_level": {"normal": 0, "warn": 1, "high": 2},
    "risk_level": {"normal": 0, "warn": 1, "high": 2},
    "central_risk_level": {"normal": 0, "warn": 1, "high": 2},
    "cross_zone_risk_level": {"normal": 0, "warn": 1, "high": 2},
    "local_ai_risk_level": {"normal": 0, "warn": 1, "high": 2},
}

FEATURE_COLUMNS = [
    "temp",
    "hum",
    "batt_mv",
    "door",
    "light_lux",
    "edge_delay_ms",
    "zone_point_total",
    "zone_point_abnormal",
    "zone_gateway_risk_level",
    "zone_gateway_score",
    "zone_gateway_reason_code",
    "zone_temp_min",
    "zone_temp_max",
    "zone_hum_min",
    "zone_hum_max",
    "top_abnormal_point_id",
    "zone_inconsistent_point_count",
    "zone_consistency_score",
    "zone_temp_max_deviation",
    "zone_hum_max_deviation",
    "anomaly_score",
    "reason_code",
    "central_risk_level",
    "central_score",
    "central_reason_code",
    "cross_zone_risk_level",
    "cross_zone_score",
    "cross_zone_reason_code",
    "cross_zone_peer_count",
    "cross_zone_temp_delta",
    "cross_zone_hum_delta",
    "cross_zone_abnormal_sync",
    "local_ai_risk_level",
    "local_ai_score",
    "local_ai_class_id",
    "local_ai_reason_code",
]

META_COLUMNS = [
    "logged_at",
    "topic",
    "device_id",
    "source_id",
    "zone_key",
    "ts",
    "label",
    "label_id",
    "label_source",
    "notes",
]


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="Prepare BLE-WIFI telemetry dataset for model training")
    parser.add_argument(
        "--input",
        default=str(base_dir / "telemetry_dataset.csv"),
        help="Input telemetry csv",
    )
    parser.add_argument(
        "--output",
        default=str(base_dir / "telemetry_training_ready.csv"),
        help="Output cleaned training csv",
    )
    parser.add_argument(
        "--summary",
        default=str(base_dir / "telemetry_training_summary.json"),
        help="Output summary json",
    )
    parser.add_argument(
        "--allow-weak-label",
        action=argparse.BooleanOptionalAction,
        default=False,
        help="Allow missing label by deriving weak label from current rule outputs",
    )
    parser.add_argument(
        "--drop-duplicates",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Drop duplicate rows by source_id + ts",
    )
    return parser.parse_args()


def parse_float(value: str) -> float | None:
    text = str(value or "").strip()
    if not text:
        return None
    try:
        return float(text)
    except Exception:
        return None


def parse_categorical(name: str, value: str) -> int | None:
    text = str(value or "").strip().lower()
    if not text:
        return None
    mapping = CATEGORICAL_MAPS.get(name)
    if not mapping:
        parsed = parse_float(text)
        return None if parsed is None else int(parsed)
    if text in mapping:
        return mapping[text]
    parsed = parse_float(text)
    return None if parsed is None else int(parsed)


def normalize_label(value: str) -> str:
    return str(value or "").strip().lower()


def derive_weak_label(row: dict[str, str]) -> str:
    for name in ("central_risk_level", "local_ai_risk_level", "risk_level"):
        label = normalize_label(row.get(name, ""))
        if label in LABEL_TO_ID:
            return label
    score = parse_float(row.get("central_score", ""))
    if score is not None:
        if score >= 0.72:
            return "high"
        if score >= 0.42:
            return "warn"
        return "normal"
    return ""


def build_output_row(row: dict[str, str], allow_weak_label: bool) -> tuple[dict[str, Any] | None, str]:
    output: dict[str, Any] = {}
    label = normalize_label(row.get("label", ""))
    label_source = str(row.get("label_source", "")).strip()

    if label not in LABEL_TO_ID and allow_weak_label:
        label = derive_weak_label(row)
        if label in LABEL_TO_ID and not label_source:
            label_source = "weak"

    if label not in LABEL_TO_ID:
        return None, "missing_label"

    output["label"] = label
    output["label_id"] = LABEL_TO_ID[label]
    output["label_source"] = label_source
    output["notes"] = str(row.get("notes", "")).strip()

    for key in ("logged_at", "topic", "device_id", "source_id", "zone_key", "ts"):
        output[key] = str(row.get(key, "")).strip()

    if not output["source_id"]:
        return None, "missing_source_id"

    for name in FEATURE_COLUMNS:
        raw_value = row.get(name, "")
        if name in CATEGORICAL_MAPS:
            parsed = parse_categorical(name, raw_value)
            output[name] = "" if parsed is None else parsed
        else:
            parsed = parse_float(raw_value)
            output[name] = "" if parsed is None else parsed

    if output["temp"] == "" or output["hum"] == "":
        return None, "missing_core_feature"

    return output, ""


def print_counter(title: str, counter: Counter[str]) -> None:
    print(title)
    if not counter:
        print("  (empty)")
        return
    for key, value in sorted(counter.items(), key=lambda item: (-item[1], item[0])):
        print(f"  {key}: {value}")


def main() -> int:
    args = parse_args()
    input_path = pathlib.Path(args.input)
    output_path = pathlib.Path(args.output)
    summary_path = pathlib.Path(args.summary)

    if not input_path.exists():
        print(f"input not found: {input_path}")
        return 1

    output_path.parent.mkdir(parents=True, exist_ok=True)
    summary_path.parent.mkdir(parents=True, exist_ok=True)

    kept_rows: list[dict[str, Any]] = []
    dropped = Counter()
    label_counter = Counter()
    label_source_counter = Counter()
    zone_counter = Counter()
    seen_keys: set[tuple[str, str]] = set()

    with input_path.open("r", encoding="utf-8-sig", newline="") as fp:
        reader = csv.DictReader(fp)
        for row in reader:
            clean_row, reason = build_output_row(row, args.allow_weak_label)
            if not clean_row:
                dropped[reason] += 1
                continue

            dedupe_key = (str(clean_row["source_id"]), str(clean_row["ts"]))
            if args.drop_duplicates and dedupe_key in seen_keys:
                dropped["duplicate_source_ts"] += 1
                continue
            seen_keys.add(dedupe_key)

            kept_rows.append(clean_row)
            label_counter[str(clean_row["label"])] += 1
            label_source_counter[str(clean_row["label_source"] or "--")] += 1
            zone_counter[str(clean_row["zone_key"] or "--")] += 1

    fieldnames = META_COLUMNS + FEATURE_COLUMNS
    with output_path.open("w", encoding="utf-8-sig", newline="") as fp:
        writer = csv.DictWriter(fp, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(kept_rows)

    summary = {
        "input": str(input_path),
        "output": str(output_path),
        "rows_total": sum(label_counter.values()) + sum(dropped.values()),
        "rows_kept": len(kept_rows),
        "rows_dropped": sum(dropped.values()),
        "allow_weak_label": bool(args.allow_weak_label),
        "drop_duplicates": bool(args.drop_duplicates),
        "label_distribution": dict(label_counter),
        "label_source_distribution": dict(label_source_counter),
        "zone_distribution": dict(zone_counter),
        "drop_reasons": dict(dropped),
        "feature_columns": FEATURE_COLUMNS,
    }
    with summary_path.open("w", encoding="utf-8") as fp:
        json.dump(summary, fp, ensure_ascii=False, indent=2)

    print(f"input : {input_path}")
    print(f"output: {output_path}")
    print(f"rows kept   : {len(kept_rows)}")
    print(f"rows dropped: {sum(dropped.values())}")
    print_counter("label distribution", label_counter)
    print_counter("label_source distribution", label_source_counter)
    print_counter("zone distribution", zone_counter)
    print_counter("drop reasons", dropped)
    print(f"summary json: {summary_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
