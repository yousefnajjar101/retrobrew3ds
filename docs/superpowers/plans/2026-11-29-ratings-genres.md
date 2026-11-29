# Ratings, Popular list and Genres Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Show itch.io star ratings (or "Unrated"), add Top rated / Popular / genre rows, a Rating sort and a genre filter to RetroBrew 3DS.

**Architecture:** The weekly Python catalog builder reads each game's itch.io page (rating, rating count, genres), caches results in `tools/ratings.json`, and writes three added keys (`r`, `rc`, `g`) into the official catalog. The 3DS app parses them in the pure `catalog.c`, ranks and builds rows in the pure `feed.c` (both host-tested), and draws them in the screens.

**Tech Stack:** Python 3.12 stdlib (urllib, urllib.robotparser, re, json), C11 + libctru/citro2d, cJSON, host tests via `tests/Makefile` (gcc + ASan/UBSan in the devkitarm docker image), `python -m unittest discover tests`.

**Spec:** `docs/superpowers/specs/2026-11-29-ratings-genres-design.md`

## Global Constraints

- Hard rules: no commercial games, hacks of commercial games or ROM-site links. Ratings don't change which games are in the catalog.
- Catalog keys are **added only** (`r`, `rc`, `g`); older apps must still load the catalog.
- `r`: number, 1 decimal, 0.0-5.0. `rc`: integer >= 0. `g`: array of strings from the fixed list.
- Fixed genre list, in this order: `action, adventure, arcade, platformer, puzzle, rpg, shooter, racing, sports, strategy, music`. Display names: Action, Adventure, Arcade, Platformer, Puzzle, RPG, Shooter, Racing, Sports, Strategy, Music.
- Rated means `rc >= 5`. Below that the app shows `Unrated`.
- Weighted score: `score = (C * m + r * rc) / (C + rc)`, `C = 10`, `m` = mean `r` over all rated games in the catalog. Only `rc >= 5` games are eligible for Top rated / Popular.
- Untrusted (custom) sources: `r`/`rc` ignored; `g` filtered to the fixed list, at most 4 genres, unknown values dropped.
- itch.io page URLs used only if they match `https://<user>.itch.io/<game>`. Same-game check: the page's download list must contain a file whose extension fits the game's system.
- Fetching: one request at a time, >= 1 s apart, User-Agent `retrobrew-catalog/1 (+https://github.com/yousefnajjar101/retrobrew3ds)`, 15 s timeout, at most one retry, robots.txt checked once per run with `urllib.robotparser`.
- Cache `tools/ratings.json`: `{game_id: {"r":4.7,"rc":3,"g":[...],"checked":"YYYY-MM-DD","misses":0}}`; failed fetch keeps last values and `misses += 1`; success resets to 0; `misses >= 4` drops the entry.
- If more than half the fetches fail: print `::warning::` annotation, still write the catalog.
- Details copy: `★★★★☆ 4.7 · 23 ratings on itch.io` / `Unrated`. Credits copy: "Ratings and genres from itch.io".
- ARM EABI enums are 1 byte: never store -1 in an enum; use `int` for "none".
- Score/mean computed at load/rebuild time, never per frame.
- Release version 2.1.0. `tools/app_version.json` is bumped only after the release assets exist (existing release order), so not in this plan.

## Review Focus

1. An itch.io page with no `aggregateRating`, a string `ratingValue`, or a changed layout → game gets no rating, build doesn't crash. (Task 1 test `test_parse_missing_and_odd_values`.)
2. A catalog where no game is rated (m undefined) → no division by zero; Top rated / Popular rows are omitted; Rating sort keeps the input order. (Task 5 test `test_no_rated_games`.)
3. Bad catalog values (`"r":"4.7"`, `"r":7`, `"rc":-2`, `"g":"rpg"`, `"g":[1,"zzz"]`) → treated as missing, never a crash. (Task 4 test `test_rating_bad_values`.)
4. `website` variants (`http://`, upper case, trailing slash, `?query`, a creator page with no game path) → normalized or skipped. (Task 1 test `test_itch_url_variants`.)
5. A settings file with `"sort": 3` read by the new app keeps Rating; any other unknown value falls back to Name. (Task 5 test `test_settings_sort_rating`.)

---

### Task 1: itch.io page parsing, genre mapping and the ratings cache (Python, pure)

**Files:**
- Create: `tools/itch.py`
- Create: `tests/data/itch_rated.html`, `tests/data/itch_pc_only.html`, `tests/data/itch_no_rating.html` (small hand-written pages that copy only the relevant structures: the JSON-LD `aggregateRating`, the info table "Genre" row with `<a>` links, and `<strong class="name" title="file.gb">` upload names)
- Test: `tests/test_itch.py`

**Interfaces:**
- Produces (all in `tools/itch.py`):
  - `GENRES = ["action","adventure","arcade","platformer","puzzle","rpg","shooter","racing","sports","strategy","music"]`
  - `itch_url(website: str | None) -> str | None` — returns `https://<user>.itch.io/<game>` (lower-cased host, no trailing slash/query/fragment), `http` upgraded to `https`; `None` for anything else, including a bare `https://<user>.itch.io/`.
  - `parse_page(html: str) -> dict` — `{"r": float|None, "rc": int|None, "genres": [str], "uploads": [str]}`. `r` from JSON-LD `ratingValue` (string or number), `rc` from `ratingCount`; any parse failure → `None`. `genres` = link texts in the "Genre" row. `uploads` = upload file names.
  - `fits_system(uploads: list[str], sysid: str) -> bool` — true if any upload ends with an extension from `EXTS[sysid]` (same table as `validate_source.py`; add `.pocket` for nothing — exact match only), case-insensitive.
  - `map_genres(raw: list[str]) -> list[str]` — lower-case, strip, drop `event:*`, map through `GENRE_MAP`, de-duplicate, return in `GENRES` order.
  - `GENRE_MAP: dict[str, str]` — at least: `action→action, action-adventure→adventure, adventure→adventure, arcade→arcade, platform→platformer, platformer→platformer, puzzle→puzzle, rpg→rpg, role playing→rpg, role-playing→rpg, roguelike→rpg, roguelite→rpg, shooter→shooter, shoot em up→shooter, shoot 'em up→shooter, shmup→shooter, racing→racing, sports→sports, strategy→strategy, tactics→strategy, card game→strategy, rhythm→music, music→music`. Extend as the builder sees fit.
  - `update_cache(cache: dict, game_id: str, result: dict | None, today: str) -> None` — `result` is `{"r","rc","g"}` on success (resets `misses` to 0, sets `checked`), `None` on failure (`misses += 1`, keeps values; deletes the entry at `misses >= 4`; creates nothing for an unknown id).

- [ ] **Step 1: Write the failing tests** in `tests/test_itch.py` (load `tools/itch.py` the same way `test_tools.py` loads `build_catalog`):

```python
def test_parse_rated_page(self):
    p = itch.parse_page(read("itch_rated.html"))
    self.assertEqual((p["r"], p["rc"]), (4.7, 23))
    self.assertEqual(p["genres"], ["Adventure", "Role Playing"])
    self.assertIn("moki.gb", p["uploads"])

def test_parse_missing_and_odd_values(self):
    self.assertEqual(itch.parse_page(read("itch_no_rating.html"))["r"], None)
    self.assertEqual(itch.parse_page('"aggregateRating":{"ratingCount":"x","ratingValue":"abc"}')["rc"], None)
    self.assertEqual(itch.parse_page("")["uploads"], [])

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

def test_map_genres(self):
    self.assertEqual(itch.map_genres(["event:gbcompo23", "RPG", "Role Playing", "Adventure", "Weird"]),
                     ["adventure", "rpg"])

def test_cache_rules(self):
    c = {}
    itch.update_cache(c, "g1", {"r": 4.5, "rc": 9, "g": ["rpg"]}, "2026-11-30")
    self.assertEqual(c["g1"]["misses"], 0)
    for _ in range(3): itch.update_cache(c, "g1", None, "2026-12-07")
    self.assertEqual((c["g1"]["r"], c["g1"]["misses"]), (4.5, 3))
    itch.update_cache(c, "g1", None, "2026-12-28")
    self.assertNotIn("g1", c)
    itch.update_cache(c, "nope", None, "2026-12-28")
    self.assertNotIn("nope", c)
```

- [ ] **Step 2: Run them, expect failure** — `python -m unittest tests.test_itch -v` → ImportError / FileNotFoundError for `tools/itch.py`.
- [ ] **Step 3: Implement `tools/itch.py`** with the interfaces above. Regexes only (no HTML parser dependency): JSON-LD via `"aggregateRating"\s*:\s*\{[^}]*\}` then `json.loads` of that object; Genre row via the `<td>Genre</td><td>…</td>` cell; uploads via `class="name"[^>]*title="([^"]+)"` or `title="…" class="name"` (accept either attribute order).
- [ ] **Step 4: Run** `python -m unittest tests.test_itch -v` → all pass; `python -m unittest discover tests` → all pass.
- [ ] **Step 5: Commit** — `git add tools/itch.py tests/test_itch.py tests/data/itch_*.html && git commit -m "itch.io page parsing, genre mapping and ratings cache"`

### Task 2: Wire ratings into the catalog build and the weekly workflow

**Files:**
- Modify: `tools/build_catalog.py` (`from_repo`, `from_extra`, `build_output`, `main`)
- Modify: `.github/workflows/catalog.yml` (commit `tools/ratings.json`)
- Create: `tools/ratings.json` (`{}` to start)
- Modify: `tools/extra_sources.json` only to document the new optional keys if it has a header comment; no data changes required
- Test: `tests/test_tools.py`

**Interfaces:**
- Consumes: everything in `tools/itch.py` (Task 1).
- Produces:
  - `from_repo` entries carry temporary `_web` (Hub `website`) and `_tags` (Hub `tags`) keys; `from_extra` entries carry `_web` from an optional `website` key and `_tags` from an optional `genres` list.
  - `fetch_ratings(games, cache, today, fetch=None, robots=None, delay=1.0) -> dict` — for each game with `itch_url(_web)`: skip if `robots` disallows; call `fetch(url) -> str | None` (default: urllib GET with the User-Agent, 15 s timeout, one retry); on HTML, `parse_page`; if `fits_system(uploads, s)` → `update_cache(cache, id, {"r","rc","g": map_genres(page genres)}, today)`; if the page loads but fails the same-game check → remove any cache entry for that id; on `None` → `update_cache(..., None, ...)`. `time.sleep(delay)` between requests. Returns `{"fetched": n, "failed": n, "no_rating": n, "mismatch": n}`.
  - `apply_ratings(games, cache) -> None` — sets `r` (rounded to 1 decimal) and `rc` from the cache when both are present and valid; sets `g` = `map_genres(_tags)` merged with cached `g`, in `GENRES` order, omitted if empty. Deletes every key starting with `_`.
  - `main()` gains `--no-ratings` (use the cache, no network). Loads/saves `tools/ratings.json` with `load_json`-style helper, sorted keys, `indent=1`. Prints the summary line `ratings: fetched N, failed N, no rating N, mismatch N`, and `::warning::itch.io: more than half of the rating fetches failed` when `failed > fetched / 2` and `fetched + failed > 0`. Also prints the 30 most common unmapped raw tags.
- `catalog.yml`: `git add catalog/catalog.json tools/first_seen.json tools/ratings.json`.

- [ ] **Step 1: Write the failing tests** in `tests/test_tools.py`, class `Ratings`, using a fake `fetch` that returns fixture HTML by URL and `robots=lambda url: True`, `delay=0`:

```python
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
```

Also extend `test_old_keys_still_present` so the shipped catalog's games still all have `id t d s k l y x u f a`.

- [ ] **Step 2: Run** `python -m unittest tests.test_tools -v` → the new tests fail (`AttributeError: fetch_ratings`).
- [ ] **Step 3: Implement** the interfaces above in `tools/build_catalog.py` and the workflow line.
- [ ] **Step 4: Run** `python -m unittest discover tests` → all pass. Run `python tools/build_catalog.py --no-ratings --out <scratch>/c.json` → completes, prints the summary with zeros, the output loads with `json.load`.
- [ ] **Step 5: Commit** — `git add tools/build_catalog.py tools/ratings.json .github/workflows/catalog.yml tests/test_tools.py && git commit -m "Catalog build: itch.io ratings and genres with a weekly cache"`

### Task 3: Genres in custom sources: validator and format doc

**Files:**
- Modify: `tools/validate_source.py`
- Modify: `docs/SOURCE_FORMAT.md`
- Test: `tests/test_tools.py` (class `Validate`)

**Interfaces:**
- Consumes: `GENRES` from `tools/itch.py` (import it; keep `validate_source.py` runnable on its own by falling back to an inline copy if the import fails, since users download that one file).
- Produces: validator rule — `g` optional; if present it must be a list of at most 4 strings, each in `GENRES`; anything else is reported as one problem line per game (`<id>: g must be a list of up to 4 genres from: action, adventure, …`). `r`/`rc` in a non-trusted source produce a note line `<id>: r/rc are ignored in custom sources` (not a failure: exit code unaffected).
- Doc: add `g` to the key table ("Genres, up to 4, from: action adventure arcade platformer puzzle rpg shooter racing sports strategy music", required: no) and add `r`, `rc` to the sentence listing official-only keys.

- [ ] **Step 1: Write the failing tests**:

```python
def test_validate_genres(self):
    ok = {"v": 1, "games": [dict(CLEAN_GAME, g=["rpg", "puzzle"])]}
    bad = {"v": 1, "games": [dict(CLEAN_GAME, g=["rpg", "zzz"]), dict(CLEAN_GAME, id="b", g="rpg"),
                             dict(CLEAN_GAME, id="c", g=["action","adventure","arcade","puzzle","rpg"])]}
    self.assertEqual(run_validate(ok).returncode, 0)
    r = run_validate(bad)
    self.assertEqual(r.returncode, 1); self.assertEqual(r.stdout.count("g must be"), 3)

def test_validate_ratings_ignored_note(self):
    r = run_validate({"v": 1, "games": [dict(CLEAN_GAME, r=4.5, rc=9)]})
    self.assertEqual(r.returncode, 0); self.assertIn("ignored in custom sources", r.stdout)
```

(`CLEAN_GAME` / `run_validate` = small helpers writing a temp file and running the script with `subprocess`, matching how the existing `Validate` tests call it.)
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** the rule and the doc edits.
- [ ] **Step 4: Run** `python -m unittest discover tests` → pass. `python tools/validate_source.py catalog/catalog.json --trusted` → exit 0.
- [ ] **Step 5: Commit** — `git commit -am "Custom sources: optional genres (g); validator and format doc"`

### Task 4: Catalog parsing of r / rc / g (C, pure)

**Files:**
- Modify: `source/catalog.h`, `source/catalog.c` (`make_game`, `free`)
- Create: `tests/data/rated.json` (official), `tests/data/untrusted_rated.json` (custom)
- Test: `tests/test_catalog.c`

**Interfaces:**
- Produces in `catalog.h`:
  - `#define GENRE_COUNT 11`
  - `extern const char *const GENRE_IDS[GENRE_COUNT];` / `extern const char *const GENRE_NAMES[GENRE_COUNT];` (the fixed list and display names, same order)
  - `int genre_find(const char *id);` → index or -1
  - `Game` gains `float rating; int rating_count; uint16_t genres;` (`rating = -1.0f`, `rating_count = 0` when absent; `genres` bit i = `GENRE_IDS[i]`)
  - `#define RATED_MIN 5` and `bool game_is_rated(const Game *g);` → `g->rating >= 0 && g->rating_count >= RATED_MIN`
- Parse rules: trusted — `r` number in [0,5] and `rc` integer >= 0, both required together, else no rating; `g` array, each string looked up with `genre_find`, others ignored. Untrusted — `r`/`rc` ignored; `g` as trusted but at most the first 4 valid genres kept. A non-array `g` is ignored. None of this ever rejects the game.

- [ ] **Step 1: Write the failing tests**:

```c
static void test_rating_parse(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/rated.json"));
    const Game *a = find(&c, "rated-a");       /* "r":4.7,"rc":23,"g":["rpg","adventure","zzz"] */
    CHECK(a->rating > 4.69f && a->rating < 4.71f && a->rating_count == 23 && game_is_rated(a));
    CHECK(a->genres == ((1u << genre_find("rpg")) | (1u << genre_find("adventure"))));
    const Game *b = find(&c, "few-votes");     /* "r":5,"rc":2 */
    CHECK(!game_is_rated(b) && b->rating_count == 2);
    const Game *n = find(&c, "no-rating");     /* no r/rc/g */
    CHECK(n->rating < 0 && n->rating_count == 0 && n->genres == 0);
    catalog_free(&c);
}

static void test_rating_bad_values(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/rated.json"));
    /* "bad-str":"r":"4.7"  "bad-big":"r":7,"rc":9  "bad-neg":"r":4,"rc":-2  "bad-g1":"g":"rpg"  "bad-g2":"g":[1,"zzz"] */
    CHECK(find(&c, "bad-str")->rating < 0);
    CHECK(find(&c, "bad-big")->rating < 0);
    CHECK(find(&c, "bad-neg")->rating < 0);
    CHECK(find(&c, "bad-g1")->genres == 0 && find(&c, "bad-g2")->genres == 0);
    CHECK(c.count == 8); /* bad values never drop a game */
    catalog_free(&c);
}

static void test_untrusted_ratings_ignored(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/untrusted_rated.json", 1, "cus", false) == 1);
    /* "r":5,"rc":999,"g":["action","adventure","arcade","platformer","puzzle"] */
    CHECK(c.games[0].rating < 0 && c.games[0].rating_count == 0);
    CHECK(__builtin_popcount(c.games[0].genres) == 4 && !(c.games[0].genres & (1u << genre_find("puzzle"))));
    catalog_free(&c);
}
```

(`find` = small helper looking a game up by id; add it if `test_catalog.c` lacks one.)
- [ ] **Step 2: Run** the C tests (command below) → compile failure / CHECK failures.
- [ ] **Step 3: Implement** in `catalog.c`.
- [ ] **Step 4: Run** `wsl -d Ubuntu -u root -- bash -lc 'cd "/mnt/d/cc outputs/retrobrew3ds" && docker run --rm --security-opt seccomp=unconfined -v "$PWD":/src -w /src devkitpro/devkitarm:latest make -C tests'` → every test file prints `all passed`.
- [ ] **Step 5: Commit** — `git commit -am "Catalog: parse itch.io rating, rating count and genres"` (add the two new fixture files).

### Task 5: Ranking, Rating sort and home rows (C, pure)

**Files:**
- Modify: `source/feed.h`, `source/feed.c`, `source/store.h`, `source/store.c` (settings load), `source/app.h` (`MAX_ROWS`)
- Test: `tests/test_feed.c`, `tests/test_store.c`

**Interfaces:**
- Consumes: `game_is_rated`, `genres`, `GENRE_*` (Task 4).
- Produces:
  - `store.h`: `SortKey` gains `SORT_RATING = 3`. Settings load accepts 0-3, anything else → `SORT_NAME`.
  - `feed.h`: `#define SCORE_C 10.0f`; `float feed_mean_rating(const Catalog *c);` (mean `rating` over rated games; 0 if none); `float feed_score(const Game *g, float m);` (formula from Global Constraints; only meaningful for rated games).
  - `feed_sort(..., SORT_RATING, desc)`: by `feed_score` with `m = feed_mean_rating(c)` computed once per call; unrated games always last in both directions; ties keep input order. `desc=true` = best first.
  - `RowKind` gains, **appended at the end**: `ROW_TOP, ROW_POPULAR, ROW_GENRE`. `FeedRow` gains `int genre;` (-1 unless `ROW_GENRE`).
  - `feed_build_home` row order: Featured, Top rated, Popular, New, Recently added, Your favorites, Installed, systems, then one `ROW_GENRE` row per genre (in `GENRE_IDS` order) with at least `GENRE_ROW_MIN 3` games, titled with `GENRE_NAMES[i]`, holding all its games sorted by name. Top rated: rated games by score desc, cap 20, titled "Top rated". Popular: rated games by `rating_count` desc (ties: score desc), cap 20, titled "Popular". Both omitted when empty.
  - `int feed_filter_row(const Catalog *c, const Store *s, int *out, int row, int genre);` — the full (uncapped) member list of a row kind in catalog order, used by Browse: Top/Popular = rated games; Genre = games with that bit; the existing kinds keep their current rules (move the switch from `scr_browse.c::rebuild` here). `ROW_SYSTEM` is not handled here (Browse already uses `feed_filter`).
  - `app.h`: `MAX_ROWS 32`.

- [ ] **Step 1: Write the failing tests** in `tests/test_feed.c` (extend `mk` or set `rating/rating_count/genres` after it):

```c
static void test_score_and_top_rated(void) {
    /* A: 5.0 x 5, B: 4.6 x 200, C: 4.9 x 2 (unrated), D: unrated */
    ... build catalog ...
    float m = feed_mean_rating(&c);              /* mean of A and B = 4.8 */
    CHECK(m > 4.79f && m < 4.81f);
    CHECK(feed_score(&gs[1], m) > feed_score(&gs[0], m)); /* many votes beat few */
    int idx[4] = {0,1,2,3};
    feed_sort(&c, idx, 4, SORT_RATING, true);
    CHECK(idx[0] == 1 && idx[1] == 0);           /* unrated last, input order kept */
    CHECK(idx[2] == 2 && idx[3] == 3);
    feed_sort(&c, idx, 4, SORT_RATING, false);
    CHECK(idx[0] == 0 && idx[1] == 1);           /* still unrated last when ascending */
}

static void test_home_rows_with_ratings_and_genres(void) {
    /* 1 featured game, 4 rpg games (2 rated), 2 puzzle games, no favorites/installed */
    int n = feed_build_home(&c, &s, rows, 32);
    CHECK(rows[0].kind == ROW_FEATURED && rows[1].kind == ROW_TOP && rows[2].kind == ROW_POPULAR);
    CHECK(rows[2].items[0] == /* the one with more ratings */ ...);
    /* genre rows come after system rows; puzzle (2 games) has no row */
    CHECK(rows[n-1].kind == ROW_GENRE && rows[n-1].genre == genre_find("rpg") && rows[n-1].n == 4);
    CHECK(strcmp(rows[n-1].title, "RPG") == 0);
    feed_free_rows(rows, n);
}

static void test_no_rated_games(void) {
    /* catalog with no rated games */
    CHECK(feed_mean_rating(&c) == 0.0f);
    int idx[3] = {0,1,2};
    feed_sort(&c, idx, 3, SORT_RATING, true);
    CHECK(idx[0] == 0 && idx[1] == 1 && idx[2] == 2);
    int n = feed_build_home(&c, &s, rows, 32);
    for (int i = 0; i < n; i++) CHECK(rows[i].kind != ROW_TOP && rows[i].kind != ROW_POPULAR);
    feed_free_rows(rows, n);
}

static void test_filter_row_uncapped(void) {
    /* 30 rated games */
    CHECK(feed_filter_row(&c, &s, out, ROW_TOP, -1) == 30);
    CHECK(feed_filter_row(&c, &s, out, ROW_GENRE, genre_find("rpg")) == /* rpg count */ ...);
}
```

and in `tests/test_store.c`:

```c
static void test_settings_sort_rating(void) {
    write_file(dir "/settings.json", "{\"sort\":3}");  store_init(&s, dir); CHECK(s.set.sort == SORT_RATING); store_free(&s);
    write_file(dir "/settings.json", "{\"sort\":9}");  store_init(&s, dir); CHECK(s.set.sort == SORT_NAME);   store_free(&s);
}
```

(Fill in the `...` with the concrete fixture you build; the assertions shown are the requirements.)
- [ ] **Step 2: Run** the C tests → fail.
- [ ] **Step 3: Implement.** `scr_browse.c` and `scr_home.c` must still compile after the `RowKind` / `FeedRow` changes (this task may make the minimal compile fixes; UI behaviour is Task 6).
- [ ] **Step 4: Run** the C tests → all pass. Run the 3DS build (command in Task 6 Step 4) → links.
- [ ] **Step 5: Commit** — `git commit -am "Feed: weighted rating score, Rating sort, Top rated / Popular / genre rows"`

### Task 6: Screens: Home, Browse, Details, tiles, About

**Files:**
- Modify: `source/scr_home.c`, `source/scr_browse.c`, `source/screens.h`, `source/scr_details.c`, `source/tiles.c`, `source/scr_settings.c` (About credits), `README.md`

**Interfaces:**
- Consumes: Task 4 and Task 5 interfaces.
- Produces:
  - `browse_open(const char *sys, int row, int genre, const char *srch)` (new `genre` parameter; every caller updated; -1 = none).
  - Browse: `rebuild` uses `feed_filter_row` for row kinds. Intrinsic (pre-sort) order: Top rated = `SORT_RATING` desc, Popular = rating count desc, Genre = name asc; Featured/New/Added unchanged. Sort button cycles Name → Developer → Date → Rating (`% 4`), label "Rating", Rating defaults to `desc = true`. Header title for a genre row = genre name.
  - Browse genre filter: **SELECT** cycles All → each genre (`GENRE_NAMES` order) → All, combined with console and search filters; shown in the header title as `<title> · <Genre>`; the footer lists `SELECT Genre`. Empty result uses the existing empty-state text.
  - Details: under the title, rated → five stars (filled/half/empty by `rating`, drawn with `app_draw_star`) + `4.7 · 23 ratings on itch.io`; unrated → `Unrated` in `COL_DIM`. Genre chips (`GENRE_NAMES`) via `app_draw_chip` after the existing chips.
  - Tiles: rated games get a small pill `★4.7` in the bottom-right corner; when the custom-source "?" badge occupies that corner, place the pill to its left. Unrated → nothing.
  - About: add the line "Ratings and genres from itch.io". README: features list mentions ratings, Top rated / Popular, genres, Rating sort, SELECT genre filter; credits line for itch.io; controls table gains SELECT.

- [ ] **Step 1: Implement** the above.
- [ ] **Step 2: Run** the C tests → all pass (no pure-module regressions).
- [ ] **Step 3: Build** — `wsl -d Ubuntu -u root -- bash -lc 'cd "/mnt/d/cc outputs/retrobrew3ds" && docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm:latest make CATALOG_URL=https://raw.githubusercontent.com/yousefnajjar101/retrobrew3ds/main/catalog/catalog.json'` → `built ... retrobrew3ds.3dsx`, no warnings from the changed files.
- [ ] **Step 4: Commit** — `git commit -am "Screens: ratings, Unrated label, genre rows and filter, Rating sort"`

### Task 7: Real data, version bump and emulator check

**Files:**
- Modify: `tools/ratings.json`, `catalog/catalog.json`, `romfs/catalog.json`, `source/app.h` (`APP_VERSION "2.1.0"`)

- [ ] **Step 1: Build the real catalog** — `python tools/build_catalog.py` (network; ~10-15 min at 1 req/s). Expected: summary line with `fetched` in the hundreds, `failed` well under half; `catalog/catalog.json` still 1,157 games, every game still has the old keys; spot-check Moki (`gb-sleepingpandagames__moki-the-monster-kid`) has `r`, `rc`, `g` containing `rpg`. Copy to `romfs/catalog.json` (identical files, as today). `python tools/validate_source.py catalog/catalog.json --trusted` → exit 0.
- [ ] **Step 2: Bump** `APP_VERSION` to `"2.1.0"`. Leave `tools/app_version.json` at 2.0.0 (bumped after release).
- [ ] **Step 3: Run all tests** (Python + C) → pass. Build the .3dsx and a .cxi for Azahar.
- [ ] **Step 4: Emulator check** (Azahar, local catalog server on `127.0.0.1:8765` via `catalog_url.txt` as before): Home shows Top rated and Popular after Featured with `★` pills; genre rows after the console rows; a Top rated row opened in Browse shows more than 20 games in score order; R cycles to "Rating"; SELECT cycles genres and the header shows the genre; a rated game's details show stars + "ratings on itch.io"; an NES game shows "Unrated"; About shows the itch.io credit. Remove test files from the emulated SD and restore any Azahar config afterwards.
- [ ] **Step 5: Commit** — `git add tools/ratings.json catalog/catalog.json romfs/catalog.json source/app.h && git commit -m "v2.1.0: catalog with itch.io ratings and genres"`
