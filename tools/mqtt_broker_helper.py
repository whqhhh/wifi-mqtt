#!/usr/bin/env python3
"""
Small MQTT broker resolution helpers for local BLE-WIFI tools.
"""

from __future__ import annotations

import os
import socket
from typing import Iterable


DEFAULT_CANDIDATES = [
    "192.168.249.254",
    "127.0.0.1",
]


def unique_hosts(hosts: Iterable[str]) -> list[str]:
    result: list[str] = []
    seen: set[str] = set()
    for host in hosts:
        text = str(host or "").strip()
        if not text:
            continue
        key = text.lower()
        if key in seen:
            continue
        seen.add(key)
        result.append(text)
    return result


def is_auto_host(host: str) -> bool:
    return str(host or "").strip().lower() in {"", "auto", "detect"}


def get_local_ipv4_addresses() -> list[str]:
    out: list[str] = []
    try:
        host_name = socket.gethostname()
        for item in socket.getaddrinfo(host_name, None, socket.AF_INET, socket.SOCK_STREAM):
            addr = str(item[4][0]).strip()
            if not addr or addr.startswith("127."):
                continue
            if addr not in out:
                out.append(addr)
    except Exception:
        pass
    return out


def build_candidate_hosts(requested_host: str) -> list[str]:
    env_hosts = os.getenv("BLE_WIFI_BROKER_CANDIDATES", "")
    parsed_env_hosts = [item.strip() for item in env_hosts.split(",") if item.strip()]
    if is_auto_host(requested_host):
        return unique_hosts([*parsed_env_hosts, *get_local_ipv4_addresses(), *DEFAULT_CANDIDATES])
    return unique_hosts([requested_host])


def can_connect(host: str, port: int, timeout_s: float = 1.2) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout_s):
            return True
    except Exception:
        return False


def detect_loopback_lan_split(port: int) -> str | None:
    loopback_ok = can_connect("127.0.0.1", port)
    lan_hosts = get_local_ipv4_addresses()
    lan_ok_hosts = [host for host in lan_hosts if can_connect(host, port)]
    if loopback_ok and lan_ok_hosts:
        return (
            "检测到本机回环地址和局域网地址上都存在 MQTT 监听。"
            f" LAN 可达地址: {', '.join(lan_ok_hosts)}:{port}。"
            " 如果这是两个不同的 broker 实例，会导致网页端、脚本和 ESP32 接收端连接错位。"
            " 建议统一只保留 BLE-WIFI 本地 broker。"
        )
    return None


def resolve_broker_host(requested_host: str, port: int) -> tuple[str, list[str]]:
    candidates = build_candidate_hosts(requested_host)
    if not candidates:
        raise RuntimeError("未提供 MQTT Broker 地址，也没有可用的自动探测候选地址。")

    messages: list[str] = []
    split_warning = detect_loopback_lan_split(port)
    if split_warning:
        messages.append(split_warning)

    for host in candidates:
        if can_connect(host, port):
            if is_auto_host(requested_host):
                messages.append(
                    f"MQTT broker 自动探测成功: 使用 {host}:{port}"
                )
            elif host != requested_host:
                messages.append(
                    f"请求的 MQTT broker {requested_host}:{port} 不可达，已自动切换到 {host}:{port}"
                )
            return host, messages

    tested = ", ".join(f"{host}:{port}" for host in candidates)
    raise RuntimeError(
        "未找到可用的 MQTT broker。"
        f" 已探测: {tested}。"
        " 请确认 broker 已启动，并且脚本、网页端、ESP32 接收端连接的是同一个实例。"
    )


def format_connect_error(exc: Exception, requested_host: str, resolved_host: str, port: int) -> str:
    message = str(exc)
    prefix = f"MQTT 连接失败: requested={requested_host or 'auto'} actual={resolved_host}:{port}. "
    if "10061" in message:
        return (
            prefix
            + "目标端口没有 MQTT 服务在监听，或该服务拒绝了连接。"
            + " 常见原因: broker 没启动、脚本连错地址、只监听了 127.0.0.1 但脚本在连局域网 IP。"
        )
    if "timed out" in message.lower():
        return prefix + "连接超时。常见原因: 网络不通、防火墙拦截、目标 broker 不在同一个网络。"
    if "getaddrinfo failed" in message.lower():
        return prefix + "Broker 地址无法解析，请检查主机名或 DNS。"
    return prefix + f"原始错误: {message}"
