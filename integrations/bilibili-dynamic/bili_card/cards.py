"""卡片模型：把 B 站原始动态整理成结构化业务卡片，并构造可点击跳转链接。

本模块只依赖标准库，是「另立有版本的业务接口」的数据契约核心。
任何进入卡片的 URL 都必须经过域名白名单，缺失时按类型 + 资源 ID 兜底。
"""
from __future__ import annotations

import html
import re
from datetime import datetime, timezone
from urllib.parse import urlsplit

TYPE_LABELS = {
    "DYNAMIC_TYPE_AV": "视频投稿",
    "DYNAMIC_TYPE_PGC": "番剧剧集",
    "DYNAMIC_TYPE_UGC_SEASON": "合集更新",
    "DYNAMIC_TYPE_WORD": "文字",
    "DYNAMIC_TYPE_DRAW": "图文",
    "DYNAMIC_TYPE_ARTICLE": "专栏",
    "DYNAMIC_TYPE_MUSIC": "音频",
    "DYNAMIC_TYPE_LIVE": "直播",
    "DYNAMIC_TYPE_LIVE_RCMD": "开播提醒",
    "DYNAMIC_TYPE_MEDIALIST": "合集",
    "DYNAMIC_TYPE_FORWARD": "转发",
    "DYNAMIC_TYPE_COMMON_SQUARE": "分享",
    "DYNAMIC_TYPE_COURSES_SEASON": "课程",
    "DYNAMIC_TYPE_NONE": "已失效",
}

MAJOR_KEYS = ("archive", "opus", "article", "pgc", "live", "live_rcmd", "medialist",
              "ugc_season", "courses_season", "music", "common", "draw", "forward",
              "blocked", "none")


# ---------------------------------------------------------------- URL 白名单
def safe_url(value) -> str | None:
    """外链白名单：仅 https、仅 bilibili.com / *.bilibili.com / b23.tv。"""
    if not isinstance(value, str) or not value.strip():
        return None
    url = value.strip()
    if url.startswith("//"):
        url = "https:" + url
    if not url.startswith("https://"):
        return None
    try:
        parts = urlsplit(url)
        host = (parts.hostname or "").lower()
        port = parts.port
    except ValueError:
        return None
    if parts.username or (port not in (None, 443)):
        return None
    if host == "bilibili.com" or host.endswith(".bilibili.com") or host == "b23.tv":
        return url
    return None


def safe_cover(value) -> str | None:
    """封面/头像白名单比普通外链更窄，只允许图片 CDN 域。"""
    if not isinstance(value, str) or not value.strip():
        return None
    url = value.strip()
    if url.startswith("//"):
        url = "https:" + url
    if not url.startswith("https://"):
        return None
    try:
        parts = urlsplit(url)
        host = (parts.hostname or "").lower()
    except ValueError:
        return None
    if parts.username:
        return None
    if host in {"hdslb.com", "bilibili.com"} or host.endswith(".hdslb.com") or host.endswith(".bilibili.com"):
        return url
    return None


# ---------------------------------------------------------------- 通用工具
def g(obj, *keys, default=None):
    cur = obj
    for key in keys:
        if not isinstance(cur, dict):
            return default
        cur = cur.get(key)
    return default if cur is None else cur


def digits(value) -> str:
    text = str(value or "").strip()
    return text if text.isdigit() else ""


def iso_time(ts: int | float | None) -> str:
    if not ts:
        return ""
    try:
        return datetime.fromtimestamp(float(ts), timezone.utc).astimezone().isoformat(timespec="seconds")
    except (ValueError, OSError, OverflowError):
        return ""


# ---------------------------------------------------------------- 跳转构造
def fallback_url(item: dict) -> tuple[str | None, str]:
    """接口未给 jump_url 时，按动态类型 + 资源 ID 兜底构造。"""
    dyn_type = item.get("type")
    major = g(item, "modules", "module_dynamic", "major", default={}) or {}
    basic = item.get("basic") or {}
    rid = str(basic.get("rid_str") or "")
    dyn_id = str(item.get("id_str") or "")

    if dyn_type in {"DYNAMIC_TYPE_AV", "DYNAMIC_TYPE_UGC_SEASON"}:
        bvid = str(g(major, "archive", "bvid") or g(major, "ugc_season", "bvid") or "")
        aid = digits(g(major, "archive", "aid")) or digits(rid)
        if re.fullmatch(r"BV[0-9A-Za-z]{10}", bvid):
            return f"https://www.bilibili.com/video/{bvid}", "打开视频"
        if aid:
            return f"https://www.bilibili.com/video/av{aid}", "打开视频"
    elif dyn_type == "DYNAMIC_TYPE_ARTICLE":
        cv = digits(g(major, "article", "id")) or digits(rid)
        if cv:
            return f"https://www.bilibili.com/read/cv{cv}", "打开专栏"
    elif dyn_type in {"DYNAMIC_TYPE_LIVE", "DYNAMIC_TYPE_LIVE_RCMD"}:
        room = digits(g(major, "live", "id")) or digits(rid)
        if room:
            return f"https://live.bilibili.com/{room}", "进入直播间"
    elif dyn_type == "DYNAMIC_TYPE_PGC":
        ep = digits(g(major, "pgc", "epid")) or digits(g(major, "pgc", "ep_id")) or digits(rid)
        ss = digits(g(major, "pgc", "season_id"))
        if ep:
            return f"https://www.bilibili.com/bangumi/play/ep{ep}", "打开剧集"
        if ss:
            return f"https://www.bilibili.com/bangumi/play/ss{ss}", "打开番剧"
    elif dyn_type == "DYNAMIC_TYPE_MEDIALIST":
        ml = digits(g(major, "medialist", "id")) or digits(rid)
        if ml:
            return f"https://www.bilibili.com/medialist/detail/ml{ml}", "打开合集"
    elif dyn_type == "DYNAMIC_TYPE_MUSIC":
        au = digits(g(major, "music", "id")) or digits(rid)
        if au:
            return f"https://www.bilibili.com/audio/au{au}", "打开音频"
    elif dyn_type == "DYNAMIC_TYPE_COURSES_SEASON":
        ss = digits(g(major, "courses_season", "season_id"))
        if ss:
            return f"https://www.bilibili.com/cheese/play/ss{ss}", "打开课程"

    if dyn_id:
        return f"https://www.bilibili.com/opus/{dyn_id}", "打开动态"
    return None, "打开动态"


def links_for(item: dict, depth: int = 0) -> tuple[str | None, str]:
    """优先接口 jump_url -> 转发递归 orig -> 类型兜底。"""
    if not isinstance(item, dict) or depth > 3:
        return None, "打开动态"
    major = g(item, "modules", "module_dynamic", "major", default={}) or {}
    for key in MAJOR_KEYS:
        node = major.get(key)
        if isinstance(node, dict):
            url = safe_url(node.get("jump_url"))
            if url:
                return url, "打开内容"
    orig = item.get("orig")
    if item.get("type") == "DYNAMIC_TYPE_FORWARD" and isinstance(orig, dict):
        url, label = links_for(orig, depth + 1)
        if url:
            return url, label
    return fallback_url(item)


# ---------------------------------------------------------------- 字段提取
def pick_title(major: dict) -> str:
    for key in ("archive", "article", "pgc", "live", "live_rcmd", "medialist",
                "ugc_season", "music", "common", "courses_season", "opus"):
        value = g(major, key, "title")
        if value:
            return str(value)
    return ""


def pick_text(dynamic: dict, major: dict) -> str:
    desc = dynamic.get("desc") or {}
    text = desc.get("text") if isinstance(desc, dict) else None
    if not text:
        text = g(major, "opus", "summary", "text")
    if not text:
        text = g(major, "archive", "desc")
    if not text:
        text = g(major, "article", "desc")
    return str(text or "").strip()


def pick_cover(major: dict) -> str:
    candidates = []
    for key in ("archive", "pgc", "live", "live_rcmd", "medialist", "ugc_season",
                "music", "common", "courses_season"):
        candidates.append(g(major, key, "cover"))
    covers = g(major, "article", "covers", default=[]) or []
    if covers:
        candidates.append(covers[0])
    for pic in (g(major, "opus", "pics", default=[]) or [])[:1]:
        candidates.append((pic.get("url") or pic.get("src")) if isinstance(pic, dict) else None)
    for pic in (g(major, "draw", "items", default=[]) or [])[:1]:
        candidates.append(pic.get("src") if isinstance(pic, dict) else None)
    for candidate in candidates:
        url = safe_cover(candidate)
        if url:
            return url
    return ""


# ---------------------------------------------------------------- 卡片构造
def to_card(item: dict, collected_at: str) -> dict:
    """一条原始动态 -> 一张结构化卡片（Magic.BilibiliDynamic.Card/1）。"""
    modules = item.get("modules") or {}
    author = modules.get("module_author") or {}
    dynamic = modules.get("module_dynamic") or {}
    major = dynamic.get("major") or {}
    stat = modules.get("module_stat") or {}
    basic = item.get("basic") or {}
    dyn_id = str(item.get("id_str") or "")
    dyn_type = str(item.get("type") or "DYNAMIC_TYPE_NONE")
    jump_url, jump_label = links_for(item)
    dyn_url = f"https://t.bilibili.com/{dyn_id}" if dyn_id else ""
    mid = str(author.get("mid") or "")

    orig = item.get("orig") if isinstance(item.get("orig"), dict) else {}
    orig_id = str(orig.get("id_str") or "")
    origin = None
    if orig_id:
        origin = {
            "id": orig_id,
            "author": str(g(orig, "modules", "module_author", "name", default="") or ""),
            "dynamic": f"https://t.bilibili.com/{orig_id}",
        }

    pub_ts = int(author.get("pub_ts") or 0)
    return {
        "id": dyn_id,
        "type": dyn_type,
        "typeLabel": TYPE_LABELS.get(dyn_type, dyn_type.replace("DYNAMIC_TYPE_", "") or "未知"),
        "visible": bool(item.get("visible", True)),
        "title": pick_title(major),
        "text": pick_text(dynamic, major),
        "cover": pick_cover(major),
        "author": {
            "id": mid,
            "name": str(author.get("name") or ""),
            "avatar": safe_cover(author.get("face")) or "",
            "spaceUrl": f"https://space.bilibili.com/{mid}" if mid.isdigit() else "",
        },
        "publishedTs": pub_ts,
        "publishedAt": iso_time(pub_ts),
        "publishedText": str(author.get("pub_time") or ""),
        "action": str(author.get("pub_action") or ""),
        "metrics": {
            "like": int(g(stat, "like", "count", default=0) or 0),
            "comment": int(g(stat, "comment", "count", default=0) or 0),
            "forward": int(g(stat, "forward", "count", default=0) or 0),
        },
        "links": {
            "dynamic": dyn_url,
            "content": jump_url or "",
            "contentLabel": jump_label,
        },
        "origin": origin,
        "collectedAt": collected_at,
        "commentId": str(basic.get("comment_id_str") or ""),
        "rid": str(basic.get("rid_str") or ""),
    }


def card_html(card: dict) -> str:
    """单张卡片的 HTML 片段（供 /api/v1/cards.html 与内置预览复用）。"""
    e = lambda v: html.escape(str(v or ""), quote=True)
    jump = safe_url(card.get("links", {}).get("content"))
    dyn = safe_url(card.get("links", {}).get("dynamic"))
    author = card.get("author") or {}
    space = safe_url(author.get("spaceUrl"))
    avatar = safe_cover(author.get("avatar"))
    cover = safe_cover(card.get("cover"))
    label = card.get("typeLabel") or ""
    metrics = card.get("metrics") or {}
    origin = card.get("origin") or {}

    out = [f'<article class="bdc-card" data-type="{e(label)}" '
           f'data-id="{e(card.get("id"))}" data-href="{e(jump or dyn or "")}" '
           f'onclick="bdcOpen(this.dataset.href)">']
    out.append('<div class="bdc-row">')
    if avatar:
        out.append(f'<img class="bdc-avatar" src="{e(avatar)}" alt="" loading="lazy" '
                   f'onerror="this.style.display=\'none\'">')
    name = e(author.get("name"))
    if space:
        out.append(f'<a class="bdc-author" href="{e(space)}" target="_blank" '
                   f'rel="noopener noreferrer" onclick="event.stopPropagation()">{name}</a>')
    else:
        out.append(f'<span class="bdc-author">{name}</span>')
    out.append(f'<span class="bdc-time">{e(card.get("publishedText"))}</span></div>')
    out.append(f'<div><span class="bdc-badge">{e(label)}</span>'
               f'<span class="bdc-action">{e(card.get("action"))}</span></div>')
    if card.get("title"):
        out.append(f'<h2 class="bdc-title">{e(card.get("title"))}</h2>')
    if card.get("text"):
        out.append(f'<div class="bdc-text">{e(card.get("text"))}</div>')
    if cover:
        out.append(f'<img class="bdc-cover" src="{e(cover)}" alt="" loading="lazy" '
                   f'onerror="this.style.display=\'none\'">')
    if origin.get("author"):
        out.append(f'<div class="bdc-origin">转发自 @{e(origin.get("author"))}</div>')
    out.append('<div class="bdc-metrics">'
               f'<span>点赞 {e(metrics.get("like"))}</span>'
               f'<span>评论 {e(metrics.get("comment"))}</span>'
               f'<span>转发 {e(metrics.get("forward"))}</span></div>')
    out.append('<footer class="bdc-footer">')
    if jump:
        out.append(f'<a class="bdc-pill bdc-primary" href="{e(jump)}" target="_blank" '
                   f'rel="noopener noreferrer" onclick="event.stopPropagation()">'
                   f'{e(card.get("links", {}).get("contentLabel") or "打开内容")}</a>')
    if dyn:
        out.append(f'<a class="bdc-pill" href="{e(dyn)}" target="_blank" '
                   f'rel="noopener noreferrer" onclick="event.stopPropagation()">动态原页</a>')
    out.append('</footer></article>')
    return "\n".join(out)


CARD_FRAGMENT_CSS = """
.bdc-list{--bdc-bg:#f6f7f9;--bdc-card:#fff;--bdc-fg:#1f2329;--bdc-sub:#8a9099;
--bdc-line:#e6e8eb;--bdc-accent:#fb7299;--bdc-chip:#f1f2f4;
font:14px/1.6 -apple-system,BlinkMacSystemFont,"Segoe UI","Microsoft YaHei",sans-serif;
color:var(--bdc-fg);background:var(--bdc-bg);padding:12px}
@media(prefers-color-scheme:dark){.bdc-list{--bdc-bg:#14161a;--bdc-card:#1d2026;
--bdc-fg:#e7e9ea;--bdc-sub:#9aa0a8;--bdc-line:#2c3037;--bdc-chip:#292d34}}
.bdc-card{background:var(--bdc-card);border:1px solid var(--bdc-line);border-radius:12px;
padding:16px;margin-bottom:14px;cursor:pointer;transition:transform .15s,border-color .15s}
.bdc-card:hover{transform:translateY(-2px);border-color:var(--bdc-accent)}
.bdc-row{display:flex;align-items:center;gap:10px;margin-bottom:10px}
.bdc-avatar{width:38px;height:38px;border-radius:50%;object-fit:cover;background:var(--bdc-chip)}
.bdc-author{font-weight:600;text-decoration:none;color:var(--bdc-fg)}
.bdc-author:hover{color:var(--bdc-accent)}
.bdc-time{color:var(--bdc-sub);font-size:12px;margin-left:auto}
.bdc-badge{display:inline-block;background:var(--bdc-chip);color:var(--bdc-accent);
border-radius:5px;padding:1px 8px;font-size:11px;margin-right:8px}
.bdc-action,.bdc-origin{color:var(--bdc-sub);font-size:12px}
.bdc-title{font-size:15px;margin:6px 0 8px;font-weight:600}
.bdc-text{white-space:pre-wrap;word-break:break-word;display:-webkit-box;
-webkit-line-clamp:4;-webkit-box-orient:vertical;overflow:hidden}
.bdc-cover{width:100%;max-height:260px;object-fit:cover;border-radius:8px;margin:10px 0}
.bdc-origin{margin-top:8px}
.bdc-metrics{color:var(--bdc-sub);font-size:12px;margin-top:10px;display:flex;gap:16px}
.bdc-footer{margin-top:14px;display:flex;gap:8px;flex-wrap:wrap}
.bdc-pill{display:inline-block;text-decoration:none;font-size:12px;padding:6px 14px;
border-radius:8px;border:1px solid var(--bdc-line);color:var(--bdc-fg);background:var(--bdc-chip)}
.bdc-pill.bdc-primary{background:var(--bdc-accent);border-color:var(--bdc-accent);color:#fff}
.bdc-pill:hover{opacity:.85}
.bdc-empty{text-align:center;color:var(--bdc-sub);padding:40px 0}
"""

CARD_FRAGMENT_JS = """
function bdcOpen(u){if(u)window.open(u,'_blank','noopener,noreferrer');}
"""


# ---------------------------------------------------------------- 卡片快照契约
# card.bilibili.dynamic/v1：直接对应社区版 2 行 × 4 列 bilibili 关注动态卡片
# 模仿原型里 card.media/v1 的「统一契约 + provider 优先级 + 读不到就降级」模式。
SNAPSHOT_SCHEMA = "card.bilibili.dynamic/v1"

TAG_MAP = {
    "DYNAMIC_TYPE_AV": ("video", "视频"),
    "DYNAMIC_TYPE_UGC_SEASON": ("video", "合集"),
    "DYNAMIC_TYPE_MEDIALIST": ("video", "合集"),
    "DYNAMIC_TYPE_PGC": ("video", "番剧"),
    "DYNAMIC_TYPE_LIVE": ("live", "直播中"),
    "DYNAMIC_TYPE_LIVE_RCMD": ("live", "开播"),
    "DYNAMIC_TYPE_ARTICLE": ("article", "专栏"),
    "DYNAMIC_TYPE_MUSIC": ("dynamic", "音频"),
    "DYNAMIC_TYPE_FORWARD": ("dynamic", "转发"),
    "DYNAMIC_TYPE_DRAW": ("dynamic", "图文"),
    "DYNAMIC_TYPE_WORD": ("dynamic", "动态"),
    "DYNAMIC_TYPE_COMMON_SQUARE": ("dynamic", "分享"),
    "DYNAMIC_TYPE_COURSES_SEASON": ("dynamic", "课程"),
}

AVATAR_COLORS = [
    ("#fb7299", "#f9a8c0"), ("#5b8cff", "#8fb6ff"), ("#ffab4a", "#ffd08a"),
    ("#59c9a5", "#9ae3c8"), ("#a887f5", "#d0beff"), ("#f26d6d", "#ffb0a8"),
    ("#3fb0d8", "#9adcf0"), ("#e08b3c", "#ffc98a"),
]


def _avatar_color(seed: str) -> tuple[str, str]:
    return AVATAR_COLORS[sum(seed.encode("utf-8", "replace")) % len(AVATAR_COLORS)]


def row_from_card(card: dict) -> dict:
    """完整卡片 -> 2×4 卡片里的一行（精简、可直接渲染、带跳转）。"""
    author = card.get("author") or {}
    links = card.get("links") or {}
    name = str(author.get("name") or "UP 主")
    tag, tag_label = TAG_MAP.get(card.get("type"), ("dynamic", "动态"))
    text = str(card.get("title") or "").strip() or str(card.get("text") or "").strip()
    text = " ".join(text.split())
    href = safe_url(links.get("content")) or safe_url(links.get("dynamic")) or ""
    a, b = _avatar_color(str(card.get("id") or name))
    return {
        "id": card.get("id") or "",
        "author": name,
        "avatarText": name[:1] or "B",
        "avatarUrl": safe_cover(author.get("avatar")) or "",
        "avatarColor": [a, b],
        "tag": tag,
        "tagLabel": tag_label,
        "text": text,
        "href": href,
        "dynamicHref": safe_url(links.get("dynamic")) or "",
        "when": str(card.get("publishedText") or ""),
    }


def build_snapshot(cards: list[dict], *, unread: int, updated_at: str,
                   updated_text: str, row_limit: int = 4,
                   account: dict | None = None) -> dict:
    rows = [row_from_card(c) for c in cards[:row_limit]]
    authors = {(c.get("author") or {}).get("name") or "" for c in cards}
    shown = {r["author"] for r in rows}
    return {
        "schema": SNAPSHOT_SCHEMA,
        "source": "bili-dynamic-card",
        "updatedAt": updated_at,
        "updatedText": updated_text or "刚刚更新",
        "unread": max(0, int(unread)),
        "total": len(cards),
        "remainingUp": max(0, len(authors - shown)),
        "items": rows,
        "moreUrl": "https://t.bilibili.com/",
        "moreLabel": "查看全部动态 ›",
        # 登录状态：登录完成后卡片可直接显示账号头像与昵称（新增字段，旧客户端忽略）
        "account": account or {"loggedIn": False, "name": None,
                               "mid": None, "avatar": None},
    }


# ---------------------------------------------------------------- 关注账号契约
# card.bilibili.following/v1：关注账号的头像 + 状态（从本地动态聚合，零额外请求）
FOLLOWING_SCHEMA = "card.bilibili.following/v1"


def build_following(cards: list[dict], following: list[dict], *,
                    updated_text: str = "", row_limit: int = 4,
                    account: dict | None = None, updates_only: bool = False) -> dict:
    """关注列表（含真实头像）+ 每个账号的最新动态状态。

    状态只依据本地已同步的动态判断，不额外请求 B 站，符合低频/风控边界：
      live = 最近一条是开播类动态；new = 有近期动态；idle = 暂无新动态。
    """
    latest_mid: dict[str, dict] = {}
    latest_name: dict[str, dict] = {}
    legacy_name: dict[str, dict] = {}
    for card in cards:  # recent() 已按时间倒序，首次出现即最新
        author = card.get("author") or {}
        mid, name = digits(author.get("mid")), str(author.get("name") or "")
        if mid:
            latest_mid.setdefault(mid, card)
        elif name:
            legacy_name.setdefault(name, card)
        if name:
            latest_name.setdefault(name, card)

    rows = []
    for item in following:
        entry = item if isinstance(item, dict) else {}
        mid, name = digits(entry.get("mid")), str(entry.get("name") or "")
        # A real MID is authoritative. Nicknames are a compatibility fallback
        # only when either side of an older snapshot has no MID.
        card = (latest_mid.get(mid) or legacy_name.get(name)) if mid else latest_name.get(name)
        if updates_only and not card:
            continue
        if card:
            live = card.get("type") in {"DYNAMIC_TYPE_LIVE", "DYNAMIC_TYPE_LIVE_RCMD"}
            status = "live" if live else "new"
            label = "直播中" if live else "有更新"
            text = str(card.get("title") or card.get("text") or card.get("typeLabel") or label).strip()
            text = " ".join(text.split())
            links = card.get("links") or {}
            href = safe_url(links.get("content")) or safe_url(links.get("dynamic")) or ""
            when = str(card.get("publishedText") or "")
        else:
            status, label, text, href, when = "idle", "暂无新动态", "", "", ""
        rows.append({
            "mid": str(entry.get("mid") or ""),
            "name": name or "UP 主",
            "avatar": safe_cover(entry.get("avatar")) or "",
            "sign": str(entry.get("sign") or ""),
            "status": status,
            "statusLabel": label,
            "text": text,
            "when": when,
            "href": href,
        })

    return {
        "schema": FOLLOWING_SCHEMA,
        "source": "bili-dynamic-card",
        "updatedText": updated_text or "刚刚更新",
        "account": account or {"loggedIn": False, "name": None,
                               "mid": None, "avatar": None},
        "total": len(following),
        "remaining": max(0, len(rows) - row_limit),
        "items": rows[:row_limit],
        "moreUrl": "https://space.bilibili.com/",
        "moreLabel": "查看全部关注 ›",
    }


# 全链路读不到服务时使用的示意数据（与原型一致，虚构内容，不依赖外部资源）
SAMPLE_SNAPSHOT = {
    "schema": SNAPSHOT_SCHEMA,
    "source": "sample",
    "updatedAt": "",
    "updatedText": "示例数据",
    "unread": 12,
    "total": 6,
    "remainingUp": 2,
    "items": [
        {"id": "sample-1", "author": "像素工坊", "avatarText": "像", "avatarUrl": "",
         "avatarColor": ["#fb7299", "#f9a8c0"], "tag": "video", "tagLabel": "视频",
         "text": "这期我们把桌面完全重做了一遍", "href": "https://www.bilibili.com/",
         "dynamicHref": "https://t.bilibili.com/", "when": "3分钟前"},
        {"id": "sample-2", "author": "阿测的实验室", "avatarText": "阿", "avatarUrl": "",
         "avatarColor": ["#5b8cff", "#8fb6ff"], "tag": "live", "tagLabel": "直播中",
         "text": "周末装机：从零装一台静音主机", "href": "https://live.bilibili.com/",
         "dynamicHref": "https://t.bilibili.com/", "when": "18分钟前"},
        {"id": "sample-3", "author": "小林放映室", "avatarText": "小", "avatarUrl": "",
         "avatarColor": ["#ffab4a", "#ffd08a"], "tag": "article", "tagLabel": "专栏",
         "text": "一期讲透：为什么屏幕会偏色", "href": "https://www.bilibili.com/read/home",
         "dynamicHref": "https://t.bilibili.com/", "when": "1小时前"},
        {"id": "sample-4", "author": "三分钟热度", "avatarText": "三", "avatarUrl": "",
         "avatarColor": ["#59c9a5", "#9ae3c8"], "tag": "dynamic", "tagLabel": "动态",
         "text": "新桌面截图，喜欢的自取", "href": "https://t.bilibili.com/",
         "dynamicHref": "https://t.bilibili.com/", "when": "2小时前"},
    ],
    "moreUrl": "https://t.bilibili.com/",
    "moreLabel": "查看全部动态 ›",
}
