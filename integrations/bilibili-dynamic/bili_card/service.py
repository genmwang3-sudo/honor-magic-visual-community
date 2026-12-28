"""卡片服务 HTTP 层：Magic.BilibiliDynamic.Card/1

给社区版 2 行 × 4 列卡片提供版本化业务快照，同时提供登录、刷新与完整列表。
默认仅监听 127.0.0.1；开启 CORS 便于卡片页面（file:// 或 WebView）跨域读取。
"""
from __future__ import annotations

import html
import secrets
import json
import threading
from contextlib import asynccontextmanager
from datetime import datetime
from pathlib import Path

from fastapi import FastAPI, HTTPException, Query, Request
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import HTMLResponse, JSONResponse, RedirectResponse

from . import PROTOCOL, SERVICE_ID, SERVICE_NAME, __version__
from .cards import (CARD_FRAGMENT_CSS, CARD_FRAGMENT_JS, FOLLOWING_SCHEMA,
                    SAMPLE_SNAPSHOT, SNAPSHOT_SCHEMA, build_following,
                    build_snapshot, card_html, safe_url)
from .config import SETTINGS, Settings
from .core import (Auth, BiliClient, BiliError, LoginRequiredError,
                   RiskControlError, SyncService, log, now_iso)
from .store import CardStore

WEB_DIR = Path(__file__).resolve().parent.parent / "web"


class Runtime:
    def __init__(self, settings: Settings):
        self.settings = settings
        self.client = BiliClient(settings)
        self.auth = Auth(settings, self.client)
        self.store = CardStore(settings)
        self.sync = SyncService(settings, self.auth, self.client, self.store)
        self.stop_event = threading.Event()

    def unread(self) -> int:
        try:
            return int(self.store.get_state("unread") or 0)
        except ValueError:
            return 0

    def add_unread(self, delta: int) -> None:
        if delta > 0:
            self.store.set_state("unread", str(self.unread() + delta))

    def updated_text(self) -> str:
        raw = self.store.get_state("last_sync_at")
        if not raw:
            return "尚未同步"
        try:
            dt = datetime.fromisoformat(raw)
            seconds = max(0, int((datetime.now(dt.tzinfo) - dt).total_seconds()))
        except ValueError:
            return "刚刚更新"
        if seconds < 60:
            return "刚刚更新"
        if seconds < 3600:
            return f"{seconds // 60} 分钟前"
        if seconds < 86400:
            return f"{seconds // 3600} 小时前"
        return f"{seconds // 86400} 天前"

    def account(self) -> dict:
        return self.auth.status()

    def following_raw(self) -> list[dict]:
        try:
            data = json.loads(self.store.get_state("following") or "[]")
            return data if isinstance(data, list) else []
        except (ValueError, TypeError):
            return []

    def following_count(self) -> int:
        return len(self.following_raw())

    def snapshot(self, *, cards: list[dict] | None = None) -> dict:
        if cards is None:
            cards = self.store.recent(self.settings.card_limit)
        return build_snapshot(cards, unread=self.unread(),
                              updated_at=self.store.get_state("last_sync_at") or "",
                              updated_text=self.updated_text(),
                              account=self.account(), row_limit=24)

    def following(self, *, updates_only: bool = False, cards: list[dict] | None = None) -> dict:
        if cards is None:
            cards = self.store.recent(self.settings.card_limit)
        return build_following(cards, self.following_raw(),
                               updated_text=self.updated_text(),
                               account=self.account(), row_limit=24,
                               updates_only=updates_only)

    def close(self) -> None:
        self.stop_event.set()
        self.auth.close()
        self.store.close()


RT: Runtime | None = None


def get_rt() -> Runtime:
    if RT is None:
        raise HTTPException(status_code=503, detail="service not ready")
    return RT


def check_token(request: Request) -> None:
    expected = get_rt().settings.token
    if not expected:
        return
    provided = request.headers.get("X-Card-Token") or request.query_params.get("token") or ""
    if not secrets.compare_digest(provided, expected):
        raise HTTPException(status_code=401, detail="invalid card token")


@asynccontextmanager
async def lifespan(app: FastAPI):
    global RT
    rt = Runtime(SETTINGS)
    RT = rt
    log(SETTINGS, f"{SERVICE_NAME} v{__version__} 启动，协议 {PROTOCOL}，"
                  f"端口 {SETTINGS.port}，数据目录 {SETTINGS.data_dir}")
    rt.sync.start_background(rt.stop_event)
    try:
        yield
    finally:
        log(SETTINGS, "服务停止")
        rt.close()
        RT = None


app = FastAPI(title=SERVICE_NAME, version=__version__,
              description="B 站关注动态卡片服务 · 独立组件 · 版本化业务接口",
              lifespan=lifespan)
app.add_middleware(
    CORSMiddleware,
    allow_origins=list(SETTINGS.cors_origins),
    allow_methods=["GET", "POST", "OPTIONS"],
    allow_headers=["*"],
)


# ---------------------------------------------------------------- 元信息
@app.get("/api/v1/health")
def health(request: Request):
    check_token(request)
    rt = get_rt()
    return {
        "ok": True,
        "protocol": PROTOCOL,
        "version": __version__,
        "loggedIn": rt.auth.saved,
        "account": rt.auth.name or None,
        "accountAvatar": rt.account().get("avatar"),
        "cards": rt.store.count(),
        "following": rt.following_count(),
        "unread": rt.unread(),
        "lastSyncAt": rt.store.get_state("last_sync_at"),
        "cooldownSeconds": rt.sync.cooldown_remaining(),
    }


@app.get("/api/v1/manifest")
def manifest():
    rt = get_rt()
    base = f"http://{rt.settings.host}:{rt.settings.port}"
    return {
        "protocol": PROTOCOL,
        "cardSchema": SNAPSHOT_SCHEMA,
        "service": {"id": SERVICE_ID, "name": SERVICE_NAME, "version": __version__},
        "grid": {"cols": 4, "rows": 2, "designSize": [376, 184],
                 "normSize": [544, 270], "cell": 165.5, "radius": 24},
        "endpoints": {
            "snapshot": f"{base}/api/v1/snapshot",
            "following": f"{base}/api/v1/following",
            "cards": f"{base}/api/v1/cards",
            "cardPage": f"{base}/card",
            "refresh": f"{base}/api/v1/refresh",
            "authStatus": f"{base}/api/v1/auth/status",
            "authQr": f"{base}/api/v1/auth/qr",
            "authPoll": f"{base}/api/v1/auth/poll",
        },
        "schemas": {"snapshot": SNAPSHOT_SCHEMA, "following": FOLLOWING_SCHEMA},
        "capabilities": ["snapshot", "following", "cards", "refresh", "qr-login",
                         "account-avatar", "click-through",
                         "light-dark-theme", "solid-glass-material"],
        "limits": {"pollMinutes": rt.settings.poll_minutes,
                   "maxPages": rt.settings.max_pages,
                   "cardLimit": rt.settings.card_limit,
                   "rowsPerCard": 4},
        "auth": {"tokenRequired": bool(rt.settings.token)},
    }


# ---------------------------------------------------------------- 卡片数据
@app.get("/api/v1/snapshot")
def snapshot(request: Request):
    """2×4 卡片唯一需要读取的快照（card.bilibili.dynamic/v1）。"""
    check_token(request)
    return get_rt().snapshot()


@app.get("/api/v1/following")
def following(request: Request):
    """关注账号的真实头像 + 状态（card.bilibili.following/v1）。

    状态由本地已同步的动态聚合，不额外请求 B 站；关注列表缓存自登录成功后的一次拉取。
    """
    check_token(request)
    return get_rt().following()


@app.post("/api/v1/following/refresh")
def following_refresh(request: Request):
    """手动刷新关注列表（一次低频 WBI 请求，失败保留上次缓存）。"""
    check_token(request)
    return get_rt().sync.refresh_following()


@app.get("/api/v1/cards")
def cards(request: Request, limit: int = Query(60, ge=1, le=300),
          type: str | None = Query(None)):
    check_token(request)
    rt = get_rt()
    return {
        "protocol": PROTOCOL,
        "schema": SNAPSHOT_SCHEMA,
        "total": rt.store.count(),
        "items": rt.store.recent(limit, type),
    }


@app.get("/api/v1/cards/{card_id}")
def card_detail(card_id: str, request: Request):
    check_token(request)
    card = get_rt().store.get(card_id)
    if not card:
        raise HTTPException(status_code=404, detail="card not found")
    return card


@app.get("/api/v1/cards.html", response_class=HTMLResponse)
def cards_fragment(request: Request, limit: int = Query(60, ge=1, le=300)):
    """完整动态列表 HTML 片段，可 iframe / innerHTML 嵌入宿主。"""
    check_token(request)
    items = get_rt().store.recent(limit)
    body = "\n".join(card_html(c) for c in items) or '<div class="bdc-empty">暂无动态</div>'
    return (f'<div class="bdc-list"><style>{CARD_FRAGMENT_CSS}</style>'
            f'<script>{CARD_FRAGMENT_JS}</script>{body}</div>')


# ---------------------------------------------------------------- 动作
@app.post("/api/v1/refresh")
def refresh(request: Request, pages: int | None = Query(None, ge=1, le=10),
            full: bool = Query(False)):
    check_token(request)
    rt = get_rt()
    result = rt.sync.refresh(pages=pages, full=full)
    if result.get("ok"):
        rt.add_unread(int(result.get("updateNum") or 0))
    return result


@app.post("/api/v1/mark-read")
def mark_read(request: Request):
    check_token(request)
    get_rt().store.set_state("unread", "0")
    return {"ok": True, "unread": 0}


@app.get("/open")
def open_link(url: str = Query("")):
    """宿主统一打开入口：先过域名白名单再跳转，避免卡片内直接拼外链。"""
    target = safe_url(url)
    if not target:
        raise HTTPException(status_code=400, detail="url not allowed")
    return RedirectResponse(target, status_code=302)


# ---------------------------------------------------------------- 登录
@app.get("/api/v1/auth/status")
def auth_status(request: Request):
    check_token(request)
    return get_rt().auth.status()


@app.post("/api/v1/auth/qr")
def auth_qr(request: Request):
    check_token(request)
    try:
        return get_rt().auth.qrcode()
    except BiliError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from None


def _after_login(rt: Runtime) -> None:
    """扫码成功后在后台串行做一次初始化：关注列表头像 + 首轮动态。

    与扫码响应解耦，避免轮询超时；共用 SyncService 的节流与风控规则，不重试。
    """
    try:
        rt.sync.refresh_following()
    except Exception as exc:  # 后台线程不得因单步异常退出
        log(rt.settings, f"登录后关注列表拉取异常：{exc}")
    try:
        result = rt.sync.refresh(full=True)
        if result.get("ok"):
            rt.add_unread(int(result.get("updateNum") or 0))
    except Exception as exc:
        log(rt.settings, f"登录后动态同步异常：{exc}")


@app.post("/api/v1/auth/poll")
def auth_poll(request: Request):
    check_token(request)
    rt = get_rt()
    try:
        result = rt.auth.poll()
    except BiliError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from None
    if result.get("status") == "ok":
        threading.Thread(target=_after_login, args=(rt,), daemon=True,
                         name="bili-after-login").start()
    return result


@app.post("/api/v1/auth/logout")
def auth_logout(request: Request):
    check_token(request)
    get_rt().auth.logout()
    return {"ok": True}


# ---------------------------------------------------------------- 页面
@app.get("/card", response_class=HTMLResponse)
def card_page():
    """2 行 × 4 列社区版卡片原型（接真实快照，点击可跳转）。"""
    path = WEB_DIR / "card.html"
    if not path.exists():
        raise HTTPException(status_code=404, detail="card.html missing")
    return HTMLResponse(path.read_text(encoding="utf-8"))


@app.get("/", response_class=HTMLResponse)
def index_page():
    path = WEB_DIR / "index.html"
    if not path.exists():
        return HTMLResponse("<h1>web/index.html 缺失</h1>", status_code=500)
    return HTMLResponse(path.read_text(encoding="utf-8"))


@app.exception_handler(BiliError)
async def bili_error_handler(request: Request, exc: BiliError):
    log(SETTINGS, f"[{type(exc).__name__}] {exc}")
    return JSONResponse(status_code=502, content={"ok": False, "error": str(exc)})


# Native adapter additions: one small local read and one coalesced manual sync.
_native_refresh_gate = threading.Lock()
_native_refresh_busy = False

@app.get("/api/v1/native-state")
def native_state(request: Request):
    check_token(request)
    rt = get_rt()
    with _native_refresh_gate:
        busy = _native_refresh_busy
    cards = rt.store.recent(rt.settings.card_limit)
    return {"protocol": PROTOCOL, "snapshot": rt.snapshot(cards=cards),
            "following": rt.following(updates_only=True, cards=cards), "refreshing": busy,
            "cooldownSeconds": rt.sync.cooldown_remaining()}

@app.post("/api/v1/native-refresh")
def native_refresh(request: Request):
    check_token(request)
    rt = get_rt()
    global _native_refresh_busy
    if not rt.auth.saved:
        return {"accepted": False, "reason": "not-logged-in"}
    remaining = rt.sync.cooldown_remaining()
    if remaining:
        return {"accepted": False, "reason": "cooldown", "cooldownSeconds": remaining}
    with _native_refresh_gate:
        if _native_refresh_busy:
            return {"accepted": True, "busy": True}
        _native_refresh_busy = True
    def work():
        global _native_refresh_busy
        try:
            result = rt.sync.refresh()
            if result.get("ok"):
                rt.add_unread(int(result.get("updateNum") or 0))
        except Exception as exc:
            log(rt.settings, "Native manual sync failed: " + type(exc).__name__)
        finally:
            with _native_refresh_gate:
                _native_refresh_busy = False
    threading.Thread(target=work, daemon=True, name="bili-native-refresh").start()
    return {"accepted": True}
