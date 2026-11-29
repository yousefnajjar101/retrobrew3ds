#!/usr/bin/env python3
"""
Validate a RetroBrew source catalog against the rules the 3DS app applies to
untrusted (non-official) catalogs. See docs/SOURCE_FORMAT.md.

  python tools/validate_source.py <catalog.json | https://url> [--check-urls] [--trusted]

Prints one line per problem. Exit 0 = clean, 1 = problems found.
--trusted skips the length caps (the official catalog is built by our own tool and
may exceed the caps the app puts on untrusted catalogs).
"""
import argparse, json, os, re, sys, urllib.request

# Fixed genre list. Prefer tools/itch.py (single source of truth); this script is also
# downloaded on its own, so keep an inline copy (a test checks the two are equal).
FALLBACK_GENRES = ["action", "adventure", "arcade", "platformer", "puzzle", "rpg", "shooter",
                   "racing", "sports", "strategy", "music"]
try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from itch import GENRES
except Exception:
    GENRES = FALLBACK_GENRES
MAX_GENRES = 4

MAX_BYTES = 8 * 1024 * 1024
MAX_GAMES = 5000
REQUIRED = ("id", "t", "s", "u", "f", "l")
EXTS = {
    "gb": (".gb", ".gbc"), "gbc": (".gbc", ".gb"), "gba": (".gba",), "nes": (".nes",),
    "snes": (".sfc", ".smc"), "md": (".md", ".bin", ".gen"), "sms": (".sms",),
    "gg": (".gg",), "pce": (".pce",), "ngp": (".ngp", ".ngc"), "ws": (".ws", ".wsc"),
    "a26": (".a26", ".bin"), "lynx": (".lnx",),
}
CAPS = {"t": 60, "d": 48, "l": 24, "x": 280, "u": 500, "f": 64}
ID_RE = re.compile(r"[A-Za-z0-9._-]{1,64}")
FILE_RE = re.compile(r"[A-Za-z0-9._-]+")
UA = {"User-Agent": "retrobrew-validate/1"}


def fetch(src):
    if re.match(r"https?://", src, re.I):
        req = urllib.request.Request(src, headers=UA)
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.read(MAX_BYTES + 1)
    with open(src, "rb") as f:
        return f.read(MAX_BYTES + 1)


def is_http(u):
    return isinstance(u, str) and re.match(r"https?://", u, re.I) is not None


def safe_filename(fn, sysid):
    if not isinstance(fn, str) or not fn or not FILE_RE.fullmatch(fn):
        return False
    if fn.startswith(".") or ".." in fn:
        return False
    return fn.lower().endswith(EXTS.get(sysid, ()))


def check_game(g, trusted):
    """Returns a list of problem strings for one game dict."""
    p = []
    if not isinstance(g, dict):
        return ["entry is not an object"]
    for k in REQUIRED:
        if k not in g:
            p.append(f"missing required key '{k}'")
    gid = g.get("id")
    if "id" in g and not (isinstance(gid, str) and (gid if trusted else ID_RE.fullmatch(gid))):
        p.append("bad id (allowed: A-Za-z0-9._- , 1-64 chars)")
    sysid = g.get("s")
    sys_ok = isinstance(sysid, str) and sysid in EXTS
    if "s" in g and not sys_ok:
        p.append(f"unknown system {str(sysid)[:30]!r}")
    if "t" in g and not isinstance(g["t"], str):
        p.append("title must be a string")
    if "f" in g:
        f = g["f"]
        if not isinstance(f, str):
            p.append("file name must be a string")
        elif sys_ok and not safe_filename(f, sysid):
            p.append(f"unsafe file name {f[:70]!r}")
        elif not sys_ok and (not FILE_RE.fullmatch(f) or f.startswith(".") or ".." in f):
            p.append(f"unsafe file name {f[:70]!r}")
    if "u" in g and not is_http(g["u"]):
        p.append(f"non-http url {str(g['u'])[:60]!r}")
    if "i" in g and g["i"]:
        if not is_http(g["i"]):
            p.append("non-http image url")
        elif not trusted and len(g["i"].encode("utf-8")) > 500:
            p.append("'i' longer than 500 bytes")
    if "l" in g and not isinstance(g["l"], str):
        p.append("licence must be a string")
    if "g" in g:
        gv = g["g"]
        # the 4-genre cap applies only to untrusted sources (official catalog has no cap)
        if not (isinstance(gv, list) and (trusted or len(gv) <= MAX_GENRES)
                and all(isinstance(x, str) and x in GENRES for x in gv)):
            upto = "" if trusted else f"up to {MAX_GENRES} "
            p.append(f"g must be a list of {upto}genres from: {', '.join(GENRES)}")
    if not trusted:
        if "l" in g and isinstance(g["l"], str) and not g["l"].strip():
            p.append("missing licence (empty 'l')")
        for k, n in CAPS.items():
            v = g.get(k)
            if isinstance(v, str) and len(v.encode("utf-8")) > n:
                p.append(f"'{k}' longer than {n} bytes")
    return p


def notes_for(g, trusted):
    """Informational lines for one game; they never affect the exit code."""
    if not trusted and isinstance(g, dict) and ("r" in g or "rc" in g):
        return ["r/rc are ignored in custom sources"]
    return []


def check_urls(g):
    """Network checks: link is alive; ROM header sanity for gb/gbc/gba/nes."""
    p = []
    try:
        req = urllib.request.Request(g["u"], headers={**UA, "Range": "bytes=0-1023"})
        with urllib.request.urlopen(req, timeout=30) as r:
            head = r.read(1024)
    except Exception as e:
        return [f"dead link ({e})"]
    s = g.get("s")
    if s in ("gb", "gbc"):
        # Nintendo logo starts at 0x104
        if len(head) < 0x108 or head[0x104:0x108] != b"\xce\xed\x66\x66":
            p.append("ROM header mismatch (not a Game Boy ROM)")
    elif s == "gba":
        if len(head) < 0xA0 or head[0x04:0x08] != b"\x24\xff\xae\x51":
            p.append("ROM header mismatch (not a GBA ROM)")
    elif s == "nes":
        if head[:4] != b"NES\x1a":
            p.append("ROM header mismatch (not an iNES ROM)")
    return p


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("source")
    ap.add_argument("--check-urls", action="store_true")
    ap.add_argument("--trusted", action="store_true", help="skip length caps")
    a = ap.parse_args(argv)
    problems = []
    try:
        raw = fetch(a.source)
    except Exception as e:
        print(f"cannot read {a.source}: {e}")
        return 1
    if len(raw) > MAX_BYTES:
        problems.append("catalog larger than 8 MB")
    try:
        data = json.loads(raw)
    except Exception as e:
        print(f"invalid JSON: {e}")
        return 1
    games = data.get("games") if isinstance(data, dict) else None
    if not isinstance(games, list):
        print("no 'games' array")
        return 1
    if len(games) > MAX_GAMES and not a.trusted:
        problems.append(f"more than {MAX_GAMES} games")
    seen = set()
    notes = []
    for n, g in enumerate(games):
        name = g.get("id") if isinstance(g, dict) else None
        name = name if isinstance(name, str) else f"#{n}"
        probs = check_game(g, a.trusted)
        if isinstance(g, dict) and isinstance(g.get("id"), str):
            if name in seen:
                probs.append("duplicate id")
            seen.add(name)
        if a.check_urls and not probs and isinstance(g, dict):
            probs += check_urls(g)
        problems += [f"{name}: {x}" for x in probs]
        notes += [f"{name}: {x}" for x in notes_for(g, a.trusted)]
    for line in problems:
        print(line)
    for line in notes:
        print(line)
    print(f"{len(games)} games, {len(problems)} problems", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
