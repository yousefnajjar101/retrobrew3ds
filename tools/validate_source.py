#!/usr/bin/env python3
"""
Validate a RetroBrew source catalog against the rules the 3DS app applies to
untrusted (non-official) catalogs. See docs/SOURCE_FORMAT.md.

  python tools/validate_source.py <catalog.json | https://url> [--check-urls] [--trusted]

Prints one line per problem. Exit 0 = clean, 1 = problems found.
--trusted skips the length caps (the official catalog is built by our own tool and
may exceed the caps the app puts on untrusted catalogs).
"""
import argparse, json, re, sys, urllib.request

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
    if re.match(r"https?://", src):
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
    if "id" in g and not (isinstance(gid, str) and (trusted and gid or ID_RE.fullmatch(gid))):
        p.append("bad id (allowed: A-Za-z0-9._- , 1-64 chars)")
    sysid = g.get("s")
    if "s" in g and sysid not in EXTS:
        p.append(f"unknown system '{sysid}'")
    if "f" in g and not (sysid in EXTS and safe_filename(g["f"], sysid)):
        if sysid in EXTS or not isinstance(g["f"], str) or not FILE_RE.fullmatch(g["f"]) \
                or g["f"].startswith(".") or ".." in g["f"]:
            p.append(f"unsafe file name {g['f']!r}")
    if "u" in g and not is_http(g["u"]):
        p.append(f"non-http url {str(g['u'])[:60]!r}")
    if "i" in g and g["i"] and not is_http(g["i"]):
        p.append("non-http image url")
    if "l" in g and not isinstance(g["l"], str):
        p.append("licence must be a string")
    if not trusted:
        if "l" in g and isinstance(g["l"], str) and not g["l"].strip():
            p.append("missing licence (empty 'l')")
        for k, n in CAPS.items():
            v = g.get(k)
            if isinstance(v, str) and len(v.encode("utf-8")) > n:
                p.append(f"'{k}' longer than {n} bytes")
    return p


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
    for n, g in enumerate(games):
        name = g.get("id", f"#{n}") if isinstance(g, dict) else f"#{n}"
        probs = check_game(g, a.trusted)
        if isinstance(g, dict):
            if name in seen:
                probs.append("duplicate id")
            seen.add(name)
            if a.check_urls and not probs:
                probs += check_urls(g)
        problems += [f"{name}: {x}" for x in probs]
    for line in problems:
        print(line)
    print(f"{len(games)} games, {len(problems)} problems", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
