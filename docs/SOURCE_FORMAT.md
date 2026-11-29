# RetroBrew source format

A *source* is a JSON file listing games. RetroBrew's own catalog is one; you can host another and add it in the app (Sources screen, by address or QR code).

## Layout

```json
{
  "v": 1,
  "name": "My Homebrew Shelf",
  "games": [
    {
      "id": "gb-example-game",
      "t": "Example Game",
      "d": "Example Dev",
      "s": "gb",
      "k": "game",
      "l": "MIT",
      "y": "2024-03-01",
      "x": "A short description.",
      "u": "https://example.com/files/example.gb",
      "f": "example-game.gb",
      "i": "https://example.com/files/example.png"
    }
  ]
}
```

| Key | Meaning | Required |
|---|---|---|
| `id` | Unique id, `[A-Za-z0-9._-]`, 1-64 chars (if an id repeats, only the first entry is used) | yes |
| `t` | Title | yes |
| `s` | System: `gb gbc gba nes snes md sms gg pce ngp ws a26 lynx` | yes |
| `u` | Direct download URL (`http://` or `https://`, any case) | yes |
| `f` | File name to save as | yes |
| `l` | Licence (or permission) the game is shared under | yes |
| `d` | Developer | no |
| `k` | Kind, e.g. `game`, `demo` | no |
| `y` | Release date, `YYYY-MM-DD` (anything else is ignored) | no |
| `x` | Description | no |
| `i` | Screenshot URL (`http://` or `https://`, any case) | no |
| `g` | Genres, up to 4, from: action adventure arcade platformer puzzle rpg shooter racing sports strategy music | no |

The official catalog also uses `ft` (featured), `a` (date first seen), `r` (rating) and `rc` (rating count), and a top-level `app` key. These are ignored in other sources.

## Limits for non-official sources

- At most 8 MB and 5,000 games.
- `s` must be one of the systems above.
- File names may only use `A-Za-z0-9._-`, must not start with a dot or contain `..`, and need an extension that fits the system:

| System | Extensions |
|---|---|
| gb | `.gb .gbc` |
| gbc | `.gbc .gb` |
| gba | `.gba` |
| nes | `.nes` |
| snes | `.sfc .smc` |
| md | `.md .bin .gen` |
| sms | `.sms` |
| gg | `.gg` |
| pce | `.pce` |
| ngp | `.ngp .ngc` |
| ws | `.ws .wsc` |
| a26 | `.a26 .bin` |
| lynx | `.lnx` |

- Strings are capped (in bytes): title 60, developer 48, licence 24, description 280, URL 500, file name 64.

Check your file before sharing it:

```
python tools/validate_source.py my-catalog.json
python tools/validate_source.py my-catalog.json --check-urls   # also tests links and ROM headers
```

## Custom sources are not checked by RetroBrew

When someone adds a custom source, the app warns them: "RetroBrew doesn't check this source. Only add sources you trust, and only download games you're allowed to." Games from custom sources are marked as unverified.

## Suggest a source for the approved list

Open a "Suggest a source" issue on GitHub. Approved sources appear in the app by default. A source is only considered if:

- every game is free to share, with its licence linked;
- every download link is controlled by the game's author;
- it has no commercial games, ROM hacks of commercial games, or links to ROM sites.
