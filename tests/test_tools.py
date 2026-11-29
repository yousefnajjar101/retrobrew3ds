import importlib.util, json, os, subprocess, sys, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(ROOT, "tools", name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


bc = load("build_catalog")

FIX = [
    {"id": "gb-a", "t": "Alpha Quest", "d": "Dev", "s": "gb", "k": "game", "l": "MIT",
     "y": "2020-05-01", "x": "A made-up game.", "u": "https://example.com/a.gb", "f": "a.gb"},
    {"id": "gb-b", "t": "Beta Run", "d": "Dev", "s": "gb", "k": "game", "l": "MIT",
     "y": "2999-01-01", "x": "", "u": "https://example.com/b.gb", "f": "b.gb"},
    {"id": "gb-c", "t": "Gamma", "d": "Dev", "s": "gb", "k": "game", "l": "MIT",
     "y": "", "x": "", "u": "https://example.com/c.gb", "f": "c.gb"},
]


def fresh():
    return [dict(g) for g in FIX]


class FirstSeen(unittest.TestCase):
    def test_first_seen_backfills_from_y(self):
        g = fresh()
        seen = bc.apply_first_seen(g, {}, "2026-11-27")
        self.assertEqual(g[0]["a"], "2020-05-01")
        self.assertEqual(seen["gb-a"], "2020-05-01")

    def test_first_seen_keeps_existing(self):
        g = fresh()
        seen = bc.apply_first_seen(g, {"gb-a": "2025-01-02"}, "2026-11-27")
        self.assertEqual(g[0]["a"], "2025-01-02")
        self.assertEqual(seen["gb-a"], "2025-01-02")

    def test_first_seen_future_y_uses_today(self):
        g = fresh()
        bc.apply_first_seen(g, {"other": "2020-01-01"}, "2026-11-27")
        self.assertEqual(g[1]["a"], "2026-11-27")


class Baseline(unittest.TestCase):
    def test_initial_seed_no_y_uses_baseline(self):
        g = fresh()
        bc.apply_first_seen(g, {}, "2026-11-27")
        self.assertEqual(g[1]["a"], "2000-01-01")  # future y
        self.assertEqual(g[2]["a"], "2000-01-01")  # empty y
        self.assertEqual(g[0]["a"], "2020-05-01")

    def test_later_run_new_no_y_uses_today(self):
        g = fresh()
        bc.apply_first_seen(g, {"gb-a": "2020-05-01"}, "2026-11-27")
        self.assertEqual(g[2]["a"], "2026-11-27")

    def test_strict_date(self):
        self.assertFalse(bc.valid_date("2020-5-1", "2026-11-27"))
        self.assertFalse(bc.valid_date("2020-02-30", "2026-11-27"))
        self.assertTrue(bc.valid_date("2020-05-01", "2026-11-27"))


class Build(unittest.TestCase):
    def test_curated_entries_featured(self):
        extra = bc.from_extra()
        self.assertTrue(extra)
        self.assertTrue(all(e.get("ft") == 1 for e in extra))

    def test_excluded_ids_dropped(self):
        games = fresh() + [{"id": "gb-badliz-the-great-strategy-roblox-theme-2006", "t": "X", "d": "D",
                            "s": "gb", "k": "game", "l": "", "y": "", "x": "",
                            "u": "https://example.com/x.gb", "f": "x.gb"}]
        self.assertIn("gb-badliz-the-great-strategy-roblox-theme-2006", bc.EXCLUDE)
        out, _ = bc.build_output(games, {}, None, "2026-11-27")
        ids = [g["id"] for g in out["games"]]
        self.assertNotIn("gb-badliz-the-great-strategy-roblox-theme-2006", ids)
        self.assertEqual(out["counts"], {"gb": 3})

    def test_shipped_catalogs_have_no_excluded_ids(self):
        for rel in ("catalog/catalog.json", "romfs/catalog.json"):
            with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
                data = json.load(f)
            ids = {g["id"] for g in data["games"]}
            self.assertFalse(ids & bc.EXCLUDE, rel)
            counts = {}
            for g in data["games"]:
                counts[g["s"]] = counts.get(g["s"], 0) + 1
            self.assertEqual(data["counts"], counts, rel)

    def test_old_keys_still_present(self):
        app = {"version": "2.0.0"}
        out, _ = bc.build_output(fresh(), {}, app, "2026-11-27")
        self.assertEqual(out["app"], app)
        self.assertEqual(out["counts"], {"gb": 3})
        for g in out["games"]:
            for k in "id t d s k l y x u f".split():
                self.assertIn(k, g)
            self.assertIn("a", g)
            self.assertFalse(any(k.startswith("_") for k in g))

    def test_underscore_keys_stripped_in_build_output(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=["Puzzle"])]
        out, _ = bc.build_output(games, {}, None, "2026-11-27")
        self.assertFalse(any(k.startswith("_") for k in out["games"][0]))
        self.assertEqual(out["games"][0]["g"], ["puzzle"])

    def test_shipped_catalog_keys(self):
        with open(os.path.join(ROOT, "catalog", "catalog.json"), encoding="utf-8") as f:
            data = json.load(f)
        for g in data["games"]:
            for k in "id t d s k l y x u f a".split():
                self.assertIn(k, g)
            self.assertFalse(any(k.startswith("_") for k in g))


def _read(name):
    with open(os.path.join(ROOT, "tests", "data", name), encoding="utf-8") as f:
        return f.read()


RATED_HTML_WITH_GB_UPLOAD = _read("itch_rated.html")
PC_ONLY_HTML = _read("itch_pc_only.html")


class Ratings(unittest.TestCase):
    def test_rated_game_gets_r_rc_g(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=["Puzzle", "event:x"])]
        cache = {}
        bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: RATED_HTML_WITH_GB_UPLOAD, robots=lambda u: True, delay=0)
        bc.apply_ratings(games, cache)
        self.assertEqual((games[0]["r"], games[0]["rc"]), (4.7, 23))
        self.assertEqual(games[0]["g"], ["adventure", "puzzle", "rpg"])
        self.assertFalse(any(k.startswith("_") for k in games[0]))

    def test_pc_only_page_is_ignored(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        cache = {"gb-a": {"r": 4.0, "rc": 50, "g": [], "checked": "2026-11-01", "misses": 0}}
        stats = bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: PC_ONLY_HTML, robots=lambda u: True, delay=0)
        bc.apply_ratings(games, cache)
        self.assertNotIn("r", games[0]); self.assertEqual(stats["mismatch"], 1)

    def test_failed_fetch_keeps_cached_values(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        cache = {"gb-a": {"r": 4.2, "rc": 12, "g": ["rpg"], "checked": "2026-11-01", "misses": 0}}
        stats = bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: None, robots=lambda u: True, delay=0)
        bc.apply_ratings(games, cache)
        self.assertEqual((games[0]["r"], games[0]["rc"], stats["failed"]), (4.2, 12, 1))
        self.assertEqual(cache["gb-a"]["misses"], 1)

    def test_stale_cache_dropped_when_not_itch_or_robots_blocked(self):
        old = {"r": 4.0, "rc": 50, "g": [], "checked": "2026-11-01", "misses": 0}
        games = [dict(FIX[0], _web="https://example.com/alpha", _tags=[])]
        cache = {"gb-a": dict(old)}
        bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: None, robots=lambda u: True, delay=0)
        self.assertNotIn("gb-a", cache)
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        cache = {"gb-a": dict(old)}
        bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: None, robots=lambda u: False, delay=0)
        self.assertNotIn("gb-a", cache)

    def test_rate_limit_stops_run_after_five_in_a_row(self):
        games = [dict(FIX[0], id="g%d" % i, _web="https://dev.itch.io/g%d" % i, _tags=[]) for i in range(9)]
        cache = {"g8": {"r": 4.0, "rc": 9, "g": [], "checked": "2026-11-01", "misses": 0}}
        calls = []
        def fetch(u):
            calls.append(u); raise bc.RateLimited()
        stats = bc.fetch_ratings(games, cache, "2026-11-30", fetch=fetch, robots=lambda u: True, delay=0)
        self.assertEqual(len(calls), 5)
        self.assertEqual((stats["rate_limited"], stats["skipped"], stats["failed"]), (1, 4, 5))
        self.assertEqual(cache["g8"]["misses"], 0)   # skipped games keep their cache untouched
        self.assertIsNotNone(bc.ratings_warning(stats))

    def test_rate_limit_streak_resets_on_success(self):
        games = [dict(FIX[0], id="g%d" % i, _web="https://dev.itch.io/g%d" % i, _tags=[]) for i in range(10)]
        n = [0]
        def fetch(u):
            n[0] += 1
            if n[0] % 5 == 0: return None
            raise bc.RateLimited()
        stats = bc.fetch_ratings(games, {}, "2026-11-30", fetch=fetch, robots=lambda u: True, delay=0)
        self.assertEqual((n[0], stats["rate_limited"]), (10, 0))

    def test_hub_tags_counted_as_unmapped(self):
        bc.UNMAPPED.clear()
        games = [dict(FIX[0], _tags=["RPG", "Zzz Odd", "event:x"])]
        bc.apply_ratings(games, {})
        self.assertEqual(dict(bc.UNMAPPED), {"Zzz Odd": 1})
        bc.UNMAPPED.clear()

    def test_robots_disallow_skips_fetch(self):
        calls = []
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        bc.fetch_ratings(games, {}, "2026-11-30", fetch=lambda u: calls.append(u), robots=lambda u: False, delay=0)
        self.assertEqual(calls, [])

    def test_non_itch_website_not_fetched(self):
        calls = []
        games = [dict(FIX[0], _web="https://example.com/alpha", _tags=["RPG"])]
        bc.fetch_ratings(games, {}, "2026-11-30", fetch=lambda u: calls.append(u), robots=lambda u: True, delay=0)
        bc.apply_ratings(games, {})
        self.assertEqual(calls, []); self.assertEqual(games[0]["g"], ["rpg"]); self.assertNotIn("r", games[0])

    def test_rounding_and_bad_tags_and_bad_cache(self):
        games = [dict(FIX[0], _tags=None), dict(FIX[1], _tags="rpg"), dict(FIX[2], _tags=["Puzzle", 5])]
        cache = {"gb-a": {"r": 4.66, "rc": 9, "g": ["rpg"]}, "gb-b": {"r": "x", "rc": 9}, "gb-c": "junk"}
        bc.apply_ratings(games, cache)
        self.assertEqual((games[0]["r"], games[0]["g"]), (4.7, ["rpg"]))
        self.assertNotIn("r", games[1]); self.assertNotIn("g", games[1])
        self.assertEqual(games[2]["g"], ["puzzle"])

    def test_clean_cache_drops_bad_entries(self):
        c = bc.clean_cache({"a": {"r": 4, "rc": 3, "g": [], "misses": "x"}, "b": [], "c": {"misses": 1}, "d": 5})
        self.assertEqual(set(c), {"c"})
        self.assertEqual(bc.clean_cache([]), {})

    def test_fetch_exception_counts_as_failure(self):
        def boom(u): raise RuntimeError("x")
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        stats = bc.fetch_ratings(games, {}, "2026-11-30", fetch=boom, robots=lambda u: True, delay=0)
        self.assertEqual(stats["failed"], 1)

    def test_from_extra_carries_web_and_genres(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "extra.json")
            with open(p, "w", encoding="utf-8") as f:
                json.dump({"games": [{
                    "id": "nes-x", "title": "X", "system": "nes", "url": "https://e.com/x.nes",
                    "filename": "x.nes", "license_or_permission": "MIT",
                    "website": "https://dev.itch.io/x", "genres": ["Puzzle", "RPG"]},
                    {"id": "nes-y", "title": "Y", "system": "nes", "url": "https://e.com/y.nes",
                     "filename": "y.nes", "license_or_permission": "MIT"}]}, f)
            got = bc.from_extra(p)
        self.assertEqual(got[0]["_web"], "https://dev.itch.io/x")
        self.assertEqual(got[0]["_tags"], ["Puzzle", "RPG"])
        self.assertIsNone(got[1]["_web"]); self.assertIsNone(got[1]["_tags"])

    def test_read_repo_carries_web_and_tags(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "entries", "moki"))
            with open(os.path.join(d, "entries", "moki", "game.json"), "w", encoding="utf-8") as f:
                json.dump({"title": "Moki", "developer": "Dev", "platform": "GB",
                           "website": "https://dev.itch.io/moki", "tags": ["Adventure"],
                           "files": [{"filename": "moki.gb", "playable": True}]}, f)
            got = bc.read_repo(d, "https://raw.example/entries", "GB", {"game"})
        self.assertEqual(len(got), 1)
        self.assertEqual(got[0]["_web"], "https://dev.itch.io/moki")
        self.assertEqual(got[0]["_tags"], ["Adventure"])

    def test_no_rating_page_keeps_cached_rating(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        cache = {"gb-a": {"r": 4.2, "rc": 12, "g": ["rpg"], "checked": "2026-11-01", "misses": 2}}
        html = RATED_HTML_WITH_GB_UPLOAD.replace('"aggregateRating"', '"xRating"')
        stats = bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: html, robots=lambda u: True, delay=0)
        self.assertEqual(stats["no_rating"], 1)
        e = cache["gb-a"]
        self.assertEqual((e["r"], e["rc"], e["misses"], e["checked"]), (4.2, 12, 2, "2026-11-30"))
        self.assertEqual(e["g"], ["adventure", "rpg"])

    def test_no_rating_page_without_cache_stores_genres(self):
        games = [dict(FIX[0], _web="https://dev.itch.io/alpha", _tags=[])]
        cache = {}
        html = RATED_HTML_WITH_GB_UPLOAD.replace('"aggregateRating"', '"xRating"')
        bc.fetch_ratings(games, cache, "2026-11-30", fetch=lambda u: html, robots=lambda u: True, delay=0)
        self.assertIsNone(cache["gb-a"]["r"])
        bc.apply_ratings(games, cache)
        self.assertNotIn("r", games[0]); self.assertEqual(games[0]["g"], ["adventure", "rpg"])

    def test_ratings_warning_boundary(self):
        w = bc.ratings_warning
        self.assertIsNone(w({"fetched": 0, "failed": 0}))
        self.assertIsNone(w({"fetched": 2, "failed": 1}))
        self.assertIsNotNone(w({"fetched": 2, "failed": 2}))
        self.assertTrue(w({"fetched": 0, "failed": 1}).startswith("::warning::"))
        self.assertIsNone(w({"fetched": 5, "failed": 0}))


class FakeResp:
    def __init__(self, body=b"hi", status=200, ctype="text/html; charset=utf-8"):
        self._b, self.status = body, status
        self.headers = {"Content-Type": ctype} if ctype else {}
    def read(self): return self._b
    def __enter__(self): return self
    def __exit__(self, *a): return False


class Network(unittest.TestCase):
    def test_http_get_retries_once_on_exception(self):
        calls = []
        def opener(req, timeout=None):
            calls.append(timeout)
            if len(calls) == 1: raise OSError("boom")
            return FakeResp(b"ok")
        self.assertEqual(bc._http_get("https://a.itch.io/x", opener=opener), "ok")
        self.assertEqual(calls, [15, 15])

    def test_http_get_gives_up_after_one_retry(self):
        calls = []
        def opener(req, timeout=None):
            calls.append(1); raise OSError("boom")
        self.assertIsNone(bc._http_get("https://a.itch.io/x", opener=opener))
        self.assertEqual(len(calls), 2)

    def test_http_get_non_200_and_non_text(self):
        self.assertIsNone(bc._http_get("u", opener=lambda r, timeout=None: FakeResp(status=404)))
        self.assertIsNone(bc._http_get("u", opener=lambda r, timeout=None: FakeResp(b"\x00", ctype="image/png")))

    def test_http_get_4xx_not_retried_except_408_429(self):
        import urllib.error
        for code, expect in ((404, 1), (403, 1), (408, 2), (429, 2), (503, 2)):
            calls, seen = [], []
            def opener(req, timeout=None, code=code):
                calls.append(1)
                raise urllib.error.HTTPError(req.full_url, code, "x", None, None)
            self.assertIsNone(bc._http_get("https://a.itch.io/x", opener=opener, on_status=seen.append))
            self.assertEqual((len(calls), seen[-1]), (expect, code))
        calls = []
        def opener(req, timeout=None):
            calls.append(1); return FakeResp(status=404)
        self.assertIsNone(bc._http_get("https://a.itch.io/x", opener=opener))
        self.assertEqual(len(calls), 1)

    def test_throttle_spaces_every_request(self):
        now = [100.0]; sleeps = []
        def sleep(x): sleeps.append(x); now[0] += x
        th = bc.Throttle(1.0, sleep=sleep, clock=lambda: now[0])
        th.wait(); th.wait(); now[0] += 0.4; th.wait()
        self.assertEqual(len(sleeps), 2); self.assertAlmostEqual(sleeps[1], 0.6)
        self.assertEqual(bc.Throttle(0).wait(), None)

    def test_robots_fetch_goes_through_throttle_and_page_retry_too(self):
        events = []
        th = bc.Throttle(1.0, sleep=lambda x: events.append("sleep"), clock=lambda: 0.0)
        def opener(req, timeout=None):
            events.append(req.full_url); raise OSError("x")
        bc._http_get("https://a.itch.io/p", throttle=th, opener=opener)
        self.assertEqual(events, ["https://a.itch.io/p", "sleep", "https://a.itch.io/p"])
        events.clear()
        bc.make_robots_checker(th, opener)("https://b.itch.io/g")
        self.assertEqual(events, ["sleep", "https://b.itch.io/robots.txt"])

    def test_robots_one_fetch_per_host_and_rules(self):
        urls = []
        def opener(req, timeout=None):
            urls.append(req.full_url)
            return FakeResp(b"User-agent: *\nDisallow: /private\n")
        ok = bc.make_robots_checker(None, opener)
        self.assertTrue(ok("https://a.itch.io/game"))
        self.assertFalse(ok("https://a.itch.io/private"))
        self.assertTrue(ok("https://b.itch.io/game"))
        self.assertEqual(urls, ["https://a.itch.io/robots.txt", "https://b.itch.io/robots.txt"])

    def test_robots_error_branches(self):
        import urllib.error
        def opener(req, timeout=None):
            host = req.full_url.split("/")[2]
            if host.startswith("blocked"):
                raise urllib.error.HTTPError(req.full_url, 403, "no", None, None)
            if host.startswith("missing"):
                raise urllib.error.HTTPError(req.full_url, 404, "no", None, None)
            raise OSError("down")
        ok = bc.make_robots_checker(None, opener)
        self.assertFalse(ok("https://blocked.itch.io/g"))
        self.assertTrue(ok("https://missing.itch.io/g"))
        self.assertTrue(ok("https://down.itch.io/g"))
        self.assertEqual(ok.blocked, ["blocked.itch.io"])

    def test_blocked_hosts_reported_in_stats_and_line(self):
        games = [dict(FIX[0], _web="https://b.itch.io/alpha", _tags=[])]
        ok = bc.make_robots_checker(None, lambda r, timeout=None: (_ for _ in ()).throw(
            __import__("urllib.error").error.HTTPError(r.full_url, 401, "x", None, None)))
        stats = bc.fetch_ratings(games, {}, "2026-11-30", fetch=lambda u: None, robots=ok, delay=0)
        self.assertEqual(stats["blocked_hosts"], ["b.itch.io"])
        self.assertEqual(bc.robots_line(stats), "robots: blocked on 1 hosts: b.itch.io")
        self.assertIsNone(bc.robots_line({"blocked_hosts": []}))


def run_validator(*args):
    return subprocess.run([sys.executable, os.path.join(ROOT, "tools", "validate_source.py"), *args],
                          capture_output=True, text=True)


class TitleCleanup(unittest.TestCase):
    def test_strips_gba_prefix(self):
        f = bc.strip_platform_prefix
        self.assertEqual(f("(Game Boy Advance) Quokka Wokka", "gba"), "Quokka Wokka")
        self.assertEqual(f("(GBA) Foo", "gba"), "Foo")

    def test_keeps_other_titles(self):
        f = bc.strip_platform_prefix
        self.assertEqual(f("(Game Boy Advance) Quokka Wokka", "gb"), "(Game Boy Advance) Quokka Wokka")
        self.assertEqual(f("(GB PCM Demo) Badliz", "gba"), "(GB PCM Demo) Badliz")
        self.assertEqual(f("Plain", "gba"), "Plain")
        self.assertEqual(f("(GBA) ", "gba"), "(GBA) ")


class Validate(unittest.TestCase):
    def test_url_scheme_any_case(self):
        vs = load("validate_source")
        self.assertTrue(vs.is_http("HTTPS://example.com/a.gb"))
        self.assertTrue(vs.is_http("Http://example.com/a.gb"))
        self.assertFalse(vs.is_http("ftp://example.com/a.gb"))

    def test_validate_rejects_evil(self):
        r = run_validator(os.path.join(ROOT, "tests", "data", "evil.json"))
        self.assertEqual(r.returncode, 1)
        self.assertGreaterEqual(len(r.stdout.strip().splitlines()), 5)

    def test_validate_accepts_official(self):
        # --trusted: official entries may exceed the untrusted length caps
        r = run_validator("--trusted", os.path.join(ROOT, "catalog", "catalog.json"))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_validate_weird_types_no_traceback(self):
        import tempfile
        bad = {"id": {"x": 1}, "t": 5, "s": ["gb"], "u": 7, "f": ["a"], "l": "MIT", "i": {}}
        bad2 = {"id": [1], "t": "T", "s": {"a": 1}, "u": "https://example.com/a", "f": "a.gb", "l": "MIT",
                "i": "https://example.com/" + "a" * 600}
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "c.json")
            with open(p, "w") as f:
                json.dump({"games": [bad, bad2]}, f)
            r = run_validator(p)
            self.assertEqual(r.returncode, 1)
            self.assertNotIn("Traceback", r.stderr)
            self.assertIn("title must be a string", r.stdout)

    def test_validate_accepts_clean_fixture(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "c.json")
            json.dump({"v": 1, "games": FIX}, open(p, "w"))
            r = run_validator(p)
            self.assertEqual(r.returncode, 0, r.stdout)

    def test_validate_genres(self):
        ok = {"v": 1, "games": [dict(CLEAN_GAME, g=["rpg", "puzzle"])]}
        bad = {"v": 1, "games": [dict(CLEAN_GAME, g=["rpg", "zzz"]), dict(CLEAN_GAME, id="b", g="rpg"),
                                 dict(CLEAN_GAME, id="c", g=["action", "adventure", "arcade", "puzzle", "rpg"])]}
        self.assertEqual(run_validate(ok).returncode, 0)
        r = run_validate(bad)
        self.assertEqual(r.returncode, 1)
        self.assertEqual(r.stdout.count("g must be"), 3)

    def test_validate_genre_cap_only_untrusted(self):
        five = {"v": 1, "games": [dict(CLEAN_GAME, g=["action", "adventure", "arcade", "puzzle", "rpg"])]}
        self.assertEqual(run_validate(five, "--trusted").returncode, 0)
        self.assertEqual(run_validate(five).returncode, 1)
        junk = {"v": 1, "games": [dict(CLEAN_GAME, g=["rpg", "zzz"])]}
        self.assertEqual(run_validate(junk, "--trusted").returncode, 1)

    def test_validate_ratings_ignored_note(self):
        r = run_validate({"v": 1, "games": [dict(CLEAN_GAME, r=4.5, rc=9)]})
        self.assertEqual(r.returncode, 0)
        self.assertIn("ignored in custom sources", r.stdout)
        r = run_validate({"v": 1, "games": [dict(CLEAN_GAME, r=4.5, rc=9)]}, "--trusted")
        self.assertEqual(r.returncode, 0)
        self.assertNotIn("ignored in custom sources", r.stdout)

    def test_validate_inline_genres_match_itch(self):
        self.assertEqual(load("validate_source").FALLBACK_GENRES, load("itch").GENRES)


CLEAN_GAME = {"id": "a", "t": "Alpha", "s": "gb", "u": "https://example.com/a.gb",
              "f": "a.gb", "l": "MIT"}


def run_validate(data, *args):
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "c.json")
        with open(p, "w") as f:
            json.dump(data, f)
        return run_validator(p, *args)


if __name__ == "__main__":
    unittest.main()
