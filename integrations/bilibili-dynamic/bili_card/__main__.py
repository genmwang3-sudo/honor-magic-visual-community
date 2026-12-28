"""启动入口：python -m bili_card"""
from __future__ import annotations

import sys

import uvicorn

from . import PROTOCOL, SERVICE_NAME, __version__
from .config import SETTINGS


def main() -> int:
    print(f"{SERVICE_NAME} v{__version__}")
    print(f"协议      : {PROTOCOL}")
    print(f"监听      : http://{SETTINGS.host}:{SETTINGS.port}")
    print(f"卡片页    : http://{SETTINGS.host}:{SETTINGS.port}/card")
    print(f"管理页    : http://{SETTINGS.host}:{SETTINGS.port}/")
    print(f"接口文档  : http://{SETTINGS.host}:{SETTINGS.port}/docs")
    print(f"卡片快照  : http://{SETTINGS.host}:{SETTINGS.port}/api/v1/snapshot")
    print(f"数据目录  : {SETTINGS.data_dir}")
    print("按 Ctrl+C 停止\n")
    uvicorn.run("bili_card.service:app", host=SETTINGS.host, port=SETTINGS.port,
                log_level="info", access_log=False)
    return 0


if __name__ == "__main__":
    sys.exit(main())
