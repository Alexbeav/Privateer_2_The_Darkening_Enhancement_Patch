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
| `type` | What kind of mod it is, in your own words: `UI`, `Ships`, `Graphics`, `Gameplay`. The launcher shows it. |
| `tags` | Any number of words such as `Vanilla+`. A single word may also go under `tag`. |
| `group` | Only one mod of a group can be on. The launcher turns the others off and says so. |
| `conflicts` | Ids of mods this one cannot be on with. It is enough if one of the two names the other. |
| `features` | Parts of the patch which the mod turns on: `navmap-3d`, `strafe`, `hud`. |
| `settings` | Values for those features. |

If two such mods are on all the same, the lower one in the list is used. Mods which only change the same game file can be on together, and there the lower one wins too.

## The flight display

The feature `hud` draws the flight display with sharp lines and text. It needs the new 3D graphics. `style` is `classic` or `minimal`. The colours are `colour_` and one of `panel`, `edge`, `gold`, `gold_edge`, `header`, `text`, `line`, `shield`, `armour`, `good`, `warn`, `bad`, written as `#RRGGBB`. Use the group `flight-display` for a mod like this. Such a display also has one panel for guns and missiles and a navigation panel; the player switches these in the launcher.
