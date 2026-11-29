# RetroBrew 3DS

A homebrew "app store" for the 3DS / New 3DS. You can browse **free, legal homebrew games** for retro consoles, download one with a single button press, and play it in mGBA or RetroArch.

- **1,157 games**: Game Boy (636), Game Boy Color (249) and Game Boy Advance (237) from [Homebrew Hub](https://hh.gbdev.io), plus hand-checked open-source homebrew for NES (16), WonderSwan Color (10), Atari 2600 (4), Master System (2), Game Gear (1), SNES (1) and Sega Genesis (1)
- **Ready for more consoles:** PC Engine, Neo Geo Pocket and Atari Lynx. A console appears in the menu once games are added for it (see "Adding NES / SNES games").
- The game list updates itself every week through GitHub Actions
- Works offline because a copy of the list is built into the app
- Games are saved to `sd:/roms/<console>/` by default (you can change the folder in Settings), e.g. `sd:/roms/gba/`

### What's new in 2.1

- **Ratings** from itch.io on the game page (stars and the number of ratings), and **Top rated** and **Popular** rows on Home
- **Genres**: one Home row per genre, genre tags on the game page, sort by rating and a SELECT genre filter in Browse

### What's new in 2.0

- **Home page** with rows for Featured, New, Recently added, your favorites, what you have installed, and one row per console
- **Browse** every game in a grid or a list, sorted by name, developer or date, with search
- **Favorites**: star the games you like and find them again on Home
- **Background download queue** with a Downloads screen, so you can keep browsing while games download, plus **Update all**
- **Game updates are detected**: if a newer version of an installed game is listed, it is marked and you can update it
- **Screenshots** for almost every game (loaded from the game's own database or the author's repo and cached in `sd:/3ds/RetroBrew/art/`)
- **Settings**: default view, default sort, downloads folder, art on/off, clear art cache, automatic app update checks
- **Self-update**: RetroBrew can update itself, for both the `.cia` and the `.3dsx` version
- **Sources**: the official catalog plus an approved list of extra sources, and your own custom sources (see "Sources" below)

## Install on your 3DS (easiest)

<img src="assets/qr-cia.png" alt="QR code: download RetroBrew 3DS .cia" width="220" align="right">

1. Open **FBI** on your 3DS
2. Go to **Remote Install → Scan QR Code**
3. Point the camera at this QR code and confirm. RetroBrew 3DS appears on your home menu

Prefer the Homebrew Launcher? Download `retrobrew3ds.3dsx` from the [latest release](https://github.com/yousefnajjar101/retrobrew3ds/releases/latest) and copy it to `sd:/3ds/`.

To play what you download, install **mGBA** (GB/GBC/GBA) and **RetroArch** (NES/SNES/Genesis), for example from Universal-Updater.

## Screenshots

<img src="docs/screenshot-home.jpg" alt="Home page" width="300"> <img src="docs/screenshot-browse.jpg" alt="Browse and game details" width="300">

## Controls

The top screen shows information; the bottom screen is a touchscreen with everything you can tap. Every button on screen also has a matching key. START exits.

**Home**

| Touch | Buttons | What it does |
|---|---|---|
| Drag the rows | D-Pad | Scroll and move between games |
| Tap a game | A | Open the game's details |
| Search / Browse / Queue / Settings | | Open that screen |
| **See all** | R | Browse the selected row |
| **Update all** | L | Update every installed game that has a newer version |
| | B | Clear the selection |
| | X | Refresh the game list |

**Browse**

| Touch | Buttons | What it does |
|---|---|---|
| Tap a game / drag to scroll | A / D-Pad | Open details / move (L/R = page in list view) |
| View button | Y | Switch between grid and list |
| Sort button | R | Cycle sort: name, developer, date, rating (tap the arrow or press L to flip direction) |
| | SELECT | Filter by genre: All, then each genre in turn |
| **Search** | X | Search by game or developer |
| **< Back** | B | Back to Home |

**Details**

| Touch | Buttons | What it does |
|---|---|---|
| **Download** / **Update** | A | Download or update the game (press again while queued to cancel) |
| **Delete** | X | Delete the downloaded game (asks first) |
| **Favorite** | Y | Add or remove it from your favorites |
| **< Back** | B | Back to where you came from |

**Downloads**

| Touch | Buttons | What it does |
|---|---|---|
| Tap a row, then **Cancel** or **Retry** | D-Pad Up/Down, A | Cancel a running download or retry a failed one |
| **Update all** | X | Update every game that has a newer version |
| **Clear finished** | Y | Remove finished entries from the list |
| **< Back** | B | Back |

**Sources**

| Touch | Buttons | What it does |
|---|---|---|
| Tap the switch | D-Pad Up/Down, A | Turn an approved source on or off, or remove a custom one |
| **Add by address** | Y | Add a custom source by typing its web address |
| **Scan QR** | X | Add a custom source by scanning a QR code |
| **< Back** | B | Back |

**Settings**

| Touch | Buttons | What it does |
|---|---|---|
| Tap a row | D-Pad Up/Down, A | Change a setting (Left/Right also toggles switches and cycles choices) |
| **< Back** | B | Back |

## Build it (no PC toolchain needed)

1. Create a new GitHub repo called `retrobrew3ds` and upload this whole folder to it.
2. Go to **Actions → Build RetroBrew 3DS** and wait about 2 minutes.
3. Open the finished run and download the **retrobrew3ds** artifact. It contains:
   - `retrobrew3ds.3dsx`: copy it to `sd:/3ds/` and open it from the Homebrew Launcher
   - `retrobrew3ds.cia`: install it with FBI to get a home-menu icon
4. When the build runs, the app is pointed at *your* repo's `catalog/catalog.json`, so the weekly catalog job keeps every copy up to date.

To build on your own PC instead: install [devkitPro](https://devkitpro.org/wiki/Getting_Started), run `dkp-pacman -S 3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib`, then run `make`.

## Sources

The **official catalog** (the games listed above) is checked by hand. On top of it, RetroBrew has an **approved sources** list (`sources/sources.json`) that only contains sources the maintainer has reviewed. You can turn each one on or off under Settings > Sources.

- **Suggest a source:** open an issue with the [Suggest a source](https://github.com/yousefnajjar101/retrobrew3ds/issues/new?template=suggest-source.yml) form. It only joins the approved list after it has been reviewed.
- **Custom sources** (added by web address or by scanning a QR code) are your own choice and your own responsibility. They are shown as **Unverified source**, and RetroBrew does not check what is in them. Only add sources you trust.
- Want to make your own source? The file format is described in [docs/SOURCE_FORMAT.md](docs/SOURCE_FORMAT.md).

## Testing status

Everything has been verified in the Azahar emulator. Still to be checked on real hardware: the CIA self-update, the .3dsx self-update, QR decoding with the real camera, and general performance on an Old 3DS.

## Playing the games

| Console | Install on 3DS |
|---|---|
| GB / GBC / GBA | **mGBA** (via Universal-Updater), or open_agb_firm for full-speed GBA |
| NES, SNES, Genesis, etc. | **RetroArch 3DS** with the core listed in the app |

In the emulator, browse to `sd:/roms/` to find what you downloaded.

## Adding NES / SNES games

Homebrew Hub only covers the Game Boy family. To add other consoles, put entries in `tools/extra_sources.json`. **Only add games whose author's license or written permission allows redistribution**, and link to a download the author controls (for example their GitHub release). An entry with an empty `license_or_permission` is skipped automatically.

After that, run **Actions → Refresh game catalog** (or `python3 tools/build_catalog.py`).

## What's in the project

```
source/main.c       init, main loop, screen dispatch
source/app.c        shared state, catalog refresh, status line, dialogs, shared widgets
source/scr_home.c   Home screen (feed rows)        source/scr_browse.c    grid / list browser
source/scr_details.c  one game                     source/scr_downloads.c download queue
source/scr_sources.c  sources (approved + custom)  source/scr_settings.c  settings + About
source/tiles.c      game tiles + badges            source/thumbs.c        thumbnail loader + cache
source/art.c        background screenshot loader + SD cache
source/imgutil.c    image decode / scaling helpers (stb_image)
source/queue.c      background download queue
source/net.c        HTTPS downloads (libcurl + mbedtls, cancellable, progress bar)
source/update.c     self-update (.cia / .3dsx)    source/qr.c            QR scanning (camera + quirc)
source/ui.c         drawing helpers on citro2d (shapes, text, buttons)
pure C, host-tested (tests/):
source/catalog.c    game list loader + supported consoles table
source/store.c      installed / favorites / settings / custom sources on the SD card
source/sources.c    approved + custom source lists
source/feed.c       Home feed rows                source/appver.c        version compare
tools/build_catalog.py   builds catalog/catalog.json from Homebrew Hub
tools/validate_source.py checks a source catalog (see docs/SOURCE_FORMAT.md)
assets/             icon, banner, CIA settings
```

Optional: put a different catalog URL on the first line of `sd:/3ds/RetroBrew/catalog_url.txt` to override the built-in one.

Credits: game data comes from the Homebrew Hub databases (gbdev/database, gbadev-org/games); ratings and genres come from itch.io; every game belongs to its developer. Built on libctru, citro2d and citro3d (zlib License). Downloads use curl (curl License), mbedTLS (Apache-2.0) and zlib (zlib License). JSON parsing uses cJSON (MIT), QR codes are read with quirc (ISC), images are decoded with stb_image / stb_image_write (public domain), and the CA certificates come from certifi (MPL-2.0). Screenshots belong to each game's developer.

## License

RetroBrew 3DS's own code is under the [MIT License](LICENSE): fork it, change it, make your own version. Bundled parts keep their own licenses: cJSON (MIT, `source/cJSON.LICENSE`), quirc (ISC, `source/quirc/LICENSE`), stb_image (public domain) and the CA certificates from certifi (MPL-2.0). The app is linked with libctru, citro2d, citro3d and zlib (zlib License), curl (curl License) and mbedTLS (Apache-2.0). The games in the catalog are **not** covered by this license; each one belongs to its developer and is listed with its own license in the app.
