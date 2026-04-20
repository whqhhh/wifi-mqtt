#!/usr/bin/env python3
"""
BLE-WIFI telemetry logger.

Purpose:
1. Subscribe full telemetry topic: esp32/+/telemetry
2. Append raw telemetry payload to jsonl
3. Append training-oriented feature rows to csv

This script is intended for collecting local-AI training data on the
central receiver side.
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import pathlib
import sys
import time
from datetime import datetime
from typing import Any

import paho.mqtt.client as mqtt

from mqtt_broker_helper import format_connect_error, resolve_broker_host


CSV_FIELDS = [
    "logged_at",
    "topic",
    "device_id",
    "source_id",
    "zone_key",
    "ts",
    "edge_delay_ms",
    "temp",
    "hum",
    "batt_mv",
    "door",
    "light_lux",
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
    "risk_level",
    "anomaly_score",
    "reason_code",
    "reason_text",
    "central_risk_level",
    "central_score",
    "central_reason_code",
    "central_reason_text",
    "cross_zone_ready",
    "cross_zone_risk_level",
    "cross_zone_score",
    "cross_zone_reason_code",
    "cross_zone_reason_text",
    "cross_zone_peer_count",
    "cross_zone_temp_delta",
    "cross_zone_hum_delta",
    "cross_zone_abnormal_sync",
    "local_ai_risk_level",
    "local_ai_score",
    "local_ai_class_id",
    "local_ai_reason_code",
    "local_ai_reason_text",
    "label",
    "label_source",
    "notes",
]


def iso_now() -> str:
    return datetime.now().isoformat(timespec="seconds")


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    default_broker = str(os.getenv("BLE_WIFI_BROKER", "auto")).strip() or "auto"
    default_port = int(os.getenv("BLE_WIFI_BROKER_PORT", "1883"))
    parser = argparse.ArgumentParser(description="BLE-WIFI telemetry logger")
    parser.add_argument("--broker", default=default_broker, help="MQTT broker host")
    parser.add_argument("--port", type=int, default=default_port, help="MQTT broker port")
    parser.add_argument(
        "--topic",
        default=os.getenv("BLE_WIFI_TELEMETRY_TOPIC", "esp32/+/telemetry"),
        help="Telemetry topic",
    )
    parser.add_argument(
        "--jsonl",
        default=str(base_dir / "telemetry_log.jsonl"),
        help="Raw telemetry jsonl output path",
    )
    parser.add_argument(
        "--csv",
        default=str(base_dir / "telemetry_dataset.csv"),
        help="Training csv output path",
    )
    parser.add_argument("--username", default="", help="MQTT username")
    parser.add_argument("--password", default="", help="MQTT password")
    parser.add_argument("--client-id", default="ble-wifi-telemetry-logger", help="MQTT client id")
    parser.add_argument(
        "--reconnect-min",
        type=int,
        default=int(os.getenv("BLE_WIFI_MQTT_RECONNECT_MIN_S", "2")),
        help="Reconnect backoff minimum seconds",
    )
    parser.add_argument(
        "--reconnect-max",
        type=int,
        default=int(os.getenv("BLE_WIFI_MQTT_RECONNECT_MAX_S", "30")),
        help="Reconnect backoff maximum seconds",
    )
    return parser.parse_args()


def append_jsonl(path: pathlib.Path, record: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as fp:
        fp.write(json.dumps(record, ensure_ascii=False) + "\n")


def ensure_csv_header(path: pathlib.Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and path.stat().st_size > 0:
        return
    with path.open("w", encoding="utf-8-sig", newline="") as fp:
        writer = csv.DictWriter(fp, fieldnames=CSV_FIELDS)
        writer.writeheader()


def normalize_value(value: Any) -> str | int | float:
    if value is None:
        return ""
    if isinstance(value, (str, int, float)):
        return value
    if isinstance(value, bool):
        return int(value)
    return json.dumps(value, ensure_ascii=False)


def payload_to_csv_row(topic: str, payload: dict[str, Any]) -> dict[str, Any]:
    metrics = payload.get("metrics") or {}
    row = {
        "logged_at": iso_now(),
        "topic": topic,
        "device_id": payload.get("device_id", ""),
        "source_id": payload.get("source_id", ""),
        "zone_key": payload.get("zone_key", ""),
        "ts": payload.get("ts", ""),
        "edge_delay_ms": payload.get("edge_delay_ms", metrics.get("edge_delay_ms", "")),
        "temp": payload.get("temp", metrics.get("temp", "")),
        "hum": payload.get("hum", metrics.get("hum", "")),
        "batt_mv": metrics.get("batt_mv", ""),
        "door": metrics.get("door", ""),
        "light_lux": metrics.get("light_lux", ""),
        "zone_point_total": payload.get("zone_point_total", metrics.get("zone_point_total", "")),
        "zone_point_abnormal": payload.get("zone_point_abnormal", metrics.get("zone_point_abnormal", "")),
        "zone_gateway_risk_level": payload.get("zone_gateway_risk_level", ""),
        "zone_gateway_score": payload.get("zone_gateway_score", metrics.get("zone_gateway_score", "")),
        "zone_gateway_reason_code": payload.get("zone_gateway_reason_code", metrics.get("zone_gateway_reason_code", "")),
        "zone_temp_min": payload.get("zone_temp_min", metrics.get("zone_temp_min", "")),
        "zone_temp_max": payload.get("zone_temp_max", metrics.get("zone_temp_max", "")),
        "zone_hum_min": payload.get("zone_hum_min", metrics.get("zone_hum_min", "")),
        "zone_hum_max": payload.get("zone_hum_max", metrics.get("zone_hum_max", "")),
        "top_abnormal_point_id": payload.get("top_abnormal_point_id", metrics.get("top_abnormal_point_id", "")),
        "zone_inconsistent_point_count": payload.get(
            "zone_inconsistent_point_count", metrics.get("zone_inconsistent_point_count", "")
        ),
        "zone_consistency_score": payload.get("zone_consistency_score", metrics.get("zone_consistency_score", "")),
        "zone_temp_max_deviation": payload.get(
            "zone_temp_max_deviation", metrics.get("zone_temp_max_deviation", "")
        ),
        "zone_hum_max_deviation": payload.get(
            "zone_hum_max_deviation", metrics.get("zone_hum_max_deviation", "")
        ),
        "risk_level": payload.get("risk_level", ""),
        "anomaly_score": payload.get("anomaly_score", ""),
        "reason_code": payload.get("reason_code", ""),
        "reason_text": payload.get("reason_text", ""),
        "central_risk_level": payload.get("central_risk_level", ""),
        "central_score": payload.get("central_score", ""),
        "central_reason_code": payload.get("central_reason_code", ""),
        "central_reason_text": payload.get("central_reason_text", ""),
        "cross_zone_ready": payload.get("cross_zone_ready", ""),
        "cross_zone_risk_level": payload.get("cross_zone_risk_level", ""),
        "cross_zone_score": payload.get("cross_zone_score", ""),
        "cross_zone_reason_code": payload.get("cross_zone_reason_code", ""),
        "cross_zone_reason_text": payload.get("cross_zone_reason_text", ""),
        "cross_zone_peer_count": payload.get("cross_zone_peer_count", ""),
        "cross_zone_temp_delta": payload.get("cross_zone_temp_delta", ""),
        "cross_zone_hum_delta": payload.get("cross_zone_hum_delta", ""),
        "cross_zone_abnormal_sync": payload.get("cross_zone_abnormal_sync", ""),
        "local_ai_risk_level": payload.get("local_ai_risk_level", ""),
        "local_ai_score": payload.get("local_ai_score", ""),
        "local_ai_class_id": payload.get("local_ai_class_id", ""),
        "local_ai_reason_code": payload.get("local_ai_reason_code", ""),
        "local_ai_reason_text": payload.get("local_ai_reason_text", ""),
        "label": "",
        "label_source": "",
        "notes": "",
    }
    return {key: normalize_value(row.get(key)) for key in CSV_FIELDS}


def append_csv_row(path: pathlib.Path, row: dict[str, Any]) -> None:
    ensure_csv_header(path)
    with path.open("a", encoding="utf-8-sig", newline="") as fp:
        writer = csv.DictWriter(fp, fieldnames=CSV_FIELDS)
        writer.writerow(row)


def format_brief(topic: str, payload: dict[str, Any]) -> str:
    device_id = str(payload.get("device_id", "--"))
    source_id = str(payload.get("source_id", "--"))
    zone_key = str(payload.get("zone_key", "--"))
    temp = payload.get("temp", "--")
    hum = payload.get("hum", "--")
    risk = str(payload.get("risk_level", "--"))
    central = str(payload.get("central_risk_level", "--"))
    cross = str(payload.get("cross_zone_risk_level", "--"))
    local_ai = str(payload.get("local_ai_risk_level", "--"))
    return (
        f"[{iso_now()}] topic={topic} device={device_id} source={source_id} zone={zone_key} "
        f"temp={temp} hum={hum} risk={risk} central={central} cross={cross} local_ai={local_ai}"
    )


def main() -> int:
    args = parse_args()
    jsonl_path = pathlib.Path(args.jsonl)
    csv_path = pathlib.Path(args.csv)
    reconnect_min = max(1, int(args.reconnect_min))
    reconnect_max = max(reconnect_min, int(args.reconnect_max))
    retry_count = 0
    current_broker_host = args.broker

    def compute_backoff_s() -> int:
        capped = min(retry_count, 6)
        delay = reconnect_min * (2 ** capped)
        if delay > reconnect_max:
            delay = reconnect_max
        return delay

    def on_connect(client: mqtt.Client, _userdata, _flags, reason_code, _properties=None):
        nonlocal retry_count
        if reason_code != 0:
            print(f"[{iso_now()}] MQTT connect failed, reason={reason_code}", file=sys.stderr)
            return
        retry_count = 0
        print(f"[{iso_now()}] MQTT connected broker={current_broker_host}:{args.port}, subscribe topic={args.topic}")
        client.subscribe(args.topic, qos=1)

    def on_disconnect(_client: mqtt.Client, _userdata, disconnect_flags, reason_code, _properties=None):
        if reason_code == 0:
            print(f"[{iso_now()}] MQTT disconnected normally")
            return
        print(
            f"[{iso_now()}] MQTT disconnected, reason={reason_code}, flags={disconnect_flags}",
            file=sys.stderr,
        )

    def on_message(_client: mqtt.Client, _userdata, msg: mqtt.MQTTMessage):
        try:
            payload = json.loads(msg.payload.decode("utf-8"))
        except Exception as exc:
            print(f"[{iso_now()}] invalid payload topic={msg.topic} error={exc}", file=sys.stderr)
            return

        record = {
            "logged_at": iso_now(),
            "topic": msg.topic,
            "payload": payload,
        }
        append_jsonl(jsonl_path, record)
        append_csv_row(csv_path, payload_to_csv_row(msg.topic, payload))
        print(format_brief(msg.topic, payload))

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=args.client_id)
    if args.username:
        client.username_pw_set(args.username, args.password)
    client.reconnect_delay_set(min_delay=reconnect_min, max_delay=reconnect_max)
    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    client.on_message = on_message

    print(f"[{iso_now()}] MQTT broker request={args.broker}:{args.port}")
    print(f"[{iso_now()}] telemetry topic={args.topic}")
    print(f"[{iso_now()}] jsonl output={jsonl_path}")
    print(f"[{iso_now()}] csv output={csv_path}")
    print(f"[{iso_now()}] reconnect backoff={reconnect_min}s..{reconnect_max}s")

    while True:
        try:
            current_broker_host, broker_messages = resolve_broker_host(args.broker, args.port)
            for message in broker_messages:
                print(f"[{iso_now()}] {message}")
            print(f"[{iso_now()}] MQTT connect attempt={retry_count + 1} broker={current_broker_host}:{args.port}")
            client.connect(current_broker_host, args.port, keepalive=60)
            client.loop_forever(retry_first_connection=True)
            retry_count += 1
            wait_s = compute_backoff_s()
            print(f"[{iso_now()}] MQTT loop exited, retry in {wait_s}s", file=sys.stderr)
            time.sleep(wait_s)
        except KeyboardInterrupt:
            print(f"[{iso_now()}] stopping telemetry logger")
            try:
                client.disconnect()
            except Exception:
                pass
            return 0
        except Exception as exc:
            retry_count += 1
            wait_s = compute_backoff_s()
            error_text = str(exc)
            if "未找到可用的 MQTT broker" in error_text or "未提供 MQTT Broker 地址" in error_text:
                message = error_text
            else:
                message = format_connect_error(exc, args.broker, current_broker_host, args.port)
            print(
                f"[{iso_now()}] {message}; retry in {wait_s}s",
                file=sys.stderr,
            )
            time.sleep(wait_s)


if __name__ == "__main__":
    raise SystemExit(main())
