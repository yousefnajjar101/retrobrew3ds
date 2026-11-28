# RetroBrew 3DS

A homebrew "app store" for the 3DS / New 3DS. You can browse **free, legal homebrew games** for retro consoles, download one with a single button press, and play it in mGBA or RetroArch.

- **1,158 games**: Game Boy (637), Game Boy Color (249) and Game Boy Advance (237) from [Homebrew Hub](https://hh.gbdev.io), plus hand-checked open-source homebrew for NES (16), WonderSwan Color (10), Atari 2600 (4), Master System (2), Game Gear (1), SNES (1) and Sega Genesis (1)
- **Ready for more consoles:** PC Engine, Neo Geo Pocket and Atari Lynx. A console appears in the menu once games are added for it (see "Adding NES / SNES games").
- The game list updates itself every week through GitHub Actions
- Works offline because a copy of the list is built into the app
- Shows a screenshot for almost every game (loaded from the game's own database or the author's repo and cached in `sd:/3ds/RetroBrew/art/`)
- Games are saved to `sd:/roms/<console>/`, e.g. `sd:/roms/gba/`

## Install on your 3DS (easiest)

<img src="assets/qr-cia.png" alt="QR code: download RetroBrew 3DS .cia" width="220" align="right">

1. Open **FBI** on your 3DS
2. Go to **Remote Install → Scan QR Code**
3. Point the camera at this QR code and confirm. RetroBrew 3DS appears on your home menu

Prefer the Homebrew Launcher? Download `retrobrew3ds.3dsx` from the [latest release](https://github.com/yousefnajjar101/retrobrew3ds/releases/latest) and copy it to `sd:/3ds/`.

To play what you download, install **mGBA** (GB/GBC/GBA) and **RetroArch** (NES/SNES/Genesis), for example from Universal-Updater.

## Screenshots

<img src="docs/screenshot-menu.jpg" alt="Console menu" width="300"> <img src="docs/screenshot-list.jpg" alt="Game list and details" width="300">

## Controls

The top screen shows information; the bottom screen is a touchscreen with everything you can tap.

| Touch | Buttons | What it does |
|---|---|---|
| Tap a console tile | D-Pad + A | Open that console's games |
| Drag the list | D-Pad (L/R = page) | Scroll |
| Tap a game | D-Pad | Show its details on the top screen |
| **Download** | A | Download the selected game |
| **Delete** | X | Delete the downloaded game (asks first) |
| **Search** | Y | Search by game or developer |
| **Update** (menu) | X (menu) | Refresh the game list |
| **< Back** | B | Back to the console menu |
| **Cancel** | B | Cancel a download |
| | START | Exit |

## Build it (no PC toolchain needed)

1. Create a new GitHub repo called `retrobrew3ds` and upload this whole folder to it.
2. Go to **Actions → Build RetroBrew 3DS** and wait about 2 minutes.
3. Open the finished run and download the **retrobrew3ds** artifact. It contains:
   - `retrobrew3ds.3dsx`: copy it to `sd:/3ds/` and open it from the Homebrew Launcher
   - `retrobrew3ds.cia`: install it with FBI to get a home-menu icon
4. When the build runs, the app is pointed at *your* repo's `catalog/catalog.json`, so the weekly catalog job keeps every copy up to date.

To build on your own PC instead: install [devkitPro](https://devkitpro.org/wiki/Getting_Started), run `dkp-pacman -S 3ds-dev 3ds-curl 3ds-mbedtls 3ds-zlib`, then run `make`.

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
source/main.c       screens, touch + button input, downloads
source/ui.c         drawing helpers on citro2d (shapes, text, buttons)
source/art.c        background screenshot loader + SD cache
source/net.c        HTTPS downloads (libcurl + mbedtls, cancellable, progress bar)
source/catalog.c    game list loader + supported consoles table
tools/build_catalog.py   builds catalog/catalog.json from Homebrew Hub
assets/             icon, banner, CIA settings
```

Optional: put a different catalog URL on the first line of `sd:/3ds/RetroBrew/catalog_url.txt` to override the built-in one.

Credits: game data comes from the Homebrew Hub databases (gbdev/database, gbadev-org/games); every game belongs to its developer. JSON parsing uses cJSON (MIT), QR codes are read with quirc (ISC), images are decoded with stb_image / stb_image_write (public domain), and the CA certificates come from certifi (MPL-2.0). Screenshots belong to each game's developer.

## License

RetroBrew 3DS's own code is under the [MIT License](LICENSE): fork it, change it, make your own version. Bundled parts keep their own licenses: cJSON (MIT, `source/cJSON.LICENSE`), quirc (ISC, `source/quirc/LICENSE`) and the CA certificates from certifi (MPL-2.0). The games in the catalog are **not** covered by this license; each one belongs to its developer and is listed with its own license in the app.
