import importlib.util, os, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(ROOT, "tools", name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


itch = load("itch")


def read(name):
    with open(os.path.join(ROOT, "tests", "data", name), encoding="utf-8") as f:
        return f.read()


class Itch(unittest.TestCase):
    def test_parse_rated_page(self):
        p = itch.parse_page(read("itch_rated.html"))
        self.assertEqual((p["r"], p["rc"]), (4.7, 23))
        self.assertEqual(p["genres"], ["Adventure", "Role Playing"])
        self.assertIn("moki.gb", p["uploads"])

    def test_parse_attribute_order_and_pc_only(self):
        p = itch.parse_page(read("itch_rated.html"))
        self.assertIn("moki-manual.pdf", p["uploads"])
        q = itch.parse_page(read("itch_pc_only.html"))
        self.assertEqual((q["r"], q["rc"]), (4.1, 8))
        self.assertFalse(itch.fits_system(q["uploads"], "gb"))

    def test_parse_missing_and_odd_values(self):
        self.assertEqual(itch.parse_page(read("itch_no_rating.html"))["r"], None)
        self.assertEqual(itch.parse_page('"aggregateRating":{"ratingCount":"x","ratingValue":"abc"}')["rc"], None)
        self.assertEqual(itch.parse_page("")["uploads"], [])
        p = itch.parse_page('"aggregateRating":{"ratingCount":5,"ratingValue":3.5}')
        self.assertEqual((p["r"], p["rc"]), (3.5, 5))
        p = itch.parse_page('"aggregateRating":{broken')
        self.assertEqual((p["r"], p["rc"]), (None, None))

    def test_itch_url_variants(self):
        want = "https://dev.itch.io/game"
        for u in ["https://dev.itch.io/game", "http://dev.itch.io/game", "https://DEV.itch.io/game/",
                  "https://dev.itch.io/game?x=1#top"]:
            self.assertEqual(itch.itch_url(u), want)
        for u in [None, "", "https://dev.itch.io/", "https://example.com/game", "https://itch.io/jam/gbcompo23"]:
            self.assertIsNone(itch.itch_url(u))

    def test_fits_system(self):
        self.assertTrue(itch.fits_system(["Moki.GB"], "gb"))
        self.assertTrue(itch.fits_system(["x.gbc"], "gb"))
        self.assertFalse(itch.fits_system(["game.exe", "game.zip"], "gb"))
        self.assertFalse(itch.fits_system(["x.gb"], "gba"))
        self.assertFalse(itch.fits_system(["x.gb"], "nope"))

    def test_map_genres(self):
        self.assertEqual(itch.map_genres(["event:gbcompo23", "RPG", "Role Playing", "Adventure", "Weird"]),
                         ["adventure", "rpg"])

    def test_cache_rules(self):
        c = {}
        itch.update_cache(c, "g1", {"r": 4.5, "rc": 9, "g": ["rpg"]}, "2026-11-30")
        self.assertEqual(c["g1"]["misses"], 0)
        for _ in range(3):
            itch.update_cache(c, "g1", None, "2026-12-07")
        self.assertEqual((c["g1"]["r"], c["g1"]["misses"]), (4.5, 3))
        itch.update_cache(c, "g1", None, "2026-12-28")
        self.assertNotIn("g1", c)
        itch.update_cache(c, "nope", None, "2026-12-28")
        self.assertNotIn("nope", c)


if __name__ == "__main__":
    unittest.main()
