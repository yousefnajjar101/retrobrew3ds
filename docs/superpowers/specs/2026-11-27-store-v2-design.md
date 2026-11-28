# RetroBrew 3DS v2.0: store redesign

## Intent

The user wants RetroBrew to feel like a real 3DS store, in the spirit of Universal-Updater and the look of hShop, instead of a plain list. They picked a single big release, v2.0, over two smaller ones, accepting a longer wait and more risk in exchange for a polished result on day one.

The audience is people with a modded 3DS who want free, legal homebrew games without hunting for them on GitHub.

## Goals

1. **Front page**, in the style of hShop's home screen:
   - A rotating **Featured** card on the top screen.
   - Rows of game tiles with artwork on the bottom screen: **Featured**, **New**, **Recently added**, **Your favorites**, **Installed**, then one row per console.
2. **Browsing**:
   - Sort by name, developer or date, ascending or descending.
   - Toggle between a **grid** view (art thumbnails) and a **list** view.
   - Filter by console, and search (the existing search stays).
3. **Favorites**:
   - A star button on each game, plus a Favorites row.
4. **Badges** on tiles and in game details: Installed, Update available, New, Favorite.
5. **Download queue**:
   - Downloads run on a background thread, so you can keep browsing.
   - Several games can be queued.
   - A small progress bar shows in the header, and a Downloads screen lets you cancel or retry.
6. **Updates for games**:
   - The app records what it installed and from which URL.
   - When the catalog's URL for that game changes, it shows "Update available".
   - An **Update all** button lives on the Installed row and the Downloads screen.
7. **Settings screen**:
   - Default view (grid or list) and default sort.
   - Downloads folder, with the default `sd:/roms`.
   - Show art (on/off, to save data and speed).
   - Auto-check for app updates (on/off).
   - Clear art cache.
   - A credits/licence page.
8. **Self-update**:
   - The catalog announces the latest app version.
   - When it is newer, the app offers to update itself:
     - **.cia build:** downloads the CIA and installs it with the AM service (`am:net` is already in `cia.rsf`), then asks you to restart.
     - **.3dsx build:** downloads the new `.3dsx` over `sdmc:/3ds/retrobrew3ds.3dsx` (write to a temp file, then rename).

## Non-goals

- **No user-added store sources.** Universal-Updater's UniStore lets anyone add a catalog by URL or QR code. That would let RetroBrew download commercial ROMs, which the project forbids. The existing hidden catalog-URL override file stays as a developer tool, but there is no menu option for it.
- **No home-menu forwarder icons yet.** That is the next project, after v2.0.
- No download counts or a "Popular" row. We have no server to count downloads, and we won't add tracking.
- No translations in v2.0. All UI strings go in one place, so translations can be added later.

## Anti-goals (a failure even if it works)

- Any path by which commercial ROMs or ROM-site links can enter the app.
- A UI that stutters or freezes during downloads or art loading. The current app blocks the whole UI while downloading; v2.0 must not.
- Breaking existing users' downloads:
  - Games already in `sd:/roms/<sys>/` must still show as installed.
  - The `.cia` must keep its title ID, so it upgrades in place.
- A crash on real hardware that the emulator didn't show. Azahar testing is required, and the loader-level checks (`ctrtool` exheader) must be repeated for the `.cia`.

## Constraints

- **Toolkit:** C, libctru, citro2d, curl (mbedTLS), cJSON and stb_image, as today. No new libraries.
- **Memory:** an old 3DS gives apps about 64 MB.
  - Thumbnails go in **one 512×512 RGBA8 texture atlas** of 64 slots at 64×64 each, about 1 MB, reused least-recently-used first.
  - The big detail image keeps the existing two 256×256 textures.
- **Bandwidth:** thumbnails are made on the 3DS from the same screenshot URL (`"i"`). They are cached on the SD card as small PNGs (`sdmc:/3ds/RetroBrew/thumbs/<id>.png`).
  - We don't host thumbnails in the GitHub repo. The screenshots belong to the game authors, and we only cache them locally, as the app does today.
- **Catalog delivery:** the catalog stays a single JSON file on GitHub raw. Older app versions must keep working with the new catalog, so new keys are only ever added, never renamed or removed.
- **Build:** the WSL + Docker devkitARM build and the GitHub Actions CI stay as they are. The release is made from CI artifacts.

## Catalog changes (backward compatible)

Each game gets these new optional keys:

| Key | Meaning | Source |
|---|---|---|
| `ft` | `1` if Featured | set for every curated entry in `tools/extra_sources.json`, plus an optional `featured: true` flag there |
| `a` | date first added to the catalog, `YYYY-MM-DD` | `build_catalog.py` keeps a `tools/first_seen.json` map. Existing games get today's date on the first run, except that games already in today's catalog backfill to their `y` date, so the "Recently added" row isn't all one day. |

A new top-level object:

```json
"app": { "version": "2.0.0",
         "cia":  "https://github.com/yousefnajjar101/retrobrew3ds/releases/latest/download/retrobrew3ds.cia",
         "3dsx": "https://github.com/yousefnajjar101/retrobrew3ds/releases/latest/download/retrobrew3ds.3dsx",
         "notes": "One-line summary of what's new" }
```

`app.version` is bumped by hand in `build_catalog.py` (or a small `tools/app_version.json`) when a release is published.

## On-device data (all under `sdmc:/3ds/RetroBrew/`)

- **`installed.json`** maps id to `{url, path, date}`, written after each successful download and removed on delete. It stores the full path, so changing the downloads folder later doesn't lose track of earlier games.
  - **Migration:** on first run of v2.0, any catalog game whose file already exists in the roms folder is recorded with its current catalog URL. It therefore shows as installed, not as "update available".
- **`favorites.json`** is an array of ids.
- **`settings.json`** holds the settings above.
- **`thumbs/`** holds the new thumbnail cache. The existing `art/` cache stays as is.

## Screens

**Home (new default):**

```
TOP SCREEN                              BOTTOM SCREEN
+-------------------------------+       +---------------------------+
| RetroBrew            ⇩ 2  ⚙   |       | [Search] [Browse] [⇩] [⚙] |
| +---------+  FEATURED         |       | Featured         see all >|
| |  art    |  Scorched SMS     |       | [art][art][art][art] ->   |
| |         |  Master System    |       | New              see all >|
| +---------+  MIT · haroldo-ok |       | [art][art][art][art] ->   |
|  ● ○ ○ ○ ○   (auto-rotates)   |       | Your favorites   ...      |
+-------------------------------+       +---------------------------+
```

- The rows scroll vertically. Each row scrolls sideways by drag or with the D-pad.
- The top screen shows the Featured card, or the details of the focused tile.
- **Rows, in order:** Featured, New (newest `y`), Recently added (newest `a`), Your favorites (hidden if empty), Installed (hidden if empty, with an "Update all (n)" chip when updates exist), then one row per console.

**Browse:**
- The grid or list of all games, or of one console/row ("see all").
- A sort button cycles name → developer → date, and tapping it again flips the direction.
- A view toggle switches between grid and list.

**Game details:**
- **Top screen:** large art, title, developer, licence, system, date, description, and badges.
- **Bottom screen:** buttons for Download / Update / Delete, a Favorite star, and a "Where it plays" hint.

**Downloads:**
- The queue, with per-item progress, Cancel, and Retry on failure.
- Also lists recently finished items.

**Settings:**
- As listed in the goals, plus "Check for app update now" and the app version.

## Approaches considered

- **A. Two smaller releases (v1.3 browsing, v1.4 queue/settings/self-update).** Faster to the user's 3DS and lower risk per release. *Not chosen.*
- **B. One redesign, v2.0. (Chosen by the user.)** Rebuild the screens around the new front page and ship everything at once. It looks polished on day one, but more can break at once.
- **C. UniStore-compatible multi-source store.** Rejected because user-added sources break the no-commercial-ROMs rule.

Within B, the builder should still land the work in internal milestones (art atlas → background queue → screens → settings/self-update). Each milestone is tested in Azahar, but only v2.0 is released.

## Decided

- Everything in Goals and Non-goals above, including skipping user-added sources and doing home-menu icons later.
- The single v2.0 release.

## Builder's calls (proposed by Claude; the user can override)

- Updates are detected by URL change, since the catalog has no version field and most release URLs contain the version.
- Featured = curated entries.
- Thumbnails are made on the device.
- The atlas is 64 slots.
- The downloads queue runs one download at a time, to keep memory and TLS cost low.
- The self-update CIA is installed through AM and the user restarts the app manually.
- The title ID is unchanged.
- The app tells its build type apart with `envIsHomebrew()` (.3dsx) and compares versions as major.minor.patch.
- Auto-check for app updates defaults to on. It only reads the catalog the app already downloads, so it adds no extra requests.
- Installing the CIA over the running title is allowed by AM (FBI updates itself the same way). The new version takes effect on the next launch.

## Left to the builder

- Exact module split:
  - The expected direction is `queue.c` (download worker), `thumbs.c` (atlas), `store.c` (installed, favorites and settings JSON), `update.c` (self-update), and screens split out of `main.c`.
- Exact layout pixels, animation and colours, within the existing theme in `ui.h`.
- How the art worker and the thumb worker share network sessions and threads. Keep the UI thread free of network and decode work.
- Error and edge-case messages:
  - SD card full.
  - No Wi-Fi.
  - The catalog failing to parse.
  - Self-update failing midway: never leave a half-written `.3dsx` in place.

## Testing

- Azahar run-through of every screen with touch and buttons.
- Queue three downloads and browse while they run.
- Cancel a download midway.
- Favorite a game, then restart the app.
- Fake an update by editing `installed.json` to an old URL, and check that it is detected.
- Self-update path checked against a test catalog on a local override URL. The real install of the CIA is only checked on hardware by the user.
- `ctrtool` exheader check of the release CIA (MemoryType etc.), as after the v1.0.1 crash.
- `build_catalog.py` re-run, and the catalog validated, so that old app versions still load it.
