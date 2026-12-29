# Making a mod

A mod is a zip file with the ending `.p2mod`. It holds `mod.json`, an optional `preview.png`, and a folder `files` with what it changes. Mods hold data only, no programs.

## Pictures and the mod page

The launcher shows the selected pack on the right. Put a cover named `preview.png` next to `mod.json` and extra images in `previews/01.png`, `previews/02.png` and so on. The cover is optional. Files named `preview-01.png` at the root also work. Use short ASCII names starting with a letter or digit. The launcher takes the cover first, then the remaining paths in alphabetical order, up to 12 in total. Pad numbers with zeroes to keep the order. Square pictures fill the frame. Other shapes fit without cropping. The launcher skips pictures it cannot display.

The optional `url` in `mod.json` should point to the mod's HTTPS page. The launcher also reads `link` and `homepage`. The player can see the host name before opening the link. Pictures are read from the pack, with no network requests.

The details show conflicts between selected parts, which pack takes priority for shared files and which alternatives switch each other off. Different assets can also affect the same scene. For example, enhanced maps can change how Hermes looks even when a separate pack supplies its base model.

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
| `features` | Built-in features, including `navmap-3d`, `strafe`, `hud`, `weapon-effects` and `visible-weapons`. |
| `default` | Use "off" to leave a newly discovered mod off. An explicit choice takes priority. |
| `defer_part` and `defer_to` | A pack can yield one component to an active, valid standalone mod by ID. The patch and launcher omit the part temporarily in either load order. Standalone providers cannot themselves defer a component. |
| `settings` | Values for those features. |

If two such mods are on all the same, the lower one in the list is used, unless something is wrong with it. Mods which only change the same game file can be on together, and there the lower one wins too, whether it holds a whole archive or single files of it.

Mods that `mods.ini` does not list are on unless the manifest specifies "default": "off" (build 64 or later). If `mods.ini` is there but cannot be read, all mods are off.

## Choose individual ships or other parts

On the launcher's **Mods** page, open **Choose parts** on a pack that offers it. Search by name or ID, switch individual items, then press **Apply**. **All on** and **All off** affect the entire pack, including parts hidden by the search. **Cancel** discards your edits. The pack's main switch turns it off and back on without losing your choices. Restart the game to see the result.

To offer these controls, set `needs_patch` to `0.5.1.61` or later and place a UTF-8 file named `components.tsv` beside `mod.json`. Use no heading or byte order mark. Each line contains the component ID, the label players see and one existing file path in the zip, separated by tabs.

```text
alpha	Alpha fighter	files/SPACEGEO/alpha_d1.iff
alpha	Alpha fighter	files/SPACEGEO/alpha_d2.iff
alpha	Alpha fighter	files/HD/metal.color.png
beta	Beta freighter	files/SPACEGEO/beta_d1.iff
beta	Beta freighter	files/HD/metal.color.png
```

- List every model detail level and every optional surface that belongs to the item. Repeat the same ID and label for each of its files. Use lower-case English letters, digits, underscores and hyphens for the ID, up to 64 characters. Use a single-line label of up to 100 UTF-8 bytes without leading or trailing spaces.
- For a shared file, add one row for each component that needs it. Here the metal surface stays active while either ship is selected. If an original ship also uses that texture, it can still show the shared surface. To isolate its appearance, give the new model a distinct texture name.
- Files without a row and built-in features remain active while the pack is on. Switch the whole pack off to disable those too. Earlier packs work unchanged. The loader still validates every file, including disabled ones. A repeated ID/path pair, inconsistent label or missing file invalidates the pack.
- Parts start on. The launcher records only disabled IDs in `mods.ini`, in a line with `;off`, the archive file name and a comma-separated list of IDs, separated by tabs. Keep file names and IDs stable between updates. The launcher never rewrites the archive.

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
| `components.tsv` | 1 MiB, 4,096 parts and 16,384 rows |
| A picture | 2048 x 2048 PNG, 32 MB |
| Gallery | Up to 12 pictures, each PNG up to 2048 × 2048 and 4 MB |
| Game files of all mods together | 64 MB |
| Pictures of all mods together | 1 GB on the disk |
| Mods | 256 |

## The flight display

The feature `hud` draws the flight display with sharp lines and text. It needs the new 3D graphics. `style` is `classic` or `minimal`. The colours are `colour_` and one of `panel`, `edge`, `gold`, `gold_edge`, `header`, `text`, `line`, `shield`, `armour`, `good`, `warn`, `bad`, written as `#RRGGBB`. Use the group `flight-display` for a mod like this. Such a display also has one panel for guns and missiles and a navigation panel; the player switches these in the launcher.

### Component alternatives and weapon options in build 64

For example, a ship collection can declare "defer_part": "ml06" and "defer_to": "freij-red" in mod.json.
Keep the collection and its alternative out of the same exclusive group. Turning off or removing the alternative restores the user's earlier selection, including a manual deselection. The list and the parts editor identify the temporarily disabled part.

With new 3D graphics, weapon-effects controls the enhanced bolts, impacts and missile trails.
Visible-weapons controls fitted guns and mounted missiles. Include the gun and pylon models for fitted guns.
When installed, switch the pack on and enable the desired options on Video. Without these packs the existing Video settings still apply.
Set needs_patch to 0.5.1.64 for these options and component alternatives.

### Directional afterburner

For a pack with the `strafe` feature, set `"boost": 1` inside `settings` and `needs_patch` to `0.5.1.65`. Omit the setting or use 0 for the original forward afterburner.

Hold a strafe direction and press the afterburner (Tab by default). The extra thrust follows the chosen direction while the normal throttle controls forward travel. Two directions share one burst. Release the direction to boost forward again, or release the burner to keep sliding normally. A controller button or hat uses the same bindings as keyboard flight.

The game still handles fuel, damage, afterburner upgrades and forward inertia. The sideways speed is limited by the ship's drift limit. Boost reaches full lateral thrust in a quarter of the configured `build_up` time from rest.
