"""独立 SQLite 存储：卡片以 JSON payload 存放，卡片契约演进无需改表。"""
from __future__ import annotations

import json
import sqlite3
import threading
from functools import wraps

def _locked(method):
    @wraps(method)
    def call(self, *args, **kwargs):
        with self._lock:
            return method(self, *args, **kwargs)
    return call
from pathlib import Path

from .config import Settings

SCHEMA = """
CREATE TABLE IF NOT EXISTS cards (
  id TEXT PRIMARY KEY,
  pub_ts INTEGER NOT NULL DEFAULT 0,
  dyn_type TEXT NOT NULL DEFAULT '',
  author_mid TEXT NOT NULL DEFAULT '',
  payload TEXT NOT NULL,
  updated_at TEXT NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_cards_pub_ts ON cards(pub_ts DESC);
CREATE TABLE IF NOT EXISTS state (key TEXT PRIMARY KEY, value TEXT NOT NULL);
"""


class CardStore:
    def __init__(self, settings: Settings):
        self._lock = threading.RLock()
        path: Path = settings.db_path
        path.parent.mkdir(parents=True, exist_ok=True)
        self.conn = sqlite3.connect(path, check_same_thread=False)
        self.conn.row_factory = sqlite3.Row
        self.conn.executescript(SCHEMA)
        self.conn.commit()

    @_locked
    def upsert_many(self, cards: list[dict]) -> int:
        before = self.count()
        rows = (
            (c["id"], int(c.get("publishedTs") or 0), c.get("type") or "",
             (c.get("author") or {}).get("id") or "",
             json.dumps(c, ensure_ascii=False, separators=(",", ":")), c.get("collectedAt") or "")
            for c in cards if c.get("id")
        )
        with self.conn:
            self.conn.executemany(
                "INSERT INTO cards(id,pub_ts,dyn_type,author_mid,payload,updated_at) "
                "VALUES(?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
                "payload=excluded.payload, updated_at=excluded.updated_at, "
                "pub_ts=excluded.pub_ts, dyn_type=excluded.dyn_type, author_mid=excluded.author_mid",
                rows,
            )
        return self.count() - before

    @_locked
    def count(self) -> int:
        return int(self.conn.execute("SELECT COUNT(*) FROM cards").fetchone()[0])

    @_locked
    def recent(self, limit: int = 60, dyn_type: str | None = None) -> list[dict]:
        if dyn_type and dyn_type != "all":
            rows = self.conn.execute(
                "SELECT payload FROM cards WHERE dyn_type LIKE ? "
                "ORDER BY pub_ts DESC, id DESC LIMIT ?",
                (f"%{dyn_type}%", limit),
            )
        else:
            rows = self.conn.execute(
                "SELECT payload FROM cards ORDER BY pub_ts DESC, id DESC LIMIT ?", (limit,)
            )
        out = []
        for row in rows:
            try:
                out.append(json.loads(row["payload"]))
            except (ValueError, TypeError):
                continue
        return out

    @_locked
    def get(self, card_id: str) -> dict | None:
        row = self.conn.execute("SELECT payload FROM cards WHERE id=?", (card_id,)).fetchone()
        if not row:
            return None
        try:
            return json.loads(row["payload"])
        except (ValueError, TypeError):
            return None

    @_locked
    def get_state(self, key: str) -> str | None:
        row = self.conn.execute("SELECT value FROM state WHERE key=?", (key,)).fetchone()
        return row["value"] if row else None

    @_locked
    def set_state(self, key: str, value: str) -> None:
        self.conn.execute(
            "INSERT INTO state(key,value) VALUES(?,?) "
            "ON CONFLICT(key) DO UPDATE SET value=excluded.value", (key, value)
        )
        self.conn.commit()

    @_locked
    def close(self) -> None:
        self.conn.close()
