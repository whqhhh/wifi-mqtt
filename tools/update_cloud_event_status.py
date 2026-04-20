#!/usr/bin/env python3
"""
Update flow_status in BLE-WIFI cloud_event SQLite database.
Supports:
1. update by numeric row id
2. update by event_key
3. set flow_updated_at automatically
"""

from __future__ import annotations

import argparse
import pathlib
import sqlite3
import sys
from datetime import datetime


VALID_STATUS = {"pending", "reviewing", "closed"}


def iso_now() -> str:
    return datetime.now().isoformat(timespec="seconds")


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="Update BLE-WIFI cloud_event flow_status")
    parser.add_argument(
        "--db",
        default=str(base_dir / "cloud_event.db"),
        help="SQLite database path"
    )
    parser.add_argument("--id", type=int, default=0, help="Target row id")
    parser.add_argument("--event-key", default="", help="Target event_key")
    parser.add_argument(
        "--status",
        required=True,
        choices=sorted(VALID_STATUS),
        help="New flow_status"
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    db_path = pathlib.Path(args.db)
    if not db_path.exists():
        print(f"Database not found: {db_path}", file=sys.stderr)
        return 1
    if not args.id and not args.event_key:
        print("Either --id or --event-key is required.", file=sys.stderr)
        return 1

    conn = sqlite3.connect(str(db_path))
    if args.id:
        cur = conn.execute(
            """
            UPDATE cloud_events
            SET flow_status = ?, flow_updated_at = ?
            WHERE id = ?
            """,
            (args.status, iso_now(), args.id),
        )
    else:
        cur = conn.execute(
            """
            UPDATE cloud_events
            SET flow_status = ?, flow_updated_at = ?
            WHERE event_key = ?
            """,
            (args.status, iso_now(), args.event_key),
        )
    conn.commit()

    if cur.rowcount <= 0:
        print("No rows updated.", file=sys.stderr)
        return 1

    print(f"Updated {cur.rowcount} row(s) to status={args.status}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
