"""配置：全部通过环境变量注入，不读取任何外部项目的配置文件。"""
from __future__ import annotations

import os
from dataclasses import dataclass, field
from pathlib import Path


def _default_data_dir() -> Path:
    # 独立应用数据目录，避免把运行数据写进可能只读的安装目录
    base = os.environ.get("LOCALAPPDATA") or os.environ.get("APPDATA")
    return (Path(base) / "BiliDynamicCard") if base else (Path.home() / ".bili_dynamic_card")


def _env_int(name: str, default: int, low: int, high: int) -> int:
    try:
        value = int(os.environ.get(name, default))
    except ValueError:
        value = default
    return max(low, min(high, value))


def _env_float(name: str, default: float, low: float, high: float) -> float:
    try:
        value = float(os.environ.get(name, default))
    except ValueError:
        value = default
    return max(low, min(high, value))


@dataclass(frozen=True)
class Settings:
    data_dir: Path = field(default_factory=_default_data_dir)
    host: str = "127.0.0.1"
    port: int = 8733
    token: str = ""
    poll_minutes: int = 10
    max_pages: int = 3
    feed_type: str = "all"
    min_interval: float = 3.0
    card_limit: int = 60
    cooldown_seconds: int = 1800
    cors_origins: tuple[str, ...] = ("*",)

    @classmethod
    def from_env(cls) -> "Settings":
        feed_type = os.environ.get("BILI_CARD_FEED_TYPE", "all")
        if feed_type not in {"all", "video", "pgc", "article"}:
            feed_type = "all"
        origins = os.environ.get("BILI_CARD_CORS", "*")
        return cls(
            data_dir=Path(os.environ.get("BILI_CARD_DATA_DIR") or _default_data_dir()),
            host=os.environ.get("BILI_CARD_HOST", "127.0.0.1"),
            port=_env_int("BILI_CARD_PORT", 8733, 1, 65535),
            token=os.environ.get("BILI_CARD_TOKEN", ""),
            poll_minutes=_env_int("BILI_CARD_POLL_MINUTES", 10, 1, 1440),
            max_pages=_env_int("BILI_CARD_MAX_PAGES", 3, 1, 10),
            feed_type=feed_type,
            min_interval=_env_float("BILI_CARD_MIN_INTERVAL", 3.0, 1.0, 30.0),
            card_limit=_env_int("BILI_CARD_LIMIT", 60, 1, 300),
            cors_origins=tuple(o.strip() for o in origins.split(",") if o.strip()) or ("*",),
        )

    @property
    def auth_dir(self) -> Path:
        return self.data_dir / "auth"

    @property
    def db_path(self) -> Path:
        return self.data_dir / "cards.db"

    @property
    def log_path(self) -> Path:
        return self.data_dir / "service.log"

    @property
    def qr_path(self) -> Path:
        return self.auth_dir / "login-qr.png"


SETTINGS = Settings.from_env()
