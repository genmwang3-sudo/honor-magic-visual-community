"""底层能力：登录态保护、扫码登录、HTTP 客户端、WBI 签名、关注动态增量同步。

全部自带实现，不 import、不读取、不假设任何外部业务项目。
线程安全：FastAPI 会在工作线程中调用同步端点，故所有共享状态均加锁。
"""
from __future__ import annotations

import base64
import ctypes
import hashlib
import json
import os
import threading
import time
from ctypes import wintypes
from datetime import datetime, timezone
from pathlib import Path
from urllib.parse import urlencode, urlsplit

import httpx

from .cards import safe_cover, to_card
from .config import Settings
from .store import CardStore

API = "https://api.bilibili.com"
PASSPORT = "https://passport.bilibili.com/x/passport-login/web/qrcode/"
NAV = API + "/x/web-interface/nav"
FEED_ALL = API + "/x/polymer/web-dynamic/v1/feed/all"
FOLLOWINGS = API + "/x/relation/followings"

UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/124.0 Safari/537.36")
REFERER = "https://www.bilibili.com/"

COOKIE_KEYS = {"SESSDATA", "bili_jct", "DedeUserID", "DedeUserID__ckMd5", "buvid3", "buvid4"}
RISK_HTTP = {403, 412, 429}
RISK_CODES = {403, 412, -403, -412, -352, -111}
RISK_WORDS = ("验证码", "风控", "访问权限", "请求被拦截")
LOGIN_CODES = {-101}

MIXIN = [46, 47, 18, 2, 53, 8, 23, 32, 15, 50, 10, 31, 58, 3, 45, 35, 27, 43, 5, 49,
         33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13, 37, 48, 7, 16, 24, 55, 40, 61,
         26, 17, 0, 1, 60, 51, 30, 4, 22, 25, 54, 21, 56, 59, 6, 63, 57, 62, 11, 36,
         20, 34, 44, 52]

FEATURES = "itemOpusStyle,listOnlyfans"

_log_lock = threading.Lock()


def now_iso() -> str:
    return datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds")


def log(settings: Settings, message: str) -> None:
    line = f"[{now_iso()}] {message}"
    with _log_lock:
        try:
            settings.log_path.parent.mkdir(parents=True, exist_ok=True)
            with settings.log_path.open("a", encoding="utf-8") as fh:
                fh.write(line + "\n")
        except OSError:
            pass
        print(line, flush=True)


# ---------------------------------------------------------------- 异常
class BiliError(Exception):
    pass


class ProviderError(BiliError):
    pass


class LoginRequiredError(BiliError):
    pass


class RiskControlError(BiliError):
    pass


# ---------------------------------------------------------------- DPAPI
def protect(data: bytes, *, decrypt: bool = False) -> bytes:
    """Windows DPAPI，绑定当前 Windows 用户；非 Windows 抛错由调用方降级。"""
    if os.name != "nt":
        raise ProviderError("持久登录态需要 Windows 用户加密保护")

    class Blob(ctypes.Structure):
        _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.POINTER(ctypes.c_ubyte))]

    buffer = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
    source = Blob(len(data), buffer)
    out = Blob()
    crypt = ctypes.WinDLL("crypt32", use_last_error=True)
    function = crypt.CryptUnprotectData if decrypt else crypt.CryptProtectData
    function.argtypes = [ctypes.POINTER(Blob), ctypes.c_void_p, ctypes.c_void_p,
                         ctypes.c_void_p, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(Blob)]
    function.restype = wintypes.BOOL
    if not function(ctypes.byref(source), None, None, None, None, 1, ctypes.byref(out)):
        raise ProviderError("Windows 无法保护或读取登录态，请重新登录")
    kernel = ctypes.WinDLL("kernel32")
    kernel.LocalFree.argtypes = [ctypes.c_void_p]
    kernel.LocalFree.restype = ctypes.c_void_p
    try:
        return ctypes.string_at(out.pbData, out.cbData)
    finally:
        kernel.LocalFree(out.pbData)


# ---------------------------------------------------------------- HTTP 客户端
class BiliClient:
    """串行、低频、固定域名、遇风控即停。"""

    def __init__(self, settings: Settings):
        self.settings = settings
        self.timeout = 10
        self._lock = threading.Lock()
        self._last = 0.0

    def _throttle(self) -> None:
        elapsed = time.monotonic() - self._last
        wait = self.settings.min_interval - elapsed
        if self._last and wait > 0:
            time.sleep(wait)

    def get_json(self, url: str, params: dict | None = None,
                 cookies: dict | None = None) -> dict:
        parts = urlsplit(url)
        if (parts.scheme != "https"
                or parts.hostname not in {"api.bilibili.com", "passport.bilibili.com"}
                or parts.username or parts.port not in (None, 443)):
            raise ProviderError("登录态只能发送给固定的平台 HTTPS 接口")
        with self._lock:
            self._throttle()
            try:
                with httpx.Client(timeout=self.timeout,
                                  headers={"User-Agent": UA, "Referer": REFERER},
                                  cookies=cookies or {}) as client:
                    response = client.get(url, params=params)
            except httpx.HTTPError as exc:
                raise ProviderError(f"网络请求失败：{exc}") from None
            finally:
                self._last = time.monotonic()

        if response.status_code in RISK_HTTP:
            raise RiskControlError(f"平台返回 HTTP {response.status_code}")
        response.raise_for_status()
        if len(response.content) > 8 * 1024 * 1024:
            raise ProviderError("响应体过大，已拒绝")
        try:
            payload = response.json()
        except ValueError:
            raise RiskControlError("响应不是 JSON（疑似 WAF 拦截页），停止采集") from None
        self._check(payload)
        return payload

    @staticmethod
    def _check(payload: dict) -> None:
        code = payload.get("code")
        message = str(payload.get("message") or "")
        if code in LOGIN_CODES or "账号未登录" in message:
            raise LoginRequiredError("登录态无效或已过期，请重新扫码登录")
        if code in RISK_CODES or any(word in message for word in RISK_WORDS):
            raise RiskControlError(f"接口返回风控：code={code} message={message}")
        if code != 0:
            raise ProviderError(f"接口返回错误：code={code} message={message}")


# ---------------------------------------------------------------- WBI
def wbi_keys(client: BiliClient, cookies: dict) -> tuple[str, str]:
    """从 NAV 取实时 WBI 密钥；同时完成登录态校验。"""
    data = (client.get_json(NAV, cookies=cookies)).get("data") or {}
    if not data.get("isLogin") or not data.get("mid"):
        raise LoginRequiredError("登录已失效，请重新扫码登录")
    wbi = data.get("wbi_img") or {}
    img = Path(urlsplit(wbi.get("img_url") or "").path).stem
    sub = Path(urlsplit(wbi.get("sub_url") or "").path).stem
    if len(img + sub) != 64:
        raise ProviderError("WBI 签名密钥格式异常")
    return img, sub


def sign(params: dict, img: str, sub: str, timestamp: float | None = None) -> dict:
    key = img + sub
    if len(key) != 64:
        raise ProviderError("WBI 签名密钥格式异常")
    mixin = "".join(key[i] for i in MIXIN)[:32]
    values = {k: "".join(c for c in str(v) if c not in "!'()*") for k, v in params.items()}
    values["wts"] = str(int(time.time() if timestamp is None else timestamp))
    values = dict(sorted(values.items()))
    values["w_rid"] = hashlib.md5((urlencode(values) + mixin).encode()).hexdigest()
    return values


def fetch_feed(client: BiliClient, cookies: dict, *, offset: str | None = None,
               baseline: str | None = None, dyn_type: str = "all",
               wbi: tuple[str, str] | None = None) -> dict:
    params: dict[str, str] = {
        "timezone_offset": "-480",
        "type": dyn_type,
        "platform": "web",
        "features": FEATURES,
        "web_location": "333.1365",
    }
    if offset:
        params["offset"] = str(offset)
    if baseline and not offset:
        params["update_baseline"] = str(baseline)
    if wbi:
        params = sign(params, *wbi)
    payload = client.get_json(FEED_ALL, params=params, cookies=cookies)
    return payload.get("data") or {}


def fetch_followings(client: BiliClient, cookies: dict, mid: str,
                     wbi: tuple[str, str], *, pn: int = 1, ps: int = 50) -> list[dict]:
    """一次请求拉取关注列表（WBI 签名）。低频、串行；失败交由调用方静默降级，不重试。

    只保留卡片需要的字段；头像走与动态一致的 CDN 白名单。
    """
    params: dict[str, str] = {
        "vmid": str(mid), "pn": str(pn), "ps": str(ps),
        "order": "desc", "web_location": "333.1365",
    }
    payload = client.get_json(FOLLOWINGS, params=sign(params, *wbi), cookies=cookies)
    out: list[dict] = []
    for item in ((payload.get("data") or {}).get("list") or []):
        if not isinstance(item, dict):
            continue
        out.append({
            "mid": str(item.get("mid") or ""),
            "name": str(item.get("uname") or ""),
            "avatar": safe_cover(item.get("face")) or "",
            "sign": str(item.get("sign") or ""),
        })
    return out


# ---------------------------------------------------------------- 登录态
class Auth:
    def __init__(self, settings: Settings, client: BiliClient):
        self.settings = settings
        self.client = client
        self.cookies: dict[str, str] = {}
        self.name = ""
        self.mid = ""
        self.avatar = ""
        self.error = ""
        self._lock = threading.Lock()
        self._pending: dict | None = None
        self._load()

    def _auth_file(self) -> Path:
        return self.settings.auth_dir / ("bilibili-auth.dat" if os.name == "nt" else "cookies.json")

    def _load(self) -> None:
        path = self._auth_file()
        if not path.exists():
            return
        try:
            if path.stat().st_size > 65536:
                raise ValueError("saved state too large")
            raw = protect(path.read_bytes(), decrypt=True) if os.name == "nt" else path.read_bytes()
            saved = json.loads(raw)
            self.cookies = saved.get("cookies") or {}
            self.name = str(saved.get("name") or "")
            self.mid = str(saved.get("account") or "")
            self.avatar = str(saved.get("avatar") or "")
        except Exception as exc:
            self.error = f"读取登录态失败：{exc}，请重新扫码登录"

    @property
    def saved(self) -> bool:
        return bool(self.cookies.get("SESSDATA"))

    def status(self) -> dict:
        return {
            "loggedIn": self.saved,
            "name": self.name or None,
            "mid": self.mid or None,
            "avatar": safe_cover(self.avatar) or None,
            "message": self.error or ("已保存登录态" if self.saved else "尚未登录"),
        }

    def _save(self, cookies: dict, nav_data: dict) -> None:
        cookies = {k: str(v) for k, v in cookies.items() if k in COOKIE_KEYS and v}
        if not cookies.get("SESSDATA"):
            raise ProviderError("未取得 SESSDATA")
        saved = {"cookies": cookies, "name": str(nav_data.get("uname") or ""),
                 "account": str(nav_data.get("mid") or ""),
                 "avatar": str(nav_data.get("face") or "")}
        raw = json.dumps(saved, ensure_ascii=False).encode("utf-8")
        path = self._auth_file()
        path.parent.mkdir(parents=True, exist_ok=True)
        data = protect(raw) if os.name == "nt" else raw
        tmp = path.with_suffix(".pending")
        tmp.write_bytes(data)
        tmp.replace(path)
        if os.name != "nt":
            try:
                os.chmod(path, 0o600)
            except OSError:
                pass
        self.cookies, self.name, self.mid = cookies, saved["name"], saved["account"]
        self.avatar, self.error = saved["avatar"], ""

    def validate(self) -> dict:
        data = (self.client.get_json(NAV, cookies=self.cookies)).get("data") or {}
        if not data.get("isLogin") or not data.get("mid"):
            raise LoginRequiredError("登录态无效或已过期，请重新扫码登录")
        return data

    def qrcode(self) -> dict:
        """申请二维码，返回 {image: dataURI, expiresIn: 180}。"""
        with self._lock:
            if self._pending and time.monotonic() - self._pending["created"] < 3:
                raise ProviderError("二维码申请过于频繁，请稍后再试")
            self._close_pending_locked()
            session = httpx.Client(timeout=15, headers={"User-Agent": UA, "Referer": REFERER})
            try:
                response = session.get(PASSPORT + "generate")
                response.raise_for_status()
                payload = response.json()
                if payload.get("code") != 0:
                    raise ProviderError("二维码申请失败")
                data = payload.get("data") or {}
                url, key = data.get("url"), data.get("qrcode_key")
                if not url or not key:
                    raise ProviderError("二维码申请返回异常")
                parts = urlsplit(url)
                if parts.scheme != "https" or not (parts.hostname or "").endswith(".bilibili.com"):
                    raise ProviderError("二维码登录地址异常")
                from .qr_png import encode_png
                image = encode_png(url)
                self._pending = {"key": key, "created": time.monotonic(),
                                 "last_poll": 0.0, "session": session}
                return {"image": "data:image/png;base64," + base64.b64encode(image).decode("ascii"),
                        "expiresIn": 180}
            except (httpx.HTTPError, ValueError, KeyError, ImportError) as exc:
                session.close()
                raise ProviderError(f"二维码申请失败：{exc}") from None

    def poll(self) -> dict:
        with self._lock:
            pending = self._pending
            if not pending or time.monotonic() - pending["created"] > 180:
                self._close_pending_locked()
                return {"status": "expired"}
            if time.monotonic() - pending["last_poll"] < 2:
                return {"status": "waiting"}
            pending["last_poll"] = time.monotonic()
            try:
                response = pending["session"].get(PASSPORT + "poll",
                                                  params={"qrcode_key": pending["key"]})
                response.raise_for_status()
                payload = response.json()
                if payload.get("code") != 0:
                    raise ProviderError("扫码状态读取失败")
                code = (payload.get("data") or {}).get("code")
                if code == 0:
                    cookies = {c.name: c.value for c in pending["session"].cookies.jar
                               if (c.domain or "").lstrip(".") in {"bilibili.com", "passport.bilibili.com"}}
                    if not cookies.get("SESSDATA"):
                        raise ProviderError("扫码成功但未获得登录态，请重新申请二维码")
                    nav_data = (self.client.get_json(NAV, cookies=cookies)).get("data") or {}
                    if not nav_data.get("isLogin") or not nav_data.get("mid"):
                        raise LoginRequiredError("登录校验失败，请重新扫码")
                    self._save(cookies, nav_data)
                    self._close_pending_locked()
                    return {"status": "ok", **self.status()}
                status = {86038: "expired", 86090: "scanned", 86101: "waiting"}.get(code, "error")
                if status == "expired":
                    self._close_pending_locked()
                return {"status": status}
            except (httpx.HTTPError, ValueError) as exc:
                raise ProviderError(f"扫码状态读取失败：{exc}") from None

    def _close_pending_locked(self) -> None:
        if self._pending:
            try:
                self._pending["session"].close()
            except Exception:
                pass
            self._pending = None

    def logout(self) -> None:
        with self._lock:
            self.cookies, self.name, self.mid, self.avatar, self.error = {}, "", "", "", ""
            self._close_pending_locked()
            self._auth_file().unlink(missing_ok=True)

    def close(self) -> None:
        with self._lock:
            self._close_pending_locked()


# ---------------------------------------------------------------- 同步服务
class SyncService:
    def __init__(self, settings: Settings, auth: Auth, client: BiliClient, store: CardStore):
        self.settings = settings
        self.auth = auth
        self.client = client
        self.store = store
        self._lock = threading.Lock()

    def cooldown_remaining(self) -> int:
        raw = self.store.get_state("cooldown_until")
        if not raw:
            return 0
        try:
            return max(0, int(float(raw) - time.time()))
        except ValueError:
            return 0

    def refresh(self, pages: int | None = None, full: bool = False) -> dict:
        """增量拉取关注动态 -> 生成卡片 -> 幂等入库。返回本轮统计。"""
        with self._lock:
            result = {"ok": False, "fetched": 0, "added": 0, "pages": 0,
                      "updateNum": 0, "baseline": None, "reason": None}
            if not self.auth.saved:
                result["reason"] = "not-logged-in"
                return result
            remaining = self.cooldown_remaining()
            if remaining:
                result["reason"] = f"cooldown:{remaining}"
                return result

            pages = max(1, min(pages or self.settings.max_pages, self.settings.max_pages))
            baseline = None if full else self.store.get_state("update_baseline")
            collected: list[dict] = []
            offset: str | None = None
            new_baseline = baseline or ""
            collected_at = now_iso()

            try:
                wbi = wbi_keys(self.client, self.auth.cookies)  # 同时校验登录态
                for page in range(pages):
                    data = fetch_feed(self.client, self.auth.cookies, offset=offset,
                                      baseline=baseline if page == 0 else None,
                                      dyn_type=self.settings.feed_type, wbi=wbi)
                    items = data.get("items") or []
                    if not items:
                        log(self.settings, f"第 {page + 1} 页无数据，停止翻页")
                        break
                    if page == 0:
                        new_baseline = str(data.get("update_baseline")
                                           or items[0].get("id_str") or new_baseline)
                        result["updateNum"] = int(data.get("update_num") or 0)
                    collected.extend(items)
                    offset = str(data.get("offset") or "")
                    result["pages"] = page + 1
                    log(self.settings, f"第 {page + 1} 页：{len(items)} 条，"
                                       f"update_num={data.get('update_num')}，has_more={data.get('has_more')}")
                    if not data.get("has_more") or not offset:
                        break
            except RiskControlError as exc:
                self.store.set_state("cooldown_until",
                                     str(time.time() + self.settings.cooldown_seconds))
                log(self.settings, f"命中风控，停止本轮并冷却 {self.settings.cooldown_seconds} 秒：{exc}")
                result["reason"] = "risk-control"
            except LoginRequiredError as exc:
                log(self.settings, f"登录态失效：{exc}")
                result["reason"] = "login-required"
            except ProviderError as exc:
                log(self.settings, f"采集失败：{exc}")
                result["reason"] = "provider-error"

            cards = [to_card(item, collected_at) for item in collected if item.get("id_str")]
            result["fetched"] = len(cards)
            result["added"] = self.store.upsert_many(cards)
            if new_baseline:
                self.store.set_state("update_baseline", new_baseline)
            self.store.set_state("last_sync_at", now_iso())
            result["baseline"] = new_baseline or None
            result["ok"] = result["reason"] is None
            log(self.settings, f"本轮取回 {result['fetched']} 条，新增 {result['added']} 条，"
                               f"累计 {self.store.count()} 条")
            return result

    def refresh_following(self) -> dict:
        """低频拉取关注列表并缓存到 state（登录成功后触发一次，后台线程串行执行）。

        与动态同步同一套节流/风控规则：遇风控或登录失效立即停止、不重试。
        失败时保留上一次缓存，卡片仍可用已有动态数据展示。
        """
        if not self.auth.saved or not self.auth.mid:
            return {"ok": False, "reason": "not-logged-in"}
        with self._lock:
            try:
                wbi = wbi_keys(self.client, self.auth.cookies)
                items = fetch_followings(self.client, self.auth.cookies,
                                         self.auth.mid, wbi)
            except (RiskControlError, LoginRequiredError, ProviderError) as exc:
                log(self.settings, f"关注列表拉取跳过：{exc}")
                return {"ok": False, "reason": "provider-error"}
            self.store.set_state("following", json.dumps(items, ensure_ascii=False, separators=(",", ":")))
            self.store.set_state("following_at", now_iso())
            log(self.settings, f"关注列表已缓存：{len(items)} 位 UP 主")
            return {"ok": True, "count": len(items)}

    def start_background(self, stop_event: threading.Event) -> threading.Thread:
        """低频后台轮询；可通过 stop_event 立即停止。"""
        def loop():
            while not stop_event.wait(self.settings.poll_minutes * 60):
                try:
                    self.refresh()
                except Exception as exc:  # 后台线程不得因单轮异常退出
                    log(self.settings, f"后台轮询异常：{exc}")

        thread = threading.Thread(target=loop, name="bili-card-poller", daemon=True)
        thread.start()
        return thread
