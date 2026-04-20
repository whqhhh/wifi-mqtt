#!/usr/bin/env python3
"""
Minimal cloud-side rule engine for BLE-WIFI events.
It performs a secondary review on top of device-side AI results.
"""

from __future__ import annotations

import json
import sqlite3
from dataclasses import dataclass
from typing import Any

from cloud_feature_engine import CloudFeatureWindow, extract_features, format_feature_summary


@dataclass
class CloudReviewResult:
    assessment: str
    confidence: float
    reason: str
    action: str
    feature_summary: str
    feature_json: str


WAREHOUSE_ZONES = (
    "cold_a",
    "cold_b",
    "buffer",
    "transit",
)

ZONE_KEY_ALIASES = {
    "cold-room-a": "cold_a",
    "cold-room-b": "cold_b",
    "buffer-area": "buffer",
    "transit-area": "transit",
}


def _normalize_zone_key(zone_key: str) -> str:
    text = str(zone_key or "").strip().lower()
    if not text:
        return ""
    return ZONE_KEY_ALIASES.get(text, text.replace("-", "_"))


def _resolve_entity_id(payload: dict[str, Any]) -> str:
    source_id = str(payload.get("source_id") or "").strip()
    if source_id:
        return source_id
    return str(payload.get("device_id") or "").strip()


def _extract_entity_id_from_payload_json(payload_json: str, fallback_device_id: str = "") -> str:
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


def _get_context_tags(payload: dict[str, Any]) -> set[str]:
    cloud_review = payload.get("cloud_review") or {}
    tags = cloud_review.get("context_tags") or []
    out: set[str] = set()
    for item in tags:
        if isinstance(item, str) and item.strip():
            out.add(item.strip().lower())
    return out


def _recent_similar_count(conn: sqlite3.Connection, entity_id: str, source_ts: int | None) -> int:
    if not entity_id or not source_ts:
        return 0
    rows = conn.execute(
        """
        SELECT device_id, payload_json
        FROM cloud_events
        WHERE source_ts >= ?
        """,
        (max(0, int(source_ts) - 30 * 60 * 1000),),
    ).fetchall()
    count = 0
    for row in rows:
        row_device_id = str(row[0] or "")
        row_payload_json = str(row[1] or "{}")
        row_entity_id = _extract_entity_id_from_payload_json(row_payload_json, row_device_id)
        if row_entity_id == entity_id:
            count += 1
    return count


def _infer_zone_key(device_id: str) -> str:
    if not device_id:
        return "unknown"
    hash_value = 0
    for ch in device_id:
        hash_value = ((hash_value << 5) - hash_value + ord(ch)) & 0xFFFFFFFF
        if hash_value >= 0x80000000:
            hash_value -= 0x100000000
    idx = abs(hash_value) % len(WAREHOUSE_ZONES)
    return WAREHOUSE_ZONES[idx]


def _resolve_zone_key(payload: dict[str, Any], entity_id: str) -> str:
    zone_key = str(payload.get("zone_key") or "").strip()
    if zone_key:
        return _normalize_zone_key(zone_key)
    return _normalize_zone_key(_infer_zone_key(entity_id))


def _recent_zone_correlation(
    conn: sqlite3.Connection,
    entity_id: str,
    source_ts: int | None,
    payload_zone_key: str = "",
    risk_levels: tuple[str, ...] = ("warn", "high"),
    window_ms: int = 20 * 60 * 1000,
) -> tuple[int, int, str]:
    zone_key = _normalize_zone_key(payload_zone_key or _infer_zone_key(entity_id))
    if zone_key == "unknown" or not source_ts:
        return 0, 0, zone_key

    rows = conn.execute(
        """
        SELECT device_id, risk_level, zone_key, payload_json
        FROM cloud_events
        WHERE source_ts >= ?
        """,
        (max(0, int(source_ts) - window_ms),),
    ).fetchall()

    matched_devices: set[str] = set()
    matched_events = 0
    allowed_risk = {item.lower() for item in risk_levels}
    for row in rows:
        other_device_id = str(row[0] or "")
        other_risk = str(row[1] or "").lower()
        other_zone_key = str(row[2] or "").strip()
        other_payload_json = str(row[3] or "{}")
        other_entity_id = _extract_entity_id_from_payload_json(other_payload_json, other_device_id)
        if not other_entity_id or other_entity_id == entity_id:
            continue
        if other_risk not in allowed_risk:
            continue
        if not other_zone_key:
            other_zone_key = _normalize_zone_key(_infer_zone_key(other_entity_id))
        else:
            other_zone_key = _normalize_zone_key(other_zone_key)
        if other_zone_key != zone_key:
            continue
        matched_devices.add(other_entity_id)
        matched_events += 1
    return len(matched_devices), matched_events, zone_key


def evaluate_event(conn: sqlite3.Connection, payload: dict[str, Any]) -> CloudReviewResult:
    entity_id = _resolve_entity_id(payload)
    risk_level = str(payload.get("risk_level") or "normal").lower()
    reason_text = str(payload.get("reason_text") or "--")
    source_ts = payload.get("source_ts", payload.get("ts"))
    zone_key = _resolve_zone_key(payload, entity_id)
    tags = _get_context_tags(payload)
    recent_count = _recent_similar_count(conn, entity_id, int(source_ts) if source_ts else None)
    features = extract_features(conn, payload, zone_key)
    feature_summary = format_feature_summary(features)
    zone_device_count, zone_event_count, zone_key = _recent_zone_correlation(
        conn,
        entity_id,
        int(source_ts) if source_ts else None,
        payload_zone_key=zone_key,
    )

    temp_related = any(tag.startswith("temp_") for tag in tags)
    hum_related = any(tag.startswith("hum_") for tag in tags)
    door_related = any(tag.startswith("door_") for tag in tags)
    persistent = "temp_persist" in tags or "hum_persist" in tags
    temp_fast_rise = (features.temp_slope_c_per_min or 0.0) >= 0.35
    hum_fast_rise = (features.hum_slope_rh_per_min or 0.0) >= 1.2
    repeated_door_open = (features.door_open_ratio or 0.0) >= 0.35
    unstable_env = ((features.temp_span or 0.0) >= 1.2) or ((features.hum_span or 0.0) >= 6.0)
    temp_vs_zone_abs = abs(features.temp_vs_zone_avg_c) if features.temp_vs_zone_avg_c is not None else 0.0
    hum_vs_zone_abs = abs(features.hum_vs_zone_avg_rh) if features.hum_vs_zone_avg_rh is not None else 0.0
    temp_long_rise = (features.temp_long_slope_c_per_min or 0.0) >= 0.08
    hum_long_rise = (features.hum_long_slope_rh_per_min or 0.0) >= 0.25
    zone_baseline_shift = temp_vs_zone_abs >= 0.8 or hum_vs_zone_abs >= 4.0
    long_horizon_drift = (temp_long_rise and (features.temp_span or 0.0) >= 0.8) or (
        hum_long_rise and (features.hum_span or 0.0) >= 3.5
    )
    cross_zone_long_ready = (
        features.cross_zone_peer_zone_count >= 1
        and features.long_zone_event_count >= 18
    )
    cross_zone_temp_gradient = (features.cross_zone_temp_delta_c or 0.0) >= 1.4
    cross_zone_hum_gradient = (features.cross_zone_hum_delta_rh or 0.0) >= 7.0
    cross_zone_multi_abnormal = (
        features.cross_zone_abnormal_zone_count >= 2
        or features.cross_zone_high_zone_count >= 2
    )
    cross_zone_peer_pressure = (features.cross_zone_peer_abnormal_ratio or 0.0) >= 0.20
    cross_zone_current_pressure = (features.cross_zone_current_abnormal_ratio or 0.0) >= 0.20

    if (
        risk_level in {"warn", "high"}
        and cross_zone_long_ready
        and (cross_zone_multi_abnormal or (cross_zone_peer_pressure and cross_zone_current_pressure))
        and (cross_zone_temp_gradient or cross_zone_hum_gradient)
    ):
        return CloudReviewResult(
            assessment="cross_zone_long_window_linkage",
            confidence=0.90 if risk_level == "high" else 0.84,
            reason=(
                "Long-window analysis shows multi-zone correlated abnormality and clear inter-zone gradient, "
                "which indicates a system-level linkage risk instead of a single-point disturbance. "
                f"Features: {feature_summary}."
            ),
            action=(
                "Prioritize checking shared refrigeration chain, defrost schedule, and airflow organization "
                "between zones before handling isolated device calibration."
            ),
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )

    if zone_device_count >= 2 and risk_level == "high":
        return CloudReviewResult(
            assessment="zone_wide_environment_issue",
            confidence=0.92,
            reason=(
                f"At least {zone_device_count} other devices in zone {zone_key} "
                f"reported warn/high events within the recent window. Features: {feature_summary}."
            ),
            action="Inspect the zone-level refrigeration, airflow, and door isolation immediately.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if (
        risk_level in {"warn", "high"}
        and zone_baseline_shift
        and features.long_device_event_count >= 6
        and features.long_zone_event_count >= 12
    ):
        return CloudReviewResult(
            assessment="zone_baseline_deviation",
            confidence=0.87,
            reason=(
                "Device-level readings show a sustained deviation from zone baseline in the long window. "
                f"Features: {feature_summary}."
            ),
            action=(
                "Verify probe installation position and nearby airflow blockage, then cross-check "
                "with adjacent sensors in the same zone."
            ),
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if (
        risk_level in {"warn", "high"}
        and long_horizon_drift
        and features.long_device_event_count >= 6
        and not repeated_door_open
    ):
        return CloudReviewResult(
            assessment="long_horizon_drift_risk",
            confidence=0.83,
            reason=(
                "Long-window trend indicates continuous drift risk instead of a short transient disturbance. "
                f"Features: {feature_summary}."
            ),
            action="Inspect refrigeration stability and calibrate sensor offset if needed.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if repeated_door_open and (temp_fast_rise or hum_fast_rise):
        return CloudReviewResult(
            assessment="operation_driven_environment_fluctuation",
            confidence=0.86,
            reason=(
                "Recent window shows frequent door-open context together with rapid environmental rise; "
                f"Features: {feature_summary}."
            ),
            action="Prioritize checking loading rhythm, door opening duration, and strip-curtain isolation.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if unstable_env and persistent and risk_level in {"warn", "high"}:
        return CloudReviewResult(
            assessment="unstable_zone_environment",
            confidence=0.84,
            reason=(
                "The recent window shows persistent abnormality with obvious environmental fluctuation; "
                f"Features: {feature_summary}."
            ),
            action="Check cold-air circulation, cargo stacking blockage, and local hot-spot positions.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if zone_device_count >= 1 and (temp_related or hum_related) and risk_level in {"warn", "high"}:
        return CloudReviewResult(
            assessment="multi_device_correlated_abnormal",
            confidence=0.85,
            reason=(
                f"Recent correlated abnormal events were also found in zone {zone_key}; "
                f"matched devices={zone_device_count}, matched events={zone_event_count}. "
                f"Features: {feature_summary}."
            ),
            action="Compare nearby sensors and decide whether this is a local device issue or an area-wide fluctuation.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if risk_level == "high" and persistent and not door_related and recent_count >= 2:
        return CloudReviewResult(
            assessment="suspected_equipment_issue",
            confidence=0.88,
            reason=(
                "The same device shows repeated persistent abnormal events without door-related disturbance. "
                f"Features: {feature_summary}."
            ),
            action="Inspect refrigeration and sensor installation first.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if door_related and risk_level in {"warn", "high"}:
        return CloudReviewResult(
            assessment="suspected_operation_disturbance",
            confidence=0.74,
            reason=(
                "Door-related context exists, so the event may be related to loading or door opening activity. "
                f"Features: {feature_summary}."
            ),
            action="Check loading operation records and door opening duration.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if temp_related and hum_related:
        return CloudReviewResult(
            assessment="environment_joint_abnormal",
            confidence=0.81,
            reason=f"Temperature and humidity are both abnormal in the same event. Features: {feature_summary}.",
            action="Check cooling capacity, airflow path, and package sealing together.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    if risk_level == "high":
        return CloudReviewResult(
            assessment="manual_immediate_check",
            confidence=0.78,
            reason=f"High risk event confirmed by cloud-side secondary rules. Features: {feature_summary}.",
            action="Send a manual inspection task immediately.",
            feature_summary=feature_summary,
            feature_json=features.to_json(),
        )
    return CloudReviewResult(
        assessment="continue_observation",
        confidence=0.60,
        reason=f"Cloud-side rules suggest continued observation. Device reason: {reason_text}. Features: {feature_summary}.",
        action="Keep monitoring and escalate if repeated events continue.",
        feature_summary=feature_summary,
        feature_json=features.to_json(),
    )
