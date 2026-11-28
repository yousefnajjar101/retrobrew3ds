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
        self.assertEqual(g[2]["a"], "2026-11-27")  # empty y -> today

    def test_first_seen_keeps_existing(self):
        g = fresh()
        seen = bc.apply_first_seen(g, {"gb-a": "2025-01-02"}, "2026-11-27")
        self.assertEqual(g[0]["a"], "2025-01-02")
        self.assertEqual(seen["gb-a"], "2025-01-02")

    def test_first_seen_future_y_uses_today(self):
        g = fresh()
        bc.apply_first_seen(g, {}, "2026-11-27")
        self.assertEqual(g[1]["a"], "2026-11-27")


class Build(unittest.TestCase):
    def test_curated_entries_featured(self):
        extra = bc.from_extra()
        self.assertTrue(extra)
        self.assertTrue(all(e.get("ft") == 1 for e in extra))

    def test_old_keys_still_present(self):
        app = {"version": "2.0.0"}
        out, _ = bc.build_output(fresh(), {}, app, "2026-11-27")
        self.assertEqual(out["app"], app)
        self.assertEqual(out["counts"], {"gb": 3})
        for g in out["games"]:
            for k in "id t d s k l y x u f".split():
                self.assertIn(k, g)
            self.assertIn("a", g)


def run_validator(*args):
    return subprocess.run([sys.executable, os.path.join(ROOT, "tools", "validate_source.py"), *args],
                          capture_output=True, text=True)


class Validate(unittest.TestCase):
    def test_validate_rejects_evil(self):
        r = run_validator(os.path.join(ROOT, "tests", "data", "evil.json"))
        self.assertEqual(r.returncode, 1)
        self.assertGreaterEqual(len(r.stdout.strip().splitlines()), 5)

    def test_validate_accepts_official(self):
        # --trusted: official entries may exceed the untrusted length caps
        r = run_validator("--trusted", os.path.join(ROOT, "catalog", "catalog.json"))
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_validate_accepts_clean_fixture(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "c.json")
            json.dump({"v": 1, "games": FIX}, open(p, "w"))
            r = run_validator(p)
            self.assertEqual(r.returncode, 0, r.stdout)


if __name__ == "__main__":
    unittest.main()
