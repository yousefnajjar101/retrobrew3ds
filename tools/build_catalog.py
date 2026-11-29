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
import argparse, collections, importlib.util, json, os, re, subprocess, sys, tempfile, time
import datetime, urllib.error, urllib.parse, urllib.request, urllib.robotparser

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


def _load_itch():
    spec = importlib.util.spec_from_file_location("itch", os.path.join(HERE, "itch.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


itch = _load_itch()
USER_AGENT = "retrobrew-catalog/1 (+https://github.com/yousefnajjar101/retrobrew3ds)"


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
    return read_repo(dest, raw, default_platform, types)


def read_repo(dest, raw, default_platform, types):
    """Read entries/*/game.json from an already-present checkout."""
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
            "_web": g.get("website"),   # temporary, used for ratings; stripped by apply_ratings
            "_tags": g.get("tags"),
        }
        if shot:  # screenshot served from the same database as the ROM
            entry["i"] = f"{raw}/{urllib.parse.quote(slug)}/{urllib.parse.quote(shot)}"
        out.append(entry)
    return out


def from_extra(p=None):
    p = p or os.path.join(HERE, "extra_sources.json")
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
            "_web": g.get("website"), "_tags": g.get("genres"),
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


def _tag_list(tags):
    """Hub tags may be missing/None/not a list; anything but a list of strings -> []."""
    if not isinstance(tags, list):
        return []
    return [t for t in tags if isinstance(t, str)]


def clean_cache(raw):
    """Drop corrupt ratings-cache entries (non-dict entry, non-numeric misses...)."""
    out = {}
    if not isinstance(raw, dict):
        return out
    for k, e in raw.items():
        if not isinstance(k, str) or not isinstance(e, dict):
            continue
        m = e.get("misses", 0)
        if isinstance(m, bool) or not isinstance(m, int):
            continue
        out[k] = e
    return out


class Throttle:
    """Makes any two requests (robots.txt, page, retry) at least `delay` seconds apart."""

    def __init__(self, delay, sleep=time.sleep, clock=time.monotonic):
        self.delay, self._sleep, self._clock, self._last = delay, sleep, clock, None

    def wait(self):
        if self.delay and self._last is not None:
            remaining = self.delay - (self._clock() - self._last)
            if remaining > 0:
                self._sleep(remaining)
        if self.delay:
            self._last = self._clock()


class RateLimited(Exception):
    """A fetch hook may raise this for an HTTP 429/503 answer."""


def _http_get(url, throttle=None, opener=None, on_status=None):
    """GET a page; http 200 with a text body -> str, anything else (incl. errors) -> None.
    One retry (not for 4xx other than 408/429), 15 s timeout, every attempt throttled.
    on_status(code) is told about every http status seen. Never raises."""
    opener = opener or urllib.request.urlopen
    for _ in range(2):
        try:
            if throttle:
                throttle.wait()
            req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
            with opener(req, timeout=15) as r:
                if on_status:
                    on_status(r.status)
                if r.status != 200:
                    if 400 <= r.status < 500 and r.status not in (408, 429):
                        return None
                    continue
                ctype = (r.headers.get("Content-Type") or "").lower()
                if ctype and not ctype.startswith(("text/", "application/xhtml")):
                    return None
                return r.read().decode("utf-8", errors="replace")
        except urllib.error.HTTPError as e:
            if on_status:
                on_status(e.code)
            if 400 <= e.code < 500 and e.code not in (408, 429):
                return None
        except Exception:
            pass
    return None


def make_robots_checker(throttle=None, opener=None):
    """robots(url) -> bool, one robots.txt fetch per host per run (throttled).
    Unreadable robots.txt = allow; 401/403 = disallow all. `.blocked` lists 401/403 hosts."""
    opener = opener or urllib.request.urlopen
    parsers = {}

    def allowed(url):
        host = urllib.parse.urlsplit(url).netloc
        if host not in parsers:
            rp = urllib.robotparser.RobotFileParser()
            try:
                if throttle:
                    throttle.wait()
                req = urllib.request.Request(f"https://{host}/robots.txt",
                                             headers={"User-Agent": USER_AGENT})
                with opener(req, timeout=15) as r:
                    rp.parse(r.read().decode("utf-8", errors="replace").splitlines())
            except urllib.error.HTTPError as e:
                if e.code in (401, 403):
                    rp.disallow_all = True
                    allowed.blocked.append(host)
                else:
                    rp.allow_all = True
            except Exception:
                rp.allow_all = True
            parsers[host] = rp
        try:
            return parsers[host].can_fetch(USER_AGENT, url)
        except Exception:
            return True
    allowed.blocked = []
    return allowed


UNMAPPED = collections.Counter()
RATE_LIMIT_STOP = 5   # consecutive 429/503 answers after which a run stops fetching


def count_unmapped(tags):
    """Tally tags that map to no genre (and are not event: tags) for the end-of-run report."""
    for t in tags:
        if not isinstance(t, str):
            continue
        low = t.strip().lower()
        if low not in itch.GENRE_MAP and not low.startswith("event:"):
            UNMAPPED[t] += 1


def fetch_ratings(games, cache, today, fetch=None, robots=None, delay=1.0):
    """Refresh the ratings cache (in place) from itch.io pages. Returns summary counts."""
    throttle = Throttle(delay)
    last_status = [None]
    if fetch is None:
        def fetch(url):
            last_status[0] = None
            body = _http_get(url, throttle, on_status=lambda c: last_status.__setitem__(0, c))
            if body is None and last_status[0] in (429, 503):
                raise RateLimited()
            return body
    else:
        user_fetch = fetch

        def fetch(url):
            throttle.wait()
            return user_fetch(url)
    robots = robots or make_robots_checker(throttle)
    stats = {"fetched": 0, "failed": 0, "no_rating": 0, "mismatch": 0,
             "rate_limited": 0, "skipped": 0}
    limited_run = 0
    for g in games:
        url = itch.itch_url(g.get("_web"))
        if not url:
            cache.pop(g["id"], None)   # no longer an itch.io game page: drop the old rating
            continue
        if stats["rate_limited"]:
            stats["skipped"] += 1      # stopped for this run: publish from cache untouched
            continue
        try:
            if not robots(url):
                cache.pop(g["id"], None)
                continue
        except Exception:
            pass
        limited = False
        try:
            body = fetch(url)
        except RateLimited:
            body, limited = None, True
        except Exception:
            body = None
        limited_run = limited_run + 1 if limited else 0
        if limited_run >= RATE_LIMIT_STOP:
            stats["rate_limited"] = 1
        if not isinstance(body, str):
            stats["failed"] += 1
            itch.update_cache(cache, g["id"], None, today)
            continue
        page = itch.parse_page(body)
        if not itch.fits_system(page["uploads"], g["s"]):
            stats["mismatch"] += 1
            cache.pop(g["id"], None)
            continue
        stats["fetched"] += 1
        count_unmapped(page["genres"])
        genres = itch.map_genres(page["genres"])
        if page["r"] is None or page["rc"] is None:
            stats["no_rating"] += 1
            entry = cache.get(g["id"])
            if isinstance(entry, dict):   # page changed: keep last r/rc, misses untouched
                entry["g"], entry["checked"] = genres, today
                continue
        itch.update_cache(cache, g["id"], {"r": page["r"], "rc": page["rc"], "g": genres}, today)
    stats["blocked_hosts"] = sorted(getattr(robots, "blocked", ()))
    return stats


def ratings_warning(stats):
    """GitHub annotation when more than half of the fetches failed, else None."""
    if stats["failed"] > stats["fetched"] / 2 and stats["fetched"] + stats["failed"] > 0:
        return "::warning::itch.io: more than half of the rating fetches failed"
    return None


def robots_line(stats):
    hosts = stats.get("blocked_hosts") or []
    if not hosts:
        return None
    return f"robots: blocked on {len(hosts)} hosts: {', '.join(hosts)}"


def apply_ratings(games, cache):
    """Set r/rc/g from the cache and Hub tags; remove every temporary '_' key."""
    cache = cache if isinstance(cache, dict) else {}
    for g in games:
        e = cache.get(g["id"])
        e = e if isinstance(e, dict) else {}
        r, rc = e.get("r"), e.get("rc")
        ok = (isinstance(r, (int, float)) and not isinstance(r, bool) and r == r
              and 0 <= r <= 5 and isinstance(rc, int) and not isinstance(rc, bool) and rc >= 0)
        if ok:
            g["r"], g["rc"] = round(float(r), 1), rc
        cached_g = e.get("g")
        hub_tags = _tag_list(g.get("_tags"))
        count_unmapped(hub_tags)
        genres = itch.map_genres(hub_tags + _tag_list(cached_g))
        if genres:
            g["g"] = genres
        for k in [k for k in g if k.startswith("_")]:
            del g[k]


def build_output(games, first_seen, app, today, ratings=None):
    """Pure: games list (+ first_seen map + app info [+ ratings cache]) -> (catalog dict,
    updated first_seen). Games whose id is in EXCLUDE are dropped."""
    games = [g for g in games if g.get("id") not in EXCLUDE]
    games = sorted(games, key=lambda g: (g["s"], g["t"].lower()))
    apply_ratings(games, ratings)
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
    ap.add_argument("--no-ratings", action="store_true",
                    help="use tools/ratings.json as is, no network requests")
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
    try:
        cache = clean_cache(load_json("ratings.json", {}))
    except (ValueError, OSError):
        cache = {}
    if a.no_ratings:
        stats = {"fetched": 0, "failed": 0, "no_rating": 0, "mismatch": 0}
    else:
        stats = fetch_ratings(games, cache, today)
    print(f"ratings: fetched {stats['fetched']}, failed {stats['failed']}, "
          f"no rating {stats['no_rating']}, mismatch {stats['mismatch']}")
    for line in (robots_line(stats), ratings_warning(stats)):
        if line:
            print(line)
    out, seen = build_output(games, load_json("first_seen.json", {}),
                             load_json("app_version.json", None), today, cache)
    if stats.get("rate_limited"):
        print(f"ratings: rate limited, stopped fetching, {stats['skipped']} games kept from cache")
    if UNMAPPED:   # after build_output: Hub tags are counted while applying (also with --no-ratings)
        print("unmapped tags: " + ", ".join(f"{t} ({n})" for t, n in UNMAPPED.most_common(30)))
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=True, separators=(",", ":"))
    with open(os.path.join(HERE, "first_seen.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(seen, f, indent=0, sort_keys=True)
        f.write("\n")
    if not a.no_ratings:
        with open(os.path.join(HERE, "ratings.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump(cache, f, indent=1, sort_keys=True)
            f.write("\n")
    print(f"wrote {a.out}: {len(games)} games {out['counts']}", file=sys.stderr)


if __name__ == "__main__":
    main()
