#!/usr/bin/env python3
"""
Cloud-side feature extraction for BLE-WIFI cold-chain events.
Builds a short rolling-window context from recent records in SQLite.
"""

from __future__ import annotations

import json
import sqlite3
from dataclasses import asdict, dataclass
from typing import Any

ZONE_KEY_ALIASES = {
    "cold-room-a": "cold_a",
    "cold-room-b": "cold_b",
    "buffer-area": "buffer",
    "transit-area": "transit",
}


@dataclass
class CloudFeatureWindow:
    device_event_count: int
    zone_event_count: int
    zone_device_count: int
    long_device_event_count: int
    long_zone_event_count: int
    temp_avg: float | None
    temp_min: float | None
    temp_max: float | None
    temp_span: float | None
    hum_avg: float | None
    hum_min: float | None
    hum_max: float | None
    hum_span: float | None
    door_open_ratio: float | None
    latest_gap_ms: int | None
    temp_slope_c_per_min: float | None
    hum_slope_rh_per_min: float | None
    temp_long_slope_c_per_min: float | None
    hum_long_slope_rh_per_min: float | None
    zone_temp_avg: float | None
    zone_hum_avg: float | None
    temp_vs_zone_avg_c: float | None
    hum_vs_zone_avg_rh: float | None
    battery_drop_mv: int | None
    cross_zone_active_zone_count: int
    cross_zone_peer_zone_count: int
    cross_zone_temp_delta_c: float | None
    cross_zone_hum_delta_rh: float | None
    cross_zone_abnormal_zone_count: int
    cross_zone_high_zone_count: int
    cross_zone_peer_abnormal_ratio: float | None
    cross_zone_current_abnormal_ratio: float | None

    def to_json(self) -> str:
        return json.dumps(asdict(self), ensure_ascii=False)


def _safe_float(value: Any) -> float | None:
    try:
        if value is None:
            return None
        return float(value)
    except Exception:
        return None


def _safe_int(value: Any) -> int | None:
    try:
        if value is None:
            return None
        return int(value)
    except Exception:
        return None


def _extract_metric(payload_json: str, key: str) -> Any:
    try:
        obj = json.loads(payload_json)
    except Exception:
        return None
    metrics = obj.get("metrics") or {}
    if key in metrics:
        return metrics.get(key)
    return obj.get(key)


def _extract_source_id(payload_json: str, fallback_device_id: str = "") -> str:
    try:
        obj = json.loads(payload_json)
    except Exception:
        obj = {}
    source_id = str(obj.get("source_id") or "").strip()
    if source_id:
        return source_id
    payload_device_id = str(obj.get("device_id") or "").strip()
    if payload_device_id:
        return payload_device_id
    return str(fallback_device_id or "").strip()


def _extract_risk_level(payload_json: str) -> str:
    try:
        obj = json.loads(payload_json)
    except Exception:
        return "normal"
    level = str(obj.get("risk_level") or "").strip().lower()
    if not level:
        ai_obj = obj.get("ai") or {}
        if isinstance(ai_obj, dict):
            level = str(ai_obj.get("risk_level") or ai_obj.get("level") or "").strip().lower()
    if level not in {"normal", "warn", "high"}:
        return "normal"
    return level


def _normalize_zone_key(zone_key: str) -> str:
    text = str(zone_key or "").strip().lower()
    if not text:
        return ""
    return ZONE_KEY_ALIASES.get(text, text.replace("-", "_"))


def _calc_avg(values: list[float]) -> float | None:
    if not values:
        return None
    return sum(values) / len(values)


def _calc_span(values: list[float]) -> float | None:
    if not values:
        return None
    return max(values) - min(values)


def _calc_slope(values: list[tuple[int, float]]) -> float | None:
    if len(values) < 2:
        return None
    start_ts, start_val = values[0]
    end_ts, end_val = values[-1]
    delta_ms = end_ts - start_ts
    if delta_ms <= 0:
        return None
    return (end_val - start_val) / (delta_ms / 60000.0)


def extract_features(
    conn: sqlite3.Connection,
    payload: dict[str, Any],
    zone_key: str,
    short_window_ms: int = 30 * 60 * 1000,
    long_window_ms: int = 6 * 60 * 60 * 1000,
    max_rows_short: int = 24,
    max_rows_long: int = 360,
) -> CloudFeatureWindow:
    device_id = str(payload.get("device_id") or "")
    source_id = str(payload.get("source_id") or "").strip()
    entity_id = source_id or device_id
    source_ts = _safe_int(payload.get("source_ts", payload.get("ts")))
    normalized_zone_key = _normalize_zone_key(zone_key)
    if not entity_id or not source_ts:
        return CloudFeatureWindow(
            0, 0, 0, 0, 0,
            None, None, None, None, None, None, None, None, None,
            None, None, None, None, None, None, None, None,
            None, 0, 0, None, None, 0, 0, None, None,
        )

    rows_short = conn.execute(
        """
        SELECT device_id, zone_key, source_ts, payload_json
        FROM cloud_events
        WHERE source_ts >= ?
        ORDER BY source_ts DESC
        LIMIT ?
        """,
        (max(0, source_ts - short_window_ms), max_rows_short),
    ).fetchall()
    rows_short.reverse()
    rows_long = conn.execute(
        """
        SELECT device_id, zone_key, source_ts, payload_json
        FROM cloud_events
        WHERE source_ts >= ?
        ORDER BY source_ts DESC
        LIMIT ?
        """,
        (max(0, source_ts - long_window_ms), max_rows_long),
    ).fetchall()
    rows_long.reverse()

    device_rows: list[tuple[int, str]] = []
    zone_rows: list[tuple[str, int, str]] = []
    long_device_rows: list[tuple[int, str]] = []
    long_zone_rows: list[tuple[str, int, str]] = []
    temp_points: list[tuple[int, float]] = []
    hum_points: list[tuple[int, float]] = []
    long_temp_points: list[tuple[int, float]] = []
    long_hum_points: list[tuple[int, float]] = []
    batt_points: list[tuple[int, int]] = []
    door_states: list[int] = []
    zone_devices: set[str] = set()
    long_zone_temp_values: list[float] = []
    long_zone_hum_values: list[float] = []
    zone_temp_values_by_zone: dict[str, list[float]] = {}
    zone_hum_values_by_zone: dict[str, list[float]] = {}
    zone_total_count: dict[str, int] = {}
    zone_abnormal_count: dict[str, int] = {}
    zone_high_count: dict[str, int] = {}

    for row in rows_short:
        row_device_id = str(row[0] or "")
        row_zone_key = _normalize_zone_key(str(row[1] or "").strip() or zone_key)
        row_source_ts = _safe_int(row[2])
        row_payload_json = str(row[3] or "{}")
        row_entity_id = _extract_source_id(row_payload_json, row_device_id)
        if row_source_ts is None:
            continue

        if row_zone_key == normalized_zone_key:
            zone_rows.append((row_entity_id, row_source_ts, row_payload_json))
            if row_entity_id:
                zone_devices.add(row_entity_id)

        if row_entity_id != entity_id:
            continue

        device_rows.append((row_source_ts, row_payload_json))

        temp = _safe_float(_extract_metric(row_payload_json, "temp"))
        hum = _safe_float(_extract_metric(row_payload_json, "hum"))
        batt_mv = _safe_int(_extract_metric(row_payload_json, "batt_mv"))
        door = _safe_int(_extract_metric(row_payload_json, "door"))

        if temp is not None:
            temp_points.append((row_source_ts, temp))
        if hum is not None:
            hum_points.append((row_source_ts, hum))
        if batt_mv is not None:
            batt_points.append((row_source_ts, batt_mv))
        if door is not None:
            door_states.append(1 if door else 0)

    for row in rows_long:
        row_device_id = str(row[0] or "")
        row_zone_key = _normalize_zone_key(str(row[1] or "").strip() or zone_key)
        row_source_ts = _safe_int(row[2])
        row_payload_json = str(row[3] or "{}")
        row_entity_id = _extract_source_id(row_payload_json, row_device_id)
        if row_source_ts is None:
            continue

        if row_zone_key:
            zone_total_count[row_zone_key] = zone_total_count.get(row_zone_key, 0) + 1
            row_risk_level = _extract_risk_level(row_payload_json)
            if row_risk_level in {"warn", "high"}:
                zone_abnormal_count[row_zone_key] = zone_abnormal_count.get(row_zone_key, 0) + 1
            if row_risk_level == "high":
                zone_high_count[row_zone_key] = zone_high_count.get(row_zone_key, 0) + 1
            zone_temp = _safe_float(_extract_metric(row_payload_json, "temp"))
            zone_hum = _safe_float(_extract_metric(row_payload_json, "hum"))
            if zone_temp is not None:
                zone_temp_values_by_zone.setdefault(row_zone_key, []).append(zone_temp)
            if zone_hum is not None:
                zone_hum_values_by_zone.setdefault(row_zone_key, []).append(zone_hum)

        if row_zone_key == normalized_zone_key:
            long_zone_rows.append((row_entity_id, row_source_ts, row_payload_json))
            zone_temp = _safe_float(_extract_metric(row_payload_json, "temp"))
            zone_hum = _safe_float(_extract_metric(row_payload_json, "hum"))
            if zone_temp is not None:
                long_zone_temp_values.append(zone_temp)
            if zone_hum is not None:
                long_zone_hum_values.append(zone_hum)

        if row_entity_id != entity_id:
            continue
        long_device_rows.append((row_source_ts, row_payload_json))
        temp = _safe_float(_extract_metric(row_payload_json, "temp"))
        hum = _safe_float(_extract_metric(row_payload_json, "hum"))
        if temp is not None:
            long_temp_points.append((row_source_ts, temp))
        if hum is not None:
            long_hum_points.append((row_source_ts, hum))

    temp_values = [item[1] for item in temp_points]
    hum_values = [item[1] for item in hum_points]
    zone_temp_avg = _calc_avg(long_zone_temp_values)
    zone_hum_avg = _calc_avg(long_zone_hum_values)
    temp_avg = _calc_avg(temp_values)
    hum_avg = _calc_avg(hum_values)
    battery_drop_mv = None
    if len(batt_points) >= 2:
        battery_drop_mv = batt_points[0][1] - batt_points[-1][1]

    latest_gap_ms = None
    if len(device_rows) >= 2:
        latest_gap_ms = device_rows[-1][0] - device_rows[-2][0]

    zone_temp_avgs = [_calc_avg(values) for values in zone_temp_values_by_zone.values() if values]
    zone_hum_avgs = [_calc_avg(values) for values in zone_hum_values_by_zone.values() if values]
    zone_temp_avgs = [value for value in zone_temp_avgs if value is not None]
    zone_hum_avgs = [value for value in zone_hum_avgs if value is not None]
    cross_zone_temp_delta_c = (max(zone_temp_avgs) - min(zone_temp_avgs)) if len(zone_temp_avgs) >= 2 else None
    cross_zone_hum_delta_rh = (max(zone_hum_avgs) - min(zone_hum_avgs)) if len(zone_hum_avgs) >= 2 else None

    active_zone_keys = [zone for zone, total in zone_total_count.items() if zone and total > 0]
    cross_zone_active_zone_count = len(active_zone_keys)
    if normalized_zone_key and normalized_zone_key in active_zone_keys:
        cross_zone_peer_zone_count = max(0, cross_zone_active_zone_count - 1)
    else:
        cross_zone_peer_zone_count = cross_zone_active_zone_count

    cross_zone_abnormal_zone_count = 0
    cross_zone_high_zone_count = 0
    for zone in active_zone_keys:
        total = zone_total_count.get(zone, 0)
        if total < 3:
            continue
        abnormal_ratio = zone_abnormal_count.get(zone, 0) / float(total)
        high_ratio = zone_high_count.get(zone, 0) / float(total)
        if abnormal_ratio >= 0.25:
            cross_zone_abnormal_zone_count += 1
        if high_ratio >= 0.10:
            cross_zone_high_zone_count += 1

    current_total = zone_total_count.get(normalized_zone_key, 0)
    current_abnormal = zone_abnormal_count.get(normalized_zone_key, 0)
    cross_zone_current_abnormal_ratio = (
        (current_abnormal / float(current_total)) if current_total > 0 else None
    )
    peer_total = 0
    peer_abnormal = 0
    for zone, total in zone_total_count.items():
        if not zone or zone == normalized_zone_key:
            continue
        peer_total += total
        peer_abnormal += zone_abnormal_count.get(zone, 0)
    cross_zone_peer_abnormal_ratio = (peer_abnormal / float(peer_total)) if peer_total > 0 else None

    return CloudFeatureWindow(
        device_event_count=len(device_rows),
        zone_event_count=len(zone_rows),
        zone_device_count=len(zone_devices),
        long_device_event_count=len(long_device_rows),
        long_zone_event_count=len(long_zone_rows),
        temp_avg=temp_avg,
        temp_min=min(temp_values) if temp_values else None,
        temp_max=max(temp_values) if temp_values else None,
        temp_span=_calc_span(temp_values),
        hum_avg=hum_avg,
        hum_min=min(hum_values) if hum_values else None,
        hum_max=max(hum_values) if hum_values else None,
        hum_span=_calc_span(hum_values),
        door_open_ratio=((sum(door_states) / len(door_states)) if door_states else None),
        latest_gap_ms=latest_gap_ms,
        temp_slope_c_per_min=_calc_slope(temp_points),
        hum_slope_rh_per_min=_calc_slope(hum_points),
        temp_long_slope_c_per_min=_calc_slope(long_temp_points),
        hum_long_slope_rh_per_min=_calc_slope(long_hum_points),
        zone_temp_avg=zone_temp_avg,
        zone_hum_avg=zone_hum_avg,
        temp_vs_zone_avg_c=((temp_avg - zone_temp_avg) if (temp_avg is not None and zone_temp_avg is not None) else None),
        hum_vs_zone_avg_rh=((hum_avg - zone_hum_avg) if (hum_avg is not None and zone_hum_avg is not None) else None),
        battery_drop_mv=battery_drop_mv,
        cross_zone_active_zone_count=cross_zone_active_zone_count,
        cross_zone_peer_zone_count=cross_zone_peer_zone_count,
        cross_zone_temp_delta_c=cross_zone_temp_delta_c,
        cross_zone_hum_delta_rh=cross_zone_hum_delta_rh,
        cross_zone_abnormal_zone_count=cross_zone_abnormal_zone_count,
        cross_zone_high_zone_count=cross_zone_high_zone_count,
        cross_zone_peer_abnormal_ratio=cross_zone_peer_abnormal_ratio,
        cross_zone_current_abnormal_ratio=cross_zone_current_abnormal_ratio,
    )


def format_feature_summary(features: CloudFeatureWindow) -> str:
    parts: list[str] = []
    if features.device_event_count:
        parts.append(f"device_window={features.device_event_count}")
    if features.zone_device_count:
        parts.append(f"zone_devices={features.zone_device_count}")
    if features.long_device_event_count:
        parts.append(f"device_window_long={features.long_device_event_count}")
    if features.long_zone_event_count:
        parts.append(f"zone_window_long={features.long_zone_event_count}")
    if features.temp_span is not None:
        parts.append(f"temp_span={features.temp_span:.2f}C")
    if features.hum_span is not None:
        parts.append(f"hum_span={features.hum_span:.2f}%RH")
    if features.door_open_ratio is not None:
        parts.append(f"door_open_ratio={features.door_open_ratio:.2f}")
    if features.temp_slope_c_per_min is not None:
        parts.append(f"temp_slope={features.temp_slope_c_per_min:.2f}C/min")
    if features.hum_slope_rh_per_min is not None:
        parts.append(f"hum_slope={features.hum_slope_rh_per_min:.2f}%RH/min")
    if features.temp_long_slope_c_per_min is not None:
        parts.append(f"temp_long_slope={features.temp_long_slope_c_per_min:.2f}C/min")
    if features.hum_long_slope_rh_per_min is not None:
        parts.append(f"hum_long_slope={features.hum_long_slope_rh_per_min:.2f}%RH/min")
    if features.temp_vs_zone_avg_c is not None:
        parts.append(f"temp_vs_zone={features.temp_vs_zone_avg_c:.2f}C")
    if features.hum_vs_zone_avg_rh is not None:
        parts.append(f"hum_vs_zone={features.hum_vs_zone_avg_rh:.2f}%RH")
    if features.zone_temp_avg is not None:
        parts.append(f"zone_temp_avg={features.zone_temp_avg:.2f}C")
    if features.zone_hum_avg is not None:
        parts.append(f"zone_hum_avg={features.zone_hum_avg:.2f}%RH")
    if features.battery_drop_mv is not None:
        parts.append(f"batt_drop={features.battery_drop_mv}mV")
    if features.cross_zone_active_zone_count:
        parts.append(f"cross_zone_active={features.cross_zone_active_zone_count}")
    if features.cross_zone_peer_zone_count:
        parts.append(f"cross_zone_peer={features.cross_zone_peer_zone_count}")
    if features.cross_zone_temp_delta_c is not None:
        parts.append(f"cross_zone_temp_delta={features.cross_zone_temp_delta_c:.2f}C")
    if features.cross_zone_hum_delta_rh is not None:
        parts.append(f"cross_zone_hum_delta={features.cross_zone_hum_delta_rh:.2f}%RH")
    if features.cross_zone_abnormal_zone_count:
        parts.append(f"cross_zone_abn_zones={features.cross_zone_abnormal_zone_count}")
    if features.cross_zone_high_zone_count:
        parts.append(f"cross_zone_high_zones={features.cross_zone_high_zone_count}")
    if features.cross_zone_peer_abnormal_ratio is not None:
        parts.append(f"cross_zone_peer_abn_ratio={features.cross_zone_peer_abnormal_ratio:.2f}")
    if features.cross_zone_current_abnormal_ratio is not None:
        parts.append(f"cross_zone_current_abn_ratio={features.cross_zone_current_abnormal_ratio:.2f}")
    return ", ".join(parts) if parts else "--"
