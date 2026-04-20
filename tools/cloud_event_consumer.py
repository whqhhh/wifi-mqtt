#!/usr/bin/env python3
"""
Minimal cloud event consumer:
1. Subscribe telemetry/cloud_event topics
2. Fast ACK telemetry packets for reliable uplink
3. Persist cloud_event records into local jsonl/SQLite
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import sqlite3
import sys
import time
from datetime import datetime
from typing import Any

import paho.mqtt.client as mqtt

from cloud_model_bridge import CloudModelReviewResult, run_optional_model_review
from cloud_rule_engine import evaluate_event
from mqtt_broker_helper import format_connect_error, resolve_broker_host

_MODEL_REVIEW_CACHE: dict[str, tuple[float, CloudModelReviewResult]] = {}


def iso_now() -> str:
    return datetime.now().isoformat(timespec="seconds")


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    default_broker = str(os.getenv("BLE_WIFI_BROKER", "auto")).strip() or "auto"
    default_port = int(os.getenv("BLE_WIFI_BROKER_PORT", "1883"))
    parser = argparse.ArgumentParser(description="BLE-WIFI cloud_event minimal consumer")
    parser.add_argument("--broker", default=default_broker, help="MQTT broker host")
    parser.add_argument("--port", type=int, default=default_port, help="MQTT broker port")
    parser.add_argument(
        "--topic-cloud-event",
        default=os.getenv("BLE_WIFI_CLOUD_EVENT_TOPIC", "esp32/+/cloud_event"),
        help="Cloud event topic",
    )
    parser.add_argument(
        "--topic-ack-source",
        default=os.getenv("BLE_WIFI_ACK_SOURCE_TOPIC", "esp32/+/telemetry"),
        help="Telemetry topic used for ACK source",
    )
    # Backward compatibility for old scripts.
    parser.add_argument("--topic", default="", help=argparse.SUPPRESS)
    parser.add_argument(
        "--output",
        default=str(base_dir / "cloud_event_log.jsonl"),
        help="Output jsonl file path",
    )
    parser.add_argument(
        "--db",
        default=str(base_dir / "cloud_event.db"),
        help="SQLite database path",
    )
    parser.add_argument("--username", default="", help="MQTT username")
    parser.add_argument("--password", default="", help="MQTT password")
    parser.add_argument("--client-id", default="ble-wifi-cloud-consumer", help="MQTT Client ID")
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
    parser.add_argument(
        "--ack",
        action=argparse.BooleanOptionalAction,
        default=str(os.getenv("BLE_WIFI_CLOUD_ACK_ENABLE", "1")).strip().lower() in {"1", "true", "yes", "on"},
        help="Publish cloud ack to esp32/<device_id>/ack",
    )
    return parser.parse_args()


def append_jsonl(path: pathlib.Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as fp:
        fp.write(json.dumps(payload, ensure_ascii=False) + "\n")


def format_event_brief(topic: str, payload: dict[str, Any]) -> str:
    device_id = payload.get("device_id", "--")
    source_id = payload.get("source_id", device_id)
    zone_key = payload.get("zone_key", "--")
    risk_level = payload.get("risk_level", "--")
    reason_text = payload.get("reason_text", "--")
    cloud_review = payload.get("cloud_review") or {}
    priority = cloud_review.get("priority", "--")
    trigger_type = cloud_review.get("trigger_type", "--")
    latency_ms = "--"
    source_ts = payload.get("source_ts", payload.get("ts"))
    try:
        src_ts = int(source_ts)
        now_ms = int(time.time() * 1000)
        if now_ms >= src_ts:
            latency_ms = str(now_ms - src_ts)
    except Exception:
        latency_ms = "--"
    return (
        f"[{iso_now()}] topic={topic} device={device_id} source={source_id} zone={zone_key} risk={risk_level} "
        f"priority={priority} trigger={trigger_type} e2e_ms={latency_ms} reason={reason_text}"
    )


def connect_db(db_path: pathlib.Path) -> sqlite3.Connection:
    db_path.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(str(db_path))
    conn.execute(
        """
        CREATE TABLE IF NOT EXISTS cloud_events (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            event_key TEXT NOT NULL UNIQUE,
            received_at TEXT NOT NULL,
            topic TEXT NOT NULL,
            device_id TEXT,
            source_id TEXT,
            zone_key TEXT,
            source_ts INTEGER,
            event_ts INTEGER,
            risk_level TEXT,
            reason_code INTEGER,
            reason_text TEXT,
            review_needed INTEGER NOT NULL DEFAULT 0,
            priority TEXT,
            route TEXT,
            trigger_type TEXT,
            flow_status TEXT NOT NULL DEFAULT 'pending',
            flow_updated_at TEXT,
            cloud_assessment TEXT,
            cloud_confidence REAL,
            cloud_reason TEXT,
            cloud_action TEXT,
            cloud_feature_summary TEXT,
            cloud_feature_json TEXT,
            cloud_reviewed_at TEXT,
            model_provider TEXT,
            model_name TEXT,
            model_status TEXT,
            model_assessment TEXT,
            model_confidence REAL,
            model_reason TEXT,
            model_action TEXT,
            model_reviewed_at TEXT,
            model_raw_json TEXT,
            payload_json TEXT NOT NULL
        )
        """
    )
    existing_cols = {row[1] for row in conn.execute("PRAGMA table_info(cloud_events)").fetchall()}
    migrations = {
        "cloud_assessment": "ALTER TABLE cloud_events ADD COLUMN cloud_assessment TEXT",
        "cloud_confidence": "ALTER TABLE cloud_events ADD COLUMN cloud_confidence REAL",
        "cloud_reason": "ALTER TABLE cloud_events ADD COLUMN cloud_reason TEXT",
        "cloud_action": "ALTER TABLE cloud_events ADD COLUMN cloud_action TEXT",
        "cloud_feature_summary": "ALTER TABLE cloud_events ADD COLUMN cloud_feature_summary TEXT",
        "cloud_feature_json": "ALTER TABLE cloud_events ADD COLUMN cloud_feature_json TEXT",
        "cloud_reviewed_at": "ALTER TABLE cloud_events ADD COLUMN cloud_reviewed_at TEXT",
        "zone_key": "ALTER TABLE cloud_events ADD COLUMN zone_key TEXT",
        "source_id": "ALTER TABLE cloud_events ADD COLUMN source_id TEXT",
        "model_provider": "ALTER TABLE cloud_events ADD COLUMN model_provider TEXT",
        "model_name": "ALTER TABLE cloud_events ADD COLUMN model_name TEXT",
        "model_status": "ALTER TABLE cloud_events ADD COLUMN model_status TEXT",
        "model_assessment": "ALTER TABLE cloud_events ADD COLUMN model_assessment TEXT",
        "model_confidence": "ALTER TABLE cloud_events ADD COLUMN model_confidence REAL",
        "model_reason": "ALTER TABLE cloud_events ADD COLUMN model_reason TEXT",
        "model_action": "ALTER TABLE cloud_events ADD COLUMN model_action TEXT",
        "model_reviewed_at": "ALTER TABLE cloud_events ADD COLUMN model_reviewed_at TEXT",
        "model_raw_json": "ALTER TABLE cloud_events ADD COLUMN model_raw_json TEXT",
    }
    for col, sql in migrations.items():
        if col not in existing_cols:
            conn.execute(sql)
    conn.execute(
        "CREATE INDEX IF NOT EXISTS idx_cloud_events_device_time ON cloud_events(device_id, source_ts)"
    )
    conn.execute(
        "CREATE INDEX IF NOT EXISTS idx_cloud_events_source_time ON cloud_events(source_id, source_ts)"
    )
    conn.commit()
    return conn


def build_event_key(topic: str, payload: dict[str, Any]) -> str:
    device_id = str(payload.get("device_id", "--"))
    source_id = str(payload.get("source_id") or device_id)
    source_ts = str(payload.get("source_ts", payload.get("ts", "--")))
    reason_code = str(payload.get("reason_code", "--"))
    risk_level = str(payload.get("risk_level", "--"))
    return "|".join([topic, device_id, source_id, source_ts, reason_code, risk_level])


def should_run_real_model(payload: dict[str, Any]) -> bool:
    if not os.getenv("BLE_WIFI_LLM_ENABLE", "").strip():
        return False
    risk_level = str(payload.get("risk_level") or "normal").strip().lower()
    cloud_review = payload.get("cloud_review") or {}
    review_needed = bool(cloud_review.get("review_needed"))
    priority = str(cloud_review.get("priority") or "").strip().lower()
    trigger_type = str(cloud_review.get("trigger_type") or "").strip().lower()

    if risk_level == "high":
        return True
    if review_needed and priority in {"high", "urgent"}:
        return True
    if review_needed and trigger_type in {"ai", "hybrid"}:
        return True
    return False


def _env_int(name: str, default: int, min_value: int | None = None) -> int:
    try:
        value = int(str(os.getenv(name, "")).strip() or default)
    except Exception:
        value = int(default)
    if min_value is not None and value < min_value:
        return min_value
    return value


def _clone_model_review(result: CloudModelReviewResult) -> CloudModelReviewResult:
    return CloudModelReviewResult(
        enabled=result.enabled,
        provider=result.provider,
        model=result.model,
        status=result.status,
        assessment=result.assessment,
        confidence=result.confidence,
        reason=result.reason,
        action=result.action,
        raw_json=result.raw_json,
    )


def _build_model_cache_key(payload: dict[str, Any], review: Any, window_s: int) -> str:
    now_ts = int(time.time())
    source_ts = payload.get("source_ts", payload.get("ts", now_ts))
    try:
        source_ts_int = int(source_ts)
    except Exception:
        source_ts_int = now_ts
    bucket = source_ts_int // window_s
    cloud_review = payload.get("cloud_review") or {}

    key_fields = [
        str(payload.get("device_id", "--")),
        str(payload.get("source_id") or payload.get("device_id") or "--"),
        str(payload.get("zone_key", "--")),
        str(payload.get("risk_level", "--")).strip().lower(),
        str(payload.get("reason_code", "--")),
        str(cloud_review.get("priority", "")).strip().lower(),
        str(cloud_review.get("trigger_type", "")).strip().lower(),
        str(getattr(review, "assessment", "") or ""),
        str(bucket),
    ]
    return "|".join(key_fields)


def _get_cached_model_review(cache_key: str, now_ts: float) -> CloudModelReviewResult | None:
    item = _MODEL_REVIEW_CACHE.get(cache_key)
    if not item:
        return None
    expire_at, cached = item
    if now_ts >= expire_at:
        _MODEL_REVIEW_CACHE.pop(cache_key, None)
        return None
    reused = _clone_model_review(cached)
    if reused.provider and not reused.provider.endswith("_cache"):
        reused.provider = f"{reused.provider}_cache"
    elif not reused.provider:
        reused.provider = "cache"
    return reused


def _save_model_review_cache(cache_key: str, result: CloudModelReviewResult, now_ts: float) -> None:
    ok_ttl_s = _env_int("BLE_WIFI_MODEL_CACHE_TTL_OK_S", 180, min_value=10)
    err_ttl_s = _env_int("BLE_WIFI_MODEL_CACHE_TTL_ERROR_S", 45, min_value=5)
    ttl_s = ok_ttl_s if str(result.status).lower() == "ok" else err_ttl_s
    _MODEL_REVIEW_CACHE[cache_key] = (now_ts + ttl_s, _clone_model_review(result))


def _prune_model_review_cache(now_ts: float) -> None:
    expired_keys = [k for k, (expire_at, _v) in _MODEL_REVIEW_CACHE.items() if now_ts >= expire_at]
    for key in expired_keys:
        _MODEL_REVIEW_CACHE.pop(key, None)


def upsert_event(conn: sqlite3.Connection, topic: str, payload: dict[str, Any]) -> bool:
    cloud_review = payload.get("cloud_review") or {}
    event_key = build_event_key(topic, payload)
    received_at = iso_now()
    review = evaluate_event(conn, payload)
    now_ts = time.time()
    _prune_model_review_cache(now_ts)

    if should_run_real_model(payload):
        cache_window_s = _env_int("BLE_WIFI_MODEL_CACHE_WINDOW_S", 120, min_value=10)
        cache_key = _build_model_cache_key(payload, review, cache_window_s)
        cached_review = _get_cached_model_review(cache_key, now_ts)
        if cached_review is not None:
            model_review = cached_review
        else:
            model_review = run_optional_model_review(payload, review)
            _save_model_review_cache(cache_key, model_review, now_ts)
    else:
        model_review = CloudModelReviewResult(
            enabled=False,
            provider="skipped",
            model=str(os.getenv("BLE_WIFI_LLM_MODEL") or "").strip(),
            status="skipped",
            assessment="model_skipped",
            confidence=None,
            reason="当前事件风险较低，或未达到真实模型复核触发条件。",
            action="继续使用规则复核链路；仅在高风险或重点复核事件触发真实模型。",
            raw_json="{}",
        )

    record = (
        event_key,
        received_at,
        topic,
        payload.get("device_id"),
        payload.get("source_id"),
        payload.get("zone_key"),
        payload.get("source_ts", payload.get("ts")),
        payload.get("event_ts"),
        payload.get("risk_level"),
        payload.get("reason_code"),
        payload.get("reason_text"),
        1 if cloud_review.get("review_needed") else 0,
        cloud_review.get("priority"),
        cloud_review.get("route"),
        cloud_review.get("trigger_type"),
        received_at,
        review.assessment,
        review.confidence,
        review.reason,
        review.action,
        review.feature_summary,
        review.feature_json,
        received_at,
        model_review.provider,
        model_review.model,
        model_review.status,
        model_review.assessment,
        model_review.confidence,
        model_review.reason,
        model_review.action,
        received_at if model_review.status == "ok" else None,
        model_review.raw_json,
        json.dumps(payload, ensure_ascii=False),
    )
    cur = conn.execute(
        """
        INSERT INTO cloud_events (
            event_key, received_at, topic, device_id, source_id, zone_key, source_ts, event_ts,
            risk_level, reason_code, reason_text, review_needed, priority,
            route, trigger_type, flow_updated_at, cloud_assessment,
            cloud_confidence, cloud_reason, cloud_action, cloud_feature_summary,
            cloud_feature_json, cloud_reviewed_at, model_provider, model_name,
            model_status, model_assessment, model_confidence, model_reason,
            model_action, model_reviewed_at, model_raw_json, payload_json
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(event_key) DO UPDATE SET
            received_at=excluded.received_at,
            event_ts=excluded.event_ts,
            source_id=excluded.source_id,
            zone_key=excluded.zone_key,
            risk_level=excluded.risk_level,
            reason_text=excluded.reason_text,
            review_needed=excluded.review_needed,
            priority=excluded.priority,
            route=excluded.route,
            trigger_type=excluded.trigger_type,
            cloud_assessment=excluded.cloud_assessment,
            cloud_confidence=excluded.cloud_confidence,
            cloud_reason=excluded.cloud_reason,
            cloud_action=excluded.cloud_action,
            cloud_feature_summary=excluded.cloud_feature_summary,
            cloud_feature_json=excluded.cloud_feature_json,
            cloud_reviewed_at=excluded.cloud_reviewed_at,
            model_provider=excluded.model_provider,
            model_name=excluded.model_name,
            model_status=excluded.model_status,
            model_assessment=excluded.model_assessment,
            model_confidence=excluded.model_confidence,
            model_reason=excluded.model_reason,
            model_action=excluded.model_action,
            model_reviewed_at=excluded.model_reviewed_at,
            model_raw_json=excluded.model_raw_json,
            payload_json=excluded.payload_json
        """,
        record,
    )
    conn.commit()
    return cur.rowcount > 0


def publish_device_ack(client: mqtt.Client, payload: dict[str, Any]) -> None:
    device_id = str(payload.get("device_id") or "").strip()
    seq_obj = payload.get("seq")
    source_id = str(payload.get("source_id") or "").strip()
    ack_topic = ""
    ack_payload = ""

    if not device_id:
        return
    try:
        seq = int(seq_obj)
    except Exception:
        return

    ack_topic = f"esp32/{device_id}/ack"
    ack_payload = json.dumps({"seq": seq, "source_id": source_id}, ensure_ascii=False)
    result = client.publish(ack_topic, ack_payload, qos=1, retain=False)
    if int(result.rc) == 0:
        print(
            f"[{iso_now()}] ack published topic={ack_topic} source={source_id or '__legacy__'} seq={seq}"
        )
    else:
        print(
            f"[{iso_now()}] ack publish failed rc={result.rc} topic={ack_topic} seq={seq}",
            file=sys.stderr,
        )


def main() -> int:
    args = parse_args()
    output_path = pathlib.Path(args.output)
    db_path = pathlib.Path(args.db)
    conn = connect_db(db_path)
    cloud_event_topic = (args.topic_cloud_event or "").strip()
    ack_source_topic = (args.topic_ack_source or "").strip()
    if args.topic:
        cloud_event_topic = str(args.topic).strip() or cloud_event_topic
    subscribe_topics: list[str] = []
    if ack_source_topic:
        subscribe_topics.append(ack_source_topic)
    if cloud_event_topic and cloud_event_topic not in subscribe_topics:
        subscribe_topics.append(cloud_event_topic)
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
        print(f"[{iso_now()}] MQTT connected broker={current_broker_host}:{args.port}, subscribe topics={subscribe_topics}")
        for topic in subscribe_topics:
            client.subscribe(topic, qos=1)

    def on_disconnect(_client: mqtt.Client, _userdata, disconnect_flags, reason_code, _properties=None):
        if reason_code == 0:
            print(f"[{iso_now()}] MQTT disconnected normally")
            return
        print(
            f"[{iso_now()}] MQTT disconnected, reason={reason_code}, flags={disconnect_flags}",
            file=sys.stderr,
        )

    def on_message(client: mqtt.Client, _userdata, msg: mqtt.MQTTMessage):
        try:
            payload = json.loads(msg.payload.decode("utf-8"))
        except Exception as exc:  # pragma: no cover
            print(f"[{iso_now()}] Invalid payload, topic={msg.topic} error={exc}", file=sys.stderr)
            return

        # Reliable uplink priority: ACK first, then process cloud event payload.
        if args.ack:
            publish_device_ack(client, payload)

        parts = msg.topic.split("/")
        seg = parts[2].strip().lower() if len(parts) >= 3 else ""
        if seg != "cloud_event":
            return

        event_record = {
            "received_at": iso_now(),
            "topic": msg.topic,
            "payload": payload,
        }
        append_jsonl(output_path, event_record)
        upsert_event(conn, msg.topic, payload)
        print(format_event_brief(msg.topic, payload))

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=args.client_id)
    if args.username:
        client.username_pw_set(args.username, args.password)
    client.reconnect_delay_set(min_delay=reconnect_min, max_delay=reconnect_max)
    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    client.on_message = on_message

    print(f"[{iso_now()}] MQTT broker request={args.broker}:{args.port}")
    print(f"[{iso_now()}] SQLite db={db_path}")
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
            print(f"[{iso_now()}] stopping consumer")
            try:
                client.disconnect()
            except Exception:
                pass
            conn.close()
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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
