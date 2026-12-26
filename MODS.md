# Making a mod

A mod is a zip file with the ending `.p2mod`. It holds `mod.json`, an optional `preview.png`, and a folder `files` with what it changes. Mods hold data only, no programs.

## mod.json

```json
{
  "format": 1,
  "game": "privateer2",
  "id": "my-display",
  "name": "My flight display",
  "version": "1.0",
  "author": "You",
  "description": "What it does, in a sentence or two.",
  "needs_patch": "0.5.1",
  "type": "UI",
  "tags": ["Vanilla+"],
  "group": "flight-display",
  "conflicts": ["another-mod-id"],
  "features": ["hud"],
  "settings": { "style": "classic", "colour_text": "#FFFFFF" }
}
```

| Field | Meaning |
| --- | --- |
| `format`, `name` | Required. The format is 1. |
| `needs_patch` | The oldest patch version the mod works with, up to four numbers. Test builds of this fork count in the fourth: `0.5.1.51`. An older patch and its launcher refuse the mod. |
| `type` | What kind of mod it is, in your own words: `UI`, `Ships`, `Graphics`, `Gameplay`. The launcher shows it. |
| `tags` | Any number of words such as `Vanilla+`. A single word may also go under `tag`. |
| `group` | Only one mod of a group can be on. The launcher turns the others off and says so. |
| `conflicts` | Ids of mods this one cannot be on with. It is enough if one of the two names the other. |
| `features` | Parts of the patch which the mod turns on: `navmap-3d`, `strafe`, `hud`. |
| `settings` | Values for those features. |

If two such mods are on all the same, the lower one in the list is used, unless something is wrong with it. Mods which only change the same game file can be on together, and there the lower one wins too, whether it holds a whole archive or single files of it.

Mods that `mods.ini` does not list are on. If `mods.ini` is there but cannot be read, all mods are off.

## What a mod can change

| In the zip | Changes |
| --- | --- |
| `files/SPACEGEO/name.iff` | One model of the space view. `files/SPACEGEO.IFF` replaces all of them. |
| `files/SPACETEX/name.iff` | One texture, with a name of at most 11 letters. `files/SPACETEX.IFF` replaces all of them. |
| `files/HD/texture.color.png` | A full-colour surface for a texture. Also `.normal.png`, `.surface.png` and `.glow.png`. |
| `files/PLANETS/name.color.png` | The same four for a planet. |

The original game believes every number in its files, so a wrong one can crash it or worse. The patch therefore checks models and textures in full before the game sees them, and takes no other kind of game file. A mod with one bad file is left out as a whole, and the log says why.

For your own experiments, `ALLOW_UNCHECKED_FILES=1` under `[MODS]` in `p2_dark_en.ini` also lets through other `.IFF`, `.BIG`, `.SHP` and `.ADP` files that the game has. Use it only with files you made yourself.

## Limits

| | At most |
| --- | --- |
| A mod | 256 MB, also when unpacked, and 4096 files |
| `mod.json` | 64 KB |
| A picture | 2048 x 2048 PNG, 32 MB |
| `preview.png` | 2048 x 2048 PNG, 4 MB |
| Game files of all mods together | 64 MB |
| Pictures of all mods together | 1 GB on the disk |
| Mods | 256 |

## The flight display

The feature `hud` draws the flight display with sharp lines and text. It needs the new 3D graphics. `style` is `classic` or `minimal`. The colours are `colour_` and one of `panel`, `edge`, `gold`, `gold_edge`, `header`, `text`, `line`, `shield`, `armour`, `good`, `warn`, `bad`, written as `#RRGGBB`. Use the group `flight-display` for a mod like this. Such a display also has one panel for guns and missiles and a navigation panel; the player switches these in the launcher.
