#!/usr/bin/env python3
"""
Build catalog.json for RetroBrew 3DS.

Sources (all free homebrew, redistributed by their own public databases):
  * gbdev/database        -> Game Boy / Game Boy Color   (Homebrew Hub)
  * gbadev-org/games      -> Game Boy Advance            (Homebrew Hub)
  * tools/extra_sources.json -> hand-curated entries for NES, SNES, Genesis, etc.
    Only add games whose authors allow free redistribution.

Usage:
  python3 tools/build_catalog.py               # writes catalog/catalog.json
  python3 tools/build_catalog.py --types game demo
"""
import argparse, json, os, re, subprocess, sys, tempfile, datetime, urllib.parse

REPOS = [
    # (git url, raw base, default platform if missing)
    ("https://github.com/gbdev/database",
     "https://raw.githubusercontent.com/gbdev/database/master/entries", "GB"),
    ("https://github.com/gbadev-org/games",
     "https://raw.githubusercontent.com/gbadev-org/games/master/entries", "GBA"),
]

# platform -> (system id used on the 3DS, allowed ROM extensions)
SYSTEMS = {
    "GB":  ("gb",  (".gb",)),
    "GBC": ("gbc", (".gbc", ".gb", ".cgb")),
    "GBA": ("gba", (".gba",)),
}

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def sparse_clone(url, dest):
    subprocess.run(["git", "clone", "--depth", "1", "--filter=blob:none",
                    "--no-checkout", url, dest], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["git", "-C", dest, "sparse-checkout", "set", "--no-cone",
                    "/entries/*/game.json"], check=True)
    subprocess.run(["git", "-C", dest, "checkout"], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def dev_name(d):
    if isinstance(d, str):
        return d
    if isinstance(d, dict):
        return d.get("name", "")
    if isinstance(d, list):
        return ", ".join(filter(None, (dev_name(x) for x in d)))
    return ""


def clean(s, n):
    s = " ".join(str(s or "").split())
    return s if len(s) <= n else s[: n - 3].rstrip() + "..."


def pick_file(files, exts):
    files = [f for f in (files or []) if isinstance(f, dict) and f.get("filename")]
    good = [f for f in files if f.get("playable", True)
            and f["filename"].lower().endswith(exts)]
    if not good:
        return None
    good.sort(key=lambda f: not f.get("default", False))
    return good[0]["filename"]


IMG_EXTS = (".png", ".gif", ".jpg", ".jpeg", ".bmp")


def pick_image(shots):
    for s in shots or []:
        if isinstance(s, str) and s.lower().endswith(IMG_EXTS):
            return s
    return None


GBA_PREFIX_RE = re.compile(r"^\((?:Game Boy Advance|GBA)\)\s+", re.I)


def strip_platform_prefix(title, sysid):
    """gbadev titles carry a redundant "(Game Boy Advance) " prefix; drop it for GBA."""
    if sysid != "gba":
        return title
    stripped = GBA_PREFIX_RE.sub("", title, count=1)
    return stripped or title


def from_repo(url, raw, default_platform, types, workdir):
    dest = os.path.join(workdir, url.rstrip("/").split("/")[-1])
    sparse_clone(url, dest)
    out = []
    edir = os.path.join(dest, "entries")
    for slug in sorted(os.listdir(edir)):
        p = os.path.join(edir, slug, "game.json")
        if not os.path.isfile(p):
            continue
        try:
            g = json.load(open(p, encoding="utf-8"))
        except Exception:
            continue
        if g.get("commercial") is True:
            continue
        if types and g.get("typetag", "game") not in types:
            continue
        plat = str(g.get("platform") or default_platform).upper()
        if plat not in SYSTEMS:
            continue
        sysid, exts = SYSTEMS[plat]
        fn = pick_file(g.get("files"), exts)
        if not fn:
            continue
        shot = pick_image(g.get("screenshots"))
        entry = {
            "id": f"{sysid}-{slug}",
            "t": clean(strip_platform_prefix(str(g.get("title") or slug), sysid), 60),
            "d": clean(dev_name(g.get("developer")), 48) or "Unknown",
            "s": sysid,
            "k": g.get("typetag", "game"),
            "l": clean(g.get("gameLicense") or g.get("license") or "", 24),
            "y": clean(g.get("date") or "", 10),
            "x": clean(g.get("description") or ", ".join(g.get("tags") or []), 280),
            "u": f"{raw}/{urllib.parse.quote(slug)}/{urllib.parse.quote(fn)}",
            "f": slug + (".gbc" if fn.lower().endswith(".cgb") else os.path.splitext(fn)[1].lower()),
        }
        if shot:  # screenshot served from the same database as the ROM
            entry["i"] = f"{raw}/{urllib.parse.quote(slug)}/{urllib.parse.quote(shot)}"
        out.append(entry)
    return out


def from_extra():
    p = os.path.join(HERE, "extra_sources.json")
    if not os.path.isfile(p):
        return []
    data = json.load(open(p, encoding="utf-8"))
    out = []
    for g in data.get("games", []):
        need = ("id", "title", "system", "url", "filename", "license_or_permission")
        if not all(g.get(k) for k in need):
            print(f"skipping extra entry missing fields: {g.get('id')}", file=sys.stderr)
            continue
        entry = {
            "id": g["id"], "t": clean(g["title"], 60),
            "d": clean(g.get("developer", "Unknown"), 48), "s": g["system"],
            "k": g.get("type", "game"), "l": clean(g["license_or_permission"], 24),
            "y": clean(g.get("date", ""), 10), "x": clean(g.get("description", ""), 280),
            "u": g["url"], "f": g["filename"],
        }
        if g.get("image"):
            entry["i"] = g["image"]
        entry["ft"] = 1  # hand-curated entries are featured (also when "featured": true)
        out.append(entry)
    return out


DATE_RE = re.compile(r"\d{4}-\d{2}-\d{2}")
BASELINE = "2000-01-01"  # first_seen for no-date games in the initial seed


def valid_date(s, today):
    """True if s is a strict YYYY-MM-DD date no later than today."""
    if not isinstance(s, str) or not DATE_RE.fullmatch(s):
        return False
    try:
        datetime.date.fromisoformat(s)
    except ValueError:
        return False
    return s <= today


def apply_first_seen(games, first_seen, today):
    """Set g["a"] (date first seen in the catalog) on every game; returns the updated map.
    Unknown ids get their y date when valid and <= today. Without a valid y they get
    today, except in the initial seed (empty map passed in) where they get BASELINE so
    the whole back catalog doesn't look newly added."""
    seed = not first_seen
    seen = dict(first_seen or {})
    for g in games:
        if g["id"] not in seen:
            y = g.get("y", "")
            seen[g["id"]] = y if valid_date(y, today) else (BASELINE if seed else today)
        g["a"] = seen[g["id"]]
    return seen


# Ids never shipped, even though an upstream database lists them. Rule: if a game's licence
# can't be confirmed, it is left out. One comment per id saying why.
EXCLUDE = {
    # No licence given; the ROM appears to play a sampled third-party music track and
    # uses third-party (Roblox) branding.
    "gb-badliz-the-great-strategy-roblox-theme-2006",
}


def build_output(games, first_seen, app, today):
    """Pure: games list (+ first_seen map + app info) -> (catalog dict, updated first_seen).
    Games whose id is in EXCLUDE are dropped."""
    games = [g for g in games if g.get("id") not in EXCLUDE]
    games = sorted(games, key=lambda g: (g["s"], g["t"].lower()))
    seen = apply_first_seen(games, first_seen, today)
    counts = {}
    for g in games:
        counts[g["s"]] = counts.get(g["s"], 0) + 1
    out = {"v": 1, "updated": today, "counts": counts}
    if app:
        out["app"] = app
    out["games"] = games
    return out, seen


def load_json(name, default):
    p = os.path.join(HERE, name)
    if os.path.isfile(p):
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    return default


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--types", nargs="*", default=["game"],
                    help="typetags to include (default: game). Empty = all")
    ap.add_argument("--out", default=os.path.join(ROOT, "catalog", "catalog.json"))
    a = ap.parse_args()

    games = []
    with tempfile.TemporaryDirectory() as tmp:
        for url, raw, plat in REPOS:
            got = from_repo(url, raw, plat, set(a.types), tmp)
            print(f"{url}: {len(got)} entries", file=sys.stderr)
            games += got
    extra = from_extra()
    print(f"extra_sources.json: {len(extra)} entries", file=sys.stderr)
    games += extra
    today = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")
    out, seen = build_output(games, load_json("first_seen.json", {}),
                             load_json("app_version.json", None), today)
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=True, separators=(",", ":"))
    with open(os.path.join(HERE, "first_seen.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(seen, f, indent=0, sort_keys=True)
        f.write("\n")
    print(f"wrote {a.out}: {len(games)} games {out['counts']}", file=sys.stderr)


if __name__ == "__main__":
    main()
