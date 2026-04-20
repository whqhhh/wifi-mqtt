#!/usr/bin/env python3
"""
Standalone connectivity test for the optional cloud model bridge.
It does not require MQTT traffic.
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
from dataclasses import dataclass
from typing import Any

from cloud_model_bridge import run_optional_model_review


@dataclass
class DummyRuleReview:
    assessment: str
    confidence: float
    reason: str
    action: str
    feature_summary: str


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="BLE-WIFI real-model connectivity test")
    parser.add_argument(
        "--env-bat",
        default=str(base_dir / "model_env.local.bat"),
        help="Path to local model environment batch file",
    )
    parser.add_argument(
        "--skip-env-bat",
        action="store_true",
        help="Do not load variables from the batch file",
    )
    return parser.parse_args()


def load_env_from_bat(path: pathlib.Path) -> dict[str, str]:
    if not path.exists():
        return {}
    env_map: dict[str, str] = {}
    for raw_line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw_line.strip()
        if not line.lower().startswith("set "):
            continue
        body = line[4:].strip()
        if body.startswith('"') and body.endswith('"'):
            body = body[1:-1]
        if "=" not in body:
            continue
        key, value = body.split("=", 1)
        if not key.startswith("BLE_WIFI_LLM_"):
            continue
        env_map[key.strip()] = value.strip()
    return env_map


def main() -> int:
    args = parse_args()
    env_bat = pathlib.Path(args.env_bat)
    if not args.skip_env_bat:
        for key, value in load_env_from_bat(env_bat).items():
            os.environ[key] = value

    payload: dict[str, Any] = {
        "device_id": "ESP_TEST_GATEWAY",
        "source_id": "SRC_TEST_COLD_B_01",
        "zone_key": "cold_b",
        "source_ts": 1775808000000,
        "risk_level": "high",
        "reason_code": 127,
        "reason_text": "温度持续偏高，湿度偏高，且出现门磁开启上下文",
        "metrics": {
            "temp": 9.2,
            "hum": 86.5,
            "batt_mv": 3860,
            "door": 1,
        },
    }
    review = DummyRuleReview(
        assessment="zone_wide_environment_issue",
        confidence=0.91,
        reason="同区域多设备出现异常，规则判断更像区域环境问题。",
        action="优先检查制冷链路和门区隔离。",
        feature_summary="device_window=8, zone_devices=2, temp_span=1.6C, hum_span=7.8%RH",
    )
    result = run_optional_model_review(payload, review)
    print("Model bridge test result:")
    print(json.dumps({
        "provider": result.provider,
        "model": result.model,
        "status": result.status,
        "assessment": result.assessment,
        "confidence": result.confidence,
        "reason": result.reason,
        "action": result.action,
    }, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
