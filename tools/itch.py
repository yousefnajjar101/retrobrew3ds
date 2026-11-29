"""Pure helpers for reading itch.io ratings and genres (no network access)."""
import html
import json
import re

# Same table as tools/validate_source.py (copied: no import side effects wanted).
EXTS = {
    "gb": (".gb", ".gbc"), "gbc": (".gbc", ".gb"), "gba": (".gba",), "nes": (".nes",),
    "snes": (".sfc", ".smc"), "md": (".md", ".bin", ".gen"), "sms": (".sms",),
    "gg": (".gg",), "pce": (".pce",), "ngp": (".ngp", ".ngc"), "ws": (".ws", ".wsc"),
    "a26": (".a26", ".bin"), "lynx": (".lnx",),
}

GENRES = ["action", "adventure", "arcade", "platformer", "puzzle", "rpg", "shooter",
          "racing", "sports", "strategy", "music"]

GENRE_MAP = {
    "action": "action", "action-adventure": "adventure", "adventure": "adventure",
    "arcade": "arcade", "platform": "platformer", "platformer": "platformer",
    "puzzle": "puzzle", "rpg": "rpg", "role playing": "rpg", "role-playing": "rpg",
    "roguelike": "rpg", "roguelite": "rpg", "shooter": "shooter",
    "shoot em up": "shooter", "shoot 'em up": "shooter", "shmup": "shooter",
    "racing": "racing", "sports": "sports", "strategy": "strategy", "tactics": "strategy",
    "card game": "strategy", "rhythm": "music", "music": "music",
}

MAX_MISSES = 4

_URL_RE = re.compile(r"https?://([a-z0-9-]+)\.itch\.io/([A-Za-z0-9_.-]+)/?(?:[?#].*)?", re.I)
_RATING_RE = re.compile(r'"aggregateRating"\s*:\s*(\{[^}]*\})')
_GENRE_ROW_RE = re.compile(r"<td[^>]*>\s*Genre\s*</td>\s*<td[^>]*>(.*?)</td>", re.I | re.S)
_LINK_RE = re.compile(r"<a\b[^>]*>(.*?)</a>", re.I | re.S)
_TAG_RE = re.compile(r"<[^>]+>")
_UPLOAD_RES = (
    re.compile(r'class="name"[^>]*?\btitle="([^"]+)"'),
    re.compile(r'\btitle="([^"]+)"[^>]*?class="name"'),
)


def itch_url(website):
    """Normalise a game page URL to https://<user>.itch.io/<game>, else None."""
    if not isinstance(website, str):
        return None
    m = _URL_RE.fullmatch(website.strip())
    if not m:
        return None
    return f"https://{m.group(1).lower()}.itch.io/{m.group(2)}"


def _num(v, conv):
    try:
        return conv(v)
    except (TypeError, ValueError, OverflowError):
        return None


def parse_page(html_text):
    """Extract rating, rating count, genres and upload names from a game page."""
    out = {"r": None, "rc": None, "genres": [], "uploads": []}
    html_text = html_text if isinstance(html_text, str) else ""
    m = _RATING_RE.search(html_text)
    if m:
        try:
            obj = json.loads(m.group(1))
        except ValueError:
            obj = None
        if isinstance(obj, dict):
            r = _num(obj.get("ratingValue"), float)
            if r is not None and r == r and 0 <= r <= 5:
                out["r"] = r
            rc = obj.get("ratingCount")
            if not isinstance(rc, bool):
                rc = _num(rc, int)
                if rc is not None and rc >= 0:
                    out["rc"] = rc
    row = _GENRE_ROW_RE.search(html_text)
    if row:
        for t in _LINK_RE.findall(row.group(1)):
            t = html.unescape(_TAG_RE.sub("", t)).strip()
            if t:
                out["genres"].append(t)
    seen = set()
    for rx in _UPLOAD_RES:
        for t in rx.findall(html_text):
            t = html.unescape(t)
            if t not in seen:
                seen.add(t)
                out["uploads"].append(t)
    return out


def fits_system(uploads, sysid):
    """True if any upload has an extension used by this system (exact, case-insensitive)."""
    exts = EXTS.get(sysid)
    if not exts:
        return False
    return any(isinstance(u, str) and u.lower().endswith(exts) for u in uploads)


def map_genres(raw):
    """Map raw itch genre/tag strings onto the fixed GENRES list, in GENRES order."""
    found = set()
    for g in raw:
        if not isinstance(g, str):
            continue
        g = g.strip().lower()
        if g.startswith("event:"):
            continue
        mapped = GENRE_MAP.get(g)
        if mapped:
            found.add(mapped)
    return [g for g in GENRES if g in found]


def update_cache(cache, game_id, result, today):
    """Apply one fetch outcome to the ratings cache (in place)."""
    if result is not None:
        cache[game_id] = {"r": result["r"], "rc": result["rc"], "g": list(result["g"]),
                          "checked": today, "misses": 0}
        return
    entry = cache.get(game_id)
    if entry is None:
        return
    entry["misses"] = entry.get("misses", 0) + 1
    if entry["misses"] >= MAX_MISSES:
        del cache[game_id]
