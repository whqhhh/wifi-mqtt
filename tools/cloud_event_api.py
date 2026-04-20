#!/usr/bin/env python3
"""
Minimal local HTTP API for BLE-WIFI cloud_event SQLite database.
Endpoints:
1. GET  /api/events?device_id=&source_id=&status=&risk=&limit=
2. GET  /api/events/latest?device_id=ESP_xxx&source_id=SRC_xxx
3. POST /api/events/status
"""

from __future__ import annotations

import argparse
import json
import pathlib
import sqlite3
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse


def iso_now() -> str:
    return datetime.now().isoformat(timespec="seconds")


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description="BLE-WIFI cloud_event local API")
    parser.add_argument("--host", default="127.0.0.1", help="Bind host")
    parser.add_argument("--port", type=int, default=8765, help="Bind port")
    parser.add_argument(
        "--db",
        default=str(base_dir / "cloud_event.db"),
        help="SQLite database path"
    )
    return parser.parse_args()


def connect_db(db_path: pathlib.Path) -> sqlite3.Connection:
    conn = sqlite3.connect(str(db_path), check_same_thread=False)
    conn.row_factory = sqlite3.Row
    return conn


def row_to_dict(row: sqlite3.Row) -> dict:
    return {key: row[key] for key in row.keys()}


def make_handler(conn: sqlite3.Connection):
    columns = {row["name"] for row in conn.execute("PRAGMA table_info(cloud_events)").fetchall()}
    has_source_id = "source_id" in columns
    has_model_review = "model_assessment" in columns

    class Handler(BaseHTTPRequestHandler):
        def _send_json(self, status: int, payload: dict) -> None:
            data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type")
            self.end_headers()
            self.wfile.write(data)

        def do_OPTIONS(self):  # noqa: N802
            self._send_json(200, {"ok": True})

        def do_GET(self):  # noqa: N802
            parsed = urlparse(self.path)
            query = parse_qs(parsed.query)
            if parsed.path == "/api/health":
                self._handle_health()
                return
            if parsed.path == "/api/events":
                self._handle_list(query)
                return
            if parsed.path == "/api/events/latest":
                self._handle_latest(query)
                return
            self._send_json(404, {"ok": False, "error": "not_found"})

        def do_POST(self):  # noqa: N802
            parsed = urlparse(self.path)
            if parsed.path == "/api/events/status":
                self._handle_update_status()
                return
            self._send_json(404, {"ok": False, "error": "not_found"})

        def _handle_list(self, query: dict) -> None:
            source_select = "source_id," if has_source_id else "NULL AS source_id,"
            model_select = """
                       model_provider, model_name, model_status, model_assessment,
                       model_confidence, model_reason, model_action, model_reviewed_at,
                       model_raw_json,
            """ if has_model_review else """
                       NULL AS model_provider, NULL AS model_name, NULL AS model_status, NULL AS model_assessment,
                       NULL AS model_confidence, NULL AS model_reason, NULL AS model_action, NULL AS model_reviewed_at,
                       NULL AS model_raw_json,
            """
            sql = """
                SELECT id, event_key, received_at, device_id, """ + source_select + """ zone_key, source_ts, event_ts,
                       risk_level, reason_code, reason_text, review_needed,
                       priority, route, trigger_type, flow_status, flow_updated_at,
                       cloud_assessment, cloud_confidence, cloud_reason, cloud_action,
                       cloud_feature_summary, cloud_feature_json, cloud_reviewed_at,""" + model_select + """
                       payload_json
                FROM cloud_events
                WHERE 1=1
            """
            params: list = []
            device_id = (query.get("device_id") or [""])[0]
            source_id = (query.get("source_id") or [""])[0]
            status = (query.get("status") or [""])[0]
            risk = (query.get("risk") or [""])[0]
            limit = int((query.get("limit") or ["20"])[0] or "20")

            if device_id:
                sql += " AND device_id = ?"
                params.append(device_id)
            if has_source_id and source_id:
                sql += " AND source_id = ?"
                params.append(source_id)
            if status:
                sql += " AND flow_status = ?"
                params.append(status)
            if risk:
                sql += " AND risk_level = ?"
                params.append(risk)

            sql += " ORDER BY id DESC LIMIT ?"
            params.append(max(1, limit))
            rows = conn.execute(sql, params).fetchall()
            self._send_json(200, {"ok": True, "items": [row_to_dict(r) for r in rows]})

        def _handle_latest(self, query: dict) -> None:
            device_id = (query.get("device_id") or [""])[0]
            source_id = (query.get("source_id") or [""])[0]
            if not device_id and not source_id:
                self._send_json(400, {"ok": False, "error": "device_id_or_source_id_required"})
                return
            source_select = "source_id," if has_source_id else "NULL AS source_id,"
            model_select = """
                       model_provider, model_name, model_status, model_assessment,
                       model_confidence, model_reason, model_action, model_reviewed_at,
                       model_raw_json,
            """ if has_model_review else """
                       NULL AS model_provider, NULL AS model_name, NULL AS model_status, NULL AS model_assessment,
                       NULL AS model_confidence, NULL AS model_reason, NULL AS model_action, NULL AS model_reviewed_at,
                       NULL AS model_raw_json,
            """
            sql = """
                SELECT id, event_key, received_at, device_id, """ + source_select + """ zone_key, source_ts, event_ts,
                       risk_level, reason_code, reason_text, review_needed,
                       priority, route, trigger_type, flow_status, flow_updated_at,
                       cloud_assessment, cloud_confidence, cloud_reason, cloud_action,
                       cloud_feature_summary, cloud_feature_json, cloud_reviewed_at,""" + model_select + """
                       payload_json
                FROM cloud_events
                WHERE 1=1
            """
            params: list = []
            if device_id:
                sql += " AND device_id = ?"
                params.append(device_id)
            if has_source_id and source_id:
                sql += " AND source_id = ?"
                params.append(source_id)
            sql += " ORDER BY id DESC LIMIT 1"
            row = conn.execute(
                sql,
                params,
            ).fetchone()
            self._send_json(200, {"ok": True, "item": row_to_dict(row) if row else None})

        def _handle_update_status(self) -> None:
            length = int(self.headers.get("Content-Length", "0") or "0")
            try:
                body = self.rfile.read(length).decode("utf-8") if length > 0 else "{}"
                payload = json.loads(body)
            except Exception:
                self._send_json(400, {"ok": False, "error": "invalid_json"})
                return

            status = str(payload.get("status") or "").strip().lower()
            row_id = int(payload.get("id") or 0)
            event_key = str(payload.get("event_key") or "").strip()
            if status not in {"pending", "reviewing", "closed", "idle"}:
                self._send_json(400, {"ok": False, "error": "invalid_status"})
                return
            if not row_id and not event_key:
                self._send_json(400, {"ok": False, "error": "id_or_event_key_required"})
                return

            now = iso_now()
            if row_id:
                cur = conn.execute(
                    "UPDATE cloud_events SET flow_status = ?, flow_updated_at = ? WHERE id = ?",
                    (status, now, row_id),
                )
            else:
                cur = conn.execute(
                    "UPDATE cloud_events SET flow_status = ?, flow_updated_at = ? WHERE event_key = ?",
                    (status, now, event_key),
                )
            conn.commit()
            if cur.rowcount <= 0:
                self._send_json(404, {"ok": False, "error": "event_not_found"})
                return
            self._send_json(200, {"ok": True, "updated": cur.rowcount, "flow_status": status, "flow_updated_at": now})

        def _handle_health(self) -> None:
            try:
                row = conn.execute(
                    "SELECT id, received_at FROM cloud_events ORDER BY id DESC LIMIT 1"
                ).fetchone()
                total = conn.execute("SELECT COUNT(1) AS cnt FROM cloud_events").fetchone()
            except Exception as exc:
                self._send_json(500, {"ok": False, "error": "db_error", "message": str(exc)})
                return

            self._send_json(
                200,
                {
                    "ok": True,
                    "now": iso_now(),
                    "db_status": "ok",
                    "total_events": int(total["cnt"]) if total else 0,
                    "latest_event_id": int(row["id"]) if row else None,
                    "latest_received_at": row["received_at"] if row else None,
                },
            )

        def log_message(self, format: str, *args):  # noqa: A003
            print("[%s] %s" % (iso_now(), format % args))

    return Handler


def main() -> int:
    args = parse_args()
    db_path = pathlib.Path(args.db)
    if not db_path.exists():
        raise SystemExit(f"Database not found: {db_path}")
    conn = connect_db(db_path)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(conn))
    print(f"[{iso_now()}] cloud_event API listening on http://{args.host}:{args.port}")
    print(f"[{iso_now()}] SQLite db={db_path}")
    server.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
