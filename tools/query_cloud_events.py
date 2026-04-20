#!/usr/bin/env python3
"""
Query helper for BLE-WIFI cloud_event SQLite database.
Supports:
1. recent N events
2. filter by device_id
3. filter by flow_status
4. filter by risk_level
"""

from __future__ import annotations

import argparse
import pathlib
import sqlite3
import sys


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="Query BLE-WIFI cloud_event SQLite database")
    parser.add_argument(
        "--db",
        default=str(base_dir / "cloud_event.db"),
        help="SQLite database path"
    )
    parser.add_argument(
        "--limit",
        type=int,
        default=20,
        help="Number of rows to show"
    )
    parser.add_argument("--device", default="", help="Filter by device_id")
    parser.add_argument("--status", default="", help="Filter by flow_status")
    parser.add_argument("--risk", default="", help="Filter by risk_level")
    return parser.parse_args()


def build_query(args: argparse.Namespace, has_source_id: bool, has_model_assessment: bool) -> tuple[str, list[str | int]]:
    source_expr = "COALESCE(source_id, device_id)" if has_source_id else "device_id"
    model_expr = "model_assessment" if has_model_assessment else "NULL AS model_assessment"
    sql = """
        SELECT
            id,
            received_at,
            device_id,
            """ + source_expr + """ AS source_identity,
            zone_key,
            risk_level,
            priority,
            trigger_type,
            flow_status,
            cloud_assessment,
            """ + model_expr + """,
            cloud_feature_summary,
            reason_text
        FROM cloud_events
        WHERE 1=1
    """
    params: list[str | int] = []

    if args.device:
        sql += " AND device_id = ?"
        params.append(args.device)
    if args.status:
        sql += " AND flow_status = ?"
        params.append(args.status)
    if args.risk:
        sql += " AND risk_level = ?"
        params.append(args.risk)

    sql += " ORDER BY id DESC LIMIT ?"
    params.append(max(1, args.limit))
    return sql, params


def print_table(rows: list[sqlite3.Row]) -> None:
    if not rows:
        print("No rows matched.")
        return

    headers = ["id", "received_at", "device_id", "source_id", "zone", "risk", "priority", "trigger", "status", "assessment", "model", "features", "reason"]
    widths = [len(h) for h in headers]
    values: list[list[str]] = []

    for row in rows:
        item = [
            str(row["id"]),
            str(row["received_at"] or "--"),
            str(row["device_id"] or "--"),
            str(row["source_identity"] or "--"),
            str(row["zone_key"] or "--"),
            str(row["risk_level"] or "--"),
            str(row["priority"] or "--"),
            str(row["trigger_type"] or "--"),
            str(row["flow_status"] or "--"),
            str(row["cloud_assessment"] or "--"),
            str(row["model_assessment"] or "--"),
            str(row["cloud_feature_summary"] or "--"),
            str(row["reason_text"] or "--"),
        ]
        values.append(item)
        widths = [max(widths[i], len(item[i])) for i in range(len(headers))]

    def fmt_line(parts: list[str]) -> str:
        return " | ".join(parts[i].ljust(widths[i]) for i in range(len(parts)))

    print(fmt_line(headers))
    print("-+-".join("-" * w for w in widths))
    for item in values:
        print(fmt_line(item))


def main() -> int:
    args = parse_args()
    db_path = pathlib.Path(args.db)
    if not db_path.exists():
        print(f"Database not found: {db_path}", file=sys.stderr)
        return 1

    conn = sqlite3.connect(str(db_path))
    conn.row_factory = sqlite3.Row
    columns = {row["name"] for row in conn.execute("PRAGMA table_info(cloud_events)").fetchall()}
    has_source_id = "source_id" in columns
    has_model_assessment = "model_assessment" in columns
    sql, params = build_query(args, has_source_id, has_model_assessment)
    rows = conn.execute(sql, params).fetchall()
    print_table(rows)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
