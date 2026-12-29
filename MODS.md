# Making a mod

A mod is a zip file with the ending `.p2mod`. It holds `mod.json`, an optional `preview.png`, and a folder `files` with what it changes. Mods can also contain bounded flight and cockpit expressions. Native programs and system scripts are prohibited.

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
| `features` | Features include `navmap-3d`, `flight-script`, `cockpit`, `strafe`, `hud`, `weapon-effects` and `visible-weapons`. |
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

## Mod scripting API 1

Patch 1.1 uses file version `0.5.1.66`. Keep `format` at 1. Set `needs_patch` to `0.5.1.66` for the two features below. Include the scripts in the ZIP next to `mod.json`. The loader reads them directly. You can change their behaviour and artwork without recompiling the patch. Restart the game to reload a pack.

### Flight control

Use `"features": ["flight-script"]` with `flight.p2s`. A minimal program for instant horizontal movement at one quarter of normal top speed follows.

```text
flight 1
out_x = x * top * 0.25
out_y = 0
redirect = 0
```

[Strafing](examples/Strafing/flight.p2s) implements diagonal normalization, acceleration, directional afterburner and release. It sets `"boost": 1` in the manifest settings. The legacy `strafe` feature still accepts older packs. Only one program controls the player's lateral motion. Use group `flight-control` for alternatives. With multiple active programs the last one in load order wins.

The event runs once per player movement step during directional input or while residual scripted drift remains. It stops during automatic flight. Inputs are read-only.

| Input | Meaning |
| --- | --- |
| x, y | Sum of active directional bindings. Right and up are positive. Opposites cancel. |
| last_x, last_y | Previously applied lateral velocity in ship axes, excluding collision drift. |
| hz | Flight updates per second. |
| ship, top, limit | Numeric ship type, top speed and maximum lateral speed in game units per update. |
| demand, throttle | Engine speed request and ordinary throttle fraction. |
| burning | 1 when the game supplies extra thrust, throttle is valid and a direction is held. |
| strength, ramp, boost | Settings `strength` (0.05–1, default 0.5), `build_up` (0–5 seconds, default 0.4) and `boost` (0 or 1, default 0). |

Assign all three outputs. `out_x` and `out_y` are velocities, with the same axes and units as the inputs. A positive `redirect` asks to restore ordinary forward throttle while the actual burner is firing and a direction is held. The host enforces the ship's drift limit and engine holds. DARK.EXE remains in charge of fuel, damage and upgrades. Arithmetic failure clears scripted velocity and disables the program for the session.

Bindings use `key_up`, `key_right`, `key_down` and `key_left`. Defaults are PageUp, End, PageDown and Home. Letters, digits, Insert and Delete also work. Controller bindings follow the launcher.

### Cockpits

Use `"features": ["cockpit"]` and group `cockpit`. Include `files/cockpit/default.png` for all ships or a decimal type such as `files/cockpit/25.png` for a specific ship. The ship-specific frame wins. Without a match or default there is no frame. Use a transparent PNG of up to 2048 × 2048, at most 32 MiB. The frame fills the viewport, so leave a clear centre and room for the original instruments. Test the aspect ratios you intend to support. The cockpit works in the forward widescreen view with New 3D graphics. The sharp HUD pack is optional.

A static frame needs no code. For two live gauges include [cockpit.p2s](examples/Patrol%20Cockpit/cockpit.p2s). Both outputs are fractions with 20 visible segments. Below 20% they turn red. At 1920 × 1080 leave slots at x 23–36 and 1884–1897 and y 414–659. These positions scale with the window.

```text
cockpit 1
left = shield
right = fuel
```

The event receives `ship`, `fuel` (afterburner reserve), `heat`, `jump` (cooldown progress), `shield` and `armour` (weakest facing) and `locked` (guns on target). It cannot steer the ship. A bad calculation suppresses both gauges for that frame.

### Expression language

Use ASCII, with the version header first and one assignment per line. Comments start with #. Names use lowercase letters, digits and underscores, up to 32 characters, starting with a letter or underscore. Assign each name once, before use. Decimals need digits on both sides of the point. Operators in precedence order are parentheses, unary minus, multiplication and division, addition and subtraction, then a single `>` comparison (1 or 0). Functions are `min(a,b)`, `max(a,b)`, `abs(a)`, `sqrt(a)` and `choose(condition,yes,no)`. Both branches are evaluated. Protect denominators even in the unselected branch.

A script has at most 8192 bytes, 64 names and 384 operations including inputs, with nesting at most 16. The host rejects unknown versions, duplicate assignments, invalid expressions and missing outputs. The launcher checks the file names, size, encoding and header. The game checks every expression before accepting the pack. Check `p2_dark_en.log` if a pack is skipped. Numbers must stay finite and within ±100 million. Literals are limited to one million.

Programs have no loops, dynamic evaluation, system calls, files, network or direct memory access. The only persistent inputs are the previous flight velocities. New host events or capabilities still require a patch update.
