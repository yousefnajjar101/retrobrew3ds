# Ratings, popular list and genres: design

Status: draft for approval (2026-11-29)

## Why

People should be able to find good games among 1,157 without scrolling through all of them. Today the app offers Featured (35 hand picks), New, Recently added, one row per console, sorting by name/developer/date, and a text search. Nothing says which games players liked, and there is no way to browse by kind of game.

## Goals

- Show a star rating on each game that has enough player ratings, and an **Unrated** label on the rest.
- New home rows: **Top rated** and **Popular**.
- Browse by **genre** (RPG, Puzzle, Platformer, ...): genre rows on Home and a genre filter in Browse.
- New Browse sort: **Rating**.

## Non-goals

- No ratings made inside the app, no accounts, no server.
- No scores from Metacritic or other review sites (they don't cover homebrew, and Metacritic forbids scraping).
- No mixing of other signals (GitHub stars, jam placings) into the star rating. Jam placings may become badges later; not in this work.

## Anti-goals (failure even if it works)

- A game with one 5-star vote outranking well-loved games.
- The app collecting anything about its users.
- Breaking v1.x / v2.0 apps that read the same catalog.
- Hammering itch.io: the weekly job must be slow and polite.
- Showing a rating as RetroBrew's own opinion. It is always labelled as coming from itch.io.

## Approach (chosen: A)

| | Approach | Trade-off |
|---|---|---|
| **A (chosen)** | The weekly catalog job reads each game's itch.io page and stores rating, rating count and genres in the catalog. | No server, free, nothing collected from users, works offline. Ratings refresh weekly; games without an itch.io page are Unrated. |
| B | A plus GitHub stars and jam placings for games not on itch.io. | Fewer Unrated games, but those signals don't mean the same as stars and would make the rating less trustworthy. About twice the work. |
| C | Ratings made in the app, stored on a server. | Every game can be rated, but needs a paid server, upkeep, anti-spam, and starts at zero. |

The user picked A.

## Where the data comes from

**Rating source: itch.io.** Most Homebrew Hub entries have a `website` field. A sample of 60 Game Boy entries found 27 pointing at an itch.io game page (GBA entries also use itch.io, e.g. `notimplementedlife.itch.io/a-4d-christmas`). Each itch.io game page carries schema.org data meant for search engines:

```
"aggregateRating":{"@type":"AggregateRating","ratingCount":3,"ratingValue":"4.7"}
```

itch.io's robots.txt allows game pages (it disallows `/search`, downloads, checkout, embeds). Expected coverage: roughly 500-600 games.

**Genre sources, merged:**
1. Homebrew Hub `tags` (in the cloned database already, e.g. `["event:gbcompo23","Adventure","RPG"]`). Tags starting with `event:` are not genres.
2. The itch.io page's "Genre" row (e.g. Adventure, Role Playing).
3. Curated entries (`tools/extra_sources.json`): an optional `genres` list written by hand.

Both raw tag sets are mapped onto one **fixed genre list** (below). Unknown tags are dropped. A game can have several genres, or none.

## Fixed genre list

`action, adventure, arcade, platformer, puzzle, rpg, shooter, racing, sports, strategy, music`

Display names: Action, Adventure, Arcade, Platformer, Puzzle, RPG, Shooter, Racing, Sports, Strategy, Music.

The mapping table (lower-cased raw tag -> genre) lives in `tools/build_catalog.py`, e.g. `"role playing" -> rpg`, `"rpg" -> rpg`, `"shoot em up" / "shmup" -> shooter`, `"platform" / "platformer" -> platformer`, `"puzzle" -> puzzle`. The builder writes the full table; tags it doesn't map are ignored, and the build prints the 30 most common unmapped tags so the table can be extended.

## Catalog format (added keys only)

Per game, official catalog only:

| Key | Type | Meaning |
|---|---|---|
| `r` | number, 1 decimal, 0.0-5.0 | itch.io average rating |
| `rc` | integer >= 0 | itch.io rating count |
| `g` | array of strings from the fixed list | genres |

Games with no itch.io rating simply have no `r`/`rc`. Games with no genres have no `g`. Older apps ignore unknown keys (same rule that let v1.x read v2.0's `ft`/`a`/`app`), so nothing breaks.

**Custom/untrusted sources:** `r` and `rc` are **ignored** (a source could invent ratings), the same way `ft` is ignored today. `g` is accepted from any source but filtered to the fixed list, at most 4 genres per game; unknown values are dropped. (My call: genres are harmless and let custom sources show up in genre browsing.) `docs/SOURCE_FORMAT.md` and `tools/validate_source.py` learn about `g`.

## Weekly job (tools/build_catalog.py, .github/workflows/catalog.yml)

- **Where the page URL comes from:** Homebrew Hub entries: their `website` field (and `tags` for genres); `from_repo()` must start reading both. Curated entries in `tools/extra_sources.json`: a new optional `website` key, filled in by hand. Only URLs of the form `https://<user>.itch.io/<game>` are used; anything else is skipped. (My call.)
- For each such game, fetch the page and read `aggregateRating` (ratingValue, ratingCount) and the Genre row.
- **Same-game check:** the rating is used only if the page's download list includes a file with an extension that fits the game's system (e.g. `.gb`/`.gbc` for gb/gbc, `.gba` for gba, `.nes` for nes). This filters out PC-only projects, jam pages and collections that would carry another game's rating. Genres from a page that fails the check are not used either. (My call.)
- **robots.txt** is fetched once per run with Python's `urllib.robotparser`; any disallowed page is skipped. (My call.)
- **Politeness:** one request at a time, at least 1 second apart, a clear User-Agent (`retrobrew-catalog/1 (+https://github.com/yousefnajjar101/retrobrew3ds)`), 15 s timeout, no retries beyond one. ~600 pages ≈ 10-12 minutes per week.
- **Cache:** results are kept in `tools/ratings.json` (`{game_id: {"r":4.7,"rc":3,"g":[...],"checked":"YYYY-MM-DD","misses":0}}`), committed by the workflow like `first_seen.json`. If a fetch fails (network, 404, 429, page changed), the last known values are kept and `misses` goes up by one; a success resets it. An entry with `misses >= 4` is dropped.
- **If itch.io fails as a whole** (blocked, markup change): the job still publishes the catalog with cached values, and prints a summary (pages fetched / failed / no rating found). If more than half the fetches fail, the workflow step ends with a GitHub warning annotation so it shows in the Actions tab, but the catalog commit still happens. (My call.)
- `--no-ratings` flag skips fetching (uses the cache only), for local builds and tests.
- The workflow commits `tools/ratings.json` along with the catalog.

## Scores and thresholds

- **Shown rating:** stars and the number appear only when `rc >= 5`. Below that the game shows **Unrated**. (My call: 5 is low enough that many games qualify, high enough that one friend's vote doesn't count.)
- **Top rated ranking** uses a weighted score, so a few votes can't win:
  `score = (C * m + r * rc) / (C + rc)` with `C = 10` and `m` = the average `r` over all rated games in the catalog (computed by the app at load time).
  Only games with `rc >= 5` are eligible.
- **Popular** = sorted by `rc` (number of ratings), descending, `rc >= 5`. It is honest about what it measures: in the details screen the count reads "23 ratings on itch.io".
- Ties: keep catalog order (stable sort).

## App changes

**Catalog parsing (catalog.c/h):** `Game` gains `float rating` (-1 if none), `int rating_count`, `uint16_t genres` (bitmask over the fixed list). Trusted: read `r`, `rc`, `g`; reject `r` outside 0-5 or `rc` < 0 (treated as no rating). Untrusted: as described above.

**Shared helper:** `bool game_is_rated(const Game *g)` (`rc >= 5`), `float game_score(const Game *g, float m)`, genre id/name table.

**Home (feed.c, scr_home.c):** row order becomes:
Featured, **Top rated**, **Popular**, New, Recently added, Your favorites, Installed, one row per console, then **one row per genre** that has at least 3 games, in the fixed list order. Top rated and Popular hold up to 20 games each; genre rows hold all their games, like console rows. Rows with no games are omitted (as today). `MAX_ROWS` in `app.h` (24 today) rises to 32 so genre rows aren't silently dropped; 5 + 2 + 13 consoles + 11 genres = 31. (My call.)

**Browse (scr_browse.c):**
- New sort key `SORT_RATING = 3` (store.h): by weighted score, unrated games always last in both directions (same rule as empty dates). The saved setting keeps working because the enum only grows.
- Genre filter: a new header button / key cycles All -> Action -> ... -> Music. Combined with console and search filters.
- Opening a Top rated / Popular / genre row in Browse shows the **full** eligible list (all games with `rc >= 5`, or all games in that genre), not just the 20 on Home. Default order: Top rated by weighted score, Popular by `rc`, genre rows by name; the user's chosen sort applies once they change it, the same way Featured/New/Added work today. (My call.)

**Details (scr_details.c):** a line under the title: `★★★★☆ 4.7 · 23 ratings on itch.io`, or `Unrated` in a muted colour. Genres shown as small chips next to the existing info chips.

**Tiles (tiles.c):** rated games get a small star + number (e.g. `★4.7`) in a corner that doesn't collide with the NEW / installed badges. Unrated games show nothing on the tile (the Unrated label lives on the details screen, to keep the grid uncluttered). (My call.)

**About / credits:** "Ratings and genres from itch.io" added to the About screen and README.

Text sketch:

```
Home                                   Details
┌ Top rated ─────────────────┐         Moki, the Monster Kid
│ [★4.8] [★4.7] [★4.7] ...   │         ★★★★★ 4.7 · 23 ratings on itch.io
├ Popular ───────────────────┤         [GB] [RPG] [Adventure] [MIT]
│ ...                        │
├ RPG ───────────────────────┤         (unrated game)
│ ...                        │         Unrated
```

## Constraints

- Hard project rules still apply: no commercial games, hacks of commercial games or ROM-site links. Ratings don't change which games are in the catalog.
- The weekly job reads only public itch.io game pages and respects robots.txt.
- Catalog stays backward compatible (added keys only).
- ARM EABI: enums are 1 byte; never store -1 in an enum (use int for "none").
- Old 3DS performance: score computation happens once at load / reload, not per frame.
- Tests: host C tests for parsing (`r`/`rc`/`g` trusted vs untrusted, bad values), score, sort and home rows; Python tests for itch.io page parsing (from saved HTML fixtures, no network), genre mapping and the cache rules.

## Left to the builder

- Exact tile badge position and colours, within the existing UI style.
- Which key/button cycles the genre filter in Browse, following the current controls layout (the footer must list it).
- The full raw-tag -> genre mapping table.
- Release as v2.1.0 (APP_VERSION, tools/app_version.json), following the existing release order.
