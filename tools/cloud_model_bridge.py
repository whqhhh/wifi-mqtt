#!/usr/bin/env python3
"""
Optional cloud-model bridge for BLE-WIFI cloud review.

This module does not replace the current rule engine.
It adds a pluggable second-stage model review layer.
"""

from __future__ import annotations

import json
import os
import socket
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from typing import Any


@dataclass
class CloudModelReviewResult:
    enabled: bool
    provider: str
    model: str
    status: str
    assessment: str
    confidence: float | None
    reason: str
    action: str
    raw_json: str


def _env_flag(name: str, default: str = "0") -> bool:
    value = str(os.getenv(name, default) or "").strip().lower()
    return value in {"1", "true", "yes", "on"}


def _env_float(name: str, default: float) -> float:
    try:
        return float(str(os.getenv(name, "")).strip() or default)
    except Exception:
        return float(default)


def _env_int(name: str, default: int) -> int:
    try:
        return int(str(os.getenv(name, "")).strip() or default)
    except Exception:
        return int(default)


def _build_context_payload(payload: dict[str, Any], review: Any) -> dict[str, Any]:
    return {
        "device_id": payload.get("device_id"),
        "source_id": payload.get("source_id"),
        "zone_key": payload.get("zone_key"),
        "source_ts": payload.get("source_ts", payload.get("ts")),
        "risk_level": payload.get("risk_level"),
        "reason_code": payload.get("reason_code"),
        "reason_text": payload.get("reason_text"),
        "metrics": payload.get("metrics", {}),
        "cloud_review": {
            "assessment": getattr(review, "assessment", ""),
            "confidence": getattr(review, "confidence", None),
            "reason": getattr(review, "reason", ""),
            "action": getattr(review, "action", ""),
            "feature_summary": getattr(review, "feature_summary", ""),
        },
    }


def _parse_embedded_json(text: str) -> dict[str, Any]:
    body = str(text or "").strip()
    if not body:
        return {}
    start = body.find("{")
    end = body.rfind("}")
    if start < 0 or end < start:
        return {}
    try:
        return json.loads(body[start : end + 1])
    except Exception:
        return {}


def _normalize_assessment(value: str) -> str:
    text = str(value or "").strip()
    if not text:
        return "model_unavailable"
    return text


def _normalize_result(
    provider: str,
    model: str,
    status: str,
    obj: dict[str, Any],
    raw_obj: dict[str, Any] | None = None,
) -> CloudModelReviewResult:
    assessment = _normalize_assessment(obj.get("assessment"))
    reason = str(obj.get("reason") or "").strip() or "模型未返回有效中文说明。"
    action = str(obj.get("action") or "").strip() or "保持当前规则链路，等待人工复核。"
    confidence = obj.get("confidence")
    try:
        confidence = None if confidence is None else float(confidence)
    except Exception:
        confidence = None
    return CloudModelReviewResult(
        enabled=status == "ok",
        provider=provider,
        model=model,
        status=status,
        assessment=assessment,
        confidence=confidence,
        reason=reason,
        action=action,
        raw_json=json.dumps(raw_obj if raw_obj is not None else obj, ensure_ascii=False),
    )


def _mock_review(payload: dict[str, Any], review: Any) -> CloudModelReviewResult:
    reason_text = str(payload.get("reason_text") or "--")
    risk_level = str(payload.get("risk_level") or "normal").lower()
    feature_summary = str(getattr(review, "feature_summary", "") or "--")

    if risk_level == "high":
        assessment = "manual_review_required"
        confidence = 0.82
        action = "优先人工复核，并检查同区域设备与制冷链路。"
    elif risk_level == "warn":
        assessment = "observe_with_context"
        confidence = 0.68
        action = "继续观察下一时间窗，并结合区域上下文复核。"
    else:
        assessment = "edge_rule_sufficient"
        confidence = 0.58
        action = "当前保持端侧监测即可。"

    return CloudModelReviewResult(
        enabled=True,
        provider="mock",
        model="mock-review-v1",
        status="ok",
        assessment=assessment,
        confidence=confidence,
        reason=f"模拟模型基于风险等级与规则特征给出解释。设备侧原因：{reason_text}；特征摘要：{feature_summary}",
        action=action,
        raw_json=json.dumps(
            {
                "assessment": assessment,
                "confidence": confidence,
                "reason": reason_text,
                "feature_summary": feature_summary,
            },
            ensure_ascii=False,
        ),
    )


def _build_request_obj(payload: dict[str, Any], review: Any, model: str) -> dict[str, Any]:
    context_payload = _build_context_payload(payload, review)
    return {
        "model": model,
        "temperature": _env_float("BLE_WIFI_LLM_TEMPERATURE", 0.1),
        "messages": [
            {
                "role": "system",
                "content": (
                    "你是仓储冷链监测复核助手。"
                    "你必须只输出 JSON，不要输出额外解释。"
                    "输出字段只允许 assessment、confidence、reason、action。"
                    "reason 和 action 必须使用简体中文。"
                    "assessment 请使用英文蛇形标识，例如 zone_wide_environment_issue、"
                    "manual_review_required、observe_with_context、edge_rule_sufficient。"
                    "confidence 输出 0 到 1 的数字。"
                    "如果信息不足，也要给出中文 reason 和中文 action。"
                ),
            },
            {
                "role": "user",
                "content": json.dumps(context_payload, ensure_ascii=False),
            },
        ],
        "response_format": {"type": "json_object"},
    }


def _perform_http_request(endpoint: str, api_key: str, request_obj: dict[str, Any], timeout_s: float) -> str:
    data = json.dumps(request_obj, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(
        endpoint,
        data=data,
        method="POST",
        headers={
            "Content-Type": "application/json",
            "Authorization": f"Bearer {api_key}",
        },
    )
    with urllib.request.urlopen(req, timeout=timeout_s) as resp:
        return resp.read().decode("utf-8")


def _openai_compatible_review(payload: dict[str, Any], review: Any) -> CloudModelReviewResult:
    base_url = str(os.getenv("BLE_WIFI_LLM_BASE_URL") or "").strip()
    api_key = str(os.getenv("BLE_WIFI_LLM_API_KEY") or "").strip()
    model = str(os.getenv("BLE_WIFI_LLM_MODEL") or "").strip() or "unset-model"

    if not base_url or not api_key:
        return CloudModelReviewResult(
            enabled=False,
            provider="openai_compatible",
            model=model,
            status="disabled",
            assessment="model_disabled",
            confidence=None,
            reason="未配置 BLE_WIFI_LLM_BASE_URL 或 BLE_WIFI_LLM_API_KEY。",
            action="先保留规则链路；完成云端模型接口配置后再启用。",
            raw_json="{}",
        )

    endpoint = base_url.rstrip("/") + "/chat/completions"
    request_obj = _build_request_obj(payload, review, model)
    timeout_s = _env_float("BLE_WIFI_LLM_TIMEOUT_S", 20.0)
    retries = max(1, _env_int("BLE_WIFI_LLM_RETRIES", 2))
    retry_delay_s = _env_float("BLE_WIFI_LLM_RETRY_DELAY_S", 0.8)

    last_error_text = ""
    for attempt in range(1, retries + 1):
        try:
            raw_text = _perform_http_request(endpoint, api_key, request_obj, timeout_s)

            try:
                raw_obj = json.loads(raw_text)
            except Exception:
                raw_obj = {"raw_text": raw_text}

            try:
                content = raw_obj["choices"][0]["message"]["content"]
            except Exception:
                content = raw_text

            parsed = _parse_embedded_json(content)
            if not parsed:
                return CloudModelReviewResult(
                    enabled=False,
                    provider="openai_compatible",
                    model=model,
                    status="invalid_response",
                    assessment="model_invalid_response",
                    confidence=None,
                    reason="模型接口已返回内容，但未解析出有效 JSON。",
                    action="检查模型提示词、返回格式或切换为更稳定的模型。",
                    raw_json=json.dumps(raw_obj, ensure_ascii=False),
                )

            return _normalize_result("openai_compatible", model, "ok", parsed, raw_obj)

        except urllib.error.HTTPError as exc:
            detail = exc.read().decode("utf-8", errors="ignore")
            return CloudModelReviewResult(
                enabled=False,
                provider="openai_compatible",
                model=model,
                status="http_error",
                assessment="model_http_error",
                confidence=None,
                reason=f"模型接口返回 HTTP {exc.code}。{detail[:180]}",
                action="检查模型地址、API Key、模型名和接口权限。",
                raw_json=json.dumps({"http_status": exc.code, "detail": detail[:800]}, ensure_ascii=False),
            )

        except urllib.error.URLError as exc:
            last_error_text = str(exc.reason)
            if attempt < retries:
                time.sleep(retry_delay_s)
                continue
            return CloudModelReviewResult(
                enabled=False,
                provider="openai_compatible",
                model=model,
                status="request_error",
                assessment="model_request_error",
                confidence=None,
                reason=f"模型接口请求失败：{last_error_text}",
                action="检查网络连通性、代理设置或防火墙策略。",
                raw_json=json.dumps({"error": last_error_text, "attempts": retries}, ensure_ascii=False),
            )

        except socket.timeout:
            last_error_text = f"请求超时（{timeout_s:.0f}s）"
            if attempt < retries:
                time.sleep(retry_delay_s)
                continue
            return CloudModelReviewResult(
                enabled=False,
                provider="openai_compatible",
                model=model,
                status="timeout",
                assessment="model_timeout",
                confidence=None,
                reason=f"真实模型请求超时，已重试 {retries} 次。",
                action="可适当增大超时时间，或仅对高风险事件触发真实模型。",
                raw_json=json.dumps(
                    {"error": last_error_text, "attempts": retries, "timeout_s": timeout_s},
                    ensure_ascii=False,
                ),
            )

        except Exception as exc:
            last_error_text = str(exc)
            if attempt < retries:
                time.sleep(retry_delay_s)
                continue
            return CloudModelReviewResult(
                enabled=False,
                provider="openai_compatible",
                model=model,
                status="request_error",
                assessment="model_request_error",
                confidence=None,
                reason=f"模型接口请求失败：{last_error_text}",
                action="检查请求参数、网络状态或系统权限。",
                raw_json=json.dumps({"error": last_error_text, "attempts": retries}, ensure_ascii=False),
            )

    return CloudModelReviewResult(
        enabled=False,
        provider="openai_compatible",
        model=model,
        status="request_error",
        assessment="model_request_error",
        confidence=None,
        reason="模型接口请求失败，未获得有效结果。",
        action="检查真实模型配置与网络状态。",
        raw_json=json.dumps({"error": last_error_text}, ensure_ascii=False),
    )


def run_optional_model_review(payload: dict[str, Any], review: Any) -> CloudModelReviewResult:
    if not _env_flag("BLE_WIFI_LLM_ENABLE", "0"):
        return CloudModelReviewResult(
            enabled=False,
            provider="disabled",
            model="",
            status="disabled",
            assessment="model_disabled",
            confidence=None,
            reason="云端模型增强未启用。",
            action="继续使用当前规则复核链路。",
            raw_json="{}",
        )

    mode = str(os.getenv("BLE_WIFI_LLM_MODE") or "mock").strip().lower()
    if mode == "mock":
        return _mock_review(payload, review)
    if mode == "openai_compatible":
        return _openai_compatible_review(payload, review)

    return CloudModelReviewResult(
        enabled=False,
        provider=mode or "unknown",
        model="",
        status="unsupported_mode",
        assessment="model_mode_unsupported",
        confidence=None,
        reason=f"不支持的 BLE_WIFI_LLM_MODE={mode}",
        action="请将模式改为 mock 或 openai_compatible。",
        raw_json="{}",
    )
