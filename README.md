<p align="center">
  <img src="docs/images/privateer-2.png" alt="Privateer 2: The Darkening — Enhancement Patch 1.1" width="100%">
</p>

<p align="center">
  <strong><a href="https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/releases/download/p2_dark_en_v0.5.1.69/Privateer2-Setup-0.5.1.69.exe">Download for Windows</a></strong> &nbsp; · &nbsp;
  <a href="https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/releases/tag/p2_dark_en_v0.5.1.69">1.1.3 release notes</a> &nbsp; · &nbsp;
  <a href="https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/installer/README.md">Install or roll back</a> &nbsp; · &nbsp;
  <a href="https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/MODS.md">Make a mod</a>
</p>

Fly the Tri-System in widescreen at 60 fps without speeding up the original game. This unofficial fork of [Matt Wells’ Enhancement Patch](https://github.com/mattwells77/Privateer_2_The_Darkening_Enhancement_Patch) adds a new 3D renderer, a launcher, automatic save backups and mod support to *Privateer 2: The Darkening*.

**Requires the English Windows game and movies from the Steam or GOG 30th Anniversary Edition.** Version 1.1.3 is build 69. If your launcher shows `v1.1.3`, you already have it.

**New in 1.1.3.** Switch on **No wait between side missions** in **Gameplay** to get the next side mission at your first landing after you finish the last one.

**Fixed in 1.1.2.** The Remastered HUD shows pilot images in the comms panel. The crosshair and radar grid of the original HUD blend with the view behind them again.

**Fixed in 1.1.1.** The game no longer crashes when you land with the afterburner lit and **Engine glow and trails** on.

**New in 1.1.** The gun range ring and danger bars now work in forward flight. Turn either off in **Gameplay → Combat**. The [mod scripting API](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/MODS.md#mod-scripting-api-1) supports lateral flight and two live gauges for custom cockpit frames.

[Strafing 1.2](https://www.nexusmods.com/privateer2thedarkening/mods/6) adds directional boost. Hold a strafe direction and press **Tab** to dodge. Release the direction to return to forward boost. Update the pack separately after installing the patch.

## In the cockpit

- **Widescreen flight.** Move the instruments to the screen edges. Choose 60 fps or match your display, up to 180 fps. Rooms and menus retain their original 4:3 layout.
- **A new view of space.** Spot ships and stations up to five times farther away. Watch engines leave trails, sunlight flare across the cockpit and explosions light up nearby ships.
- **Combat cues.** A green ring means all your guns can reach the target. Yellow means only some can. More lit bars mean a ship could destroy yours faster.
- **Shorter trips.** The autopilot can take system jumps when they save time and you can afford the 200-credit fare. Ask to land from three times farther out and watch your ship turn in for the approach.

Prefer the original flight rules? Choose **Gameplay → Classic**. Your video settings stay as you set them.

## The launcher

| [![Play page showing the active resolution and renderer](docs/images/play.png)](docs/images/play.png) | [![Mod browser showing ship previews and individual parts](docs/images/mods.png)](docs/images/mods.png) |
|:---:|:---:|
| **Play** · Check your display and active mods | **Mods** · Preview a pack and choose its parts |

Map a stick, gamepad, mouse or keyboard before takeoff. Browse all ten save slots by ship, location and credits. The patch also keeps a history of automatic backups. Mark favourites to keep them or restore a copy to a slot while the game is closed.

Browse [optional packs on Nexus Mods](https://www.nexusmods.com/games/privateer2thedarkening). The **Mods** page accepts individual `.p2mod` files. Change their load order, inspect conflicts and choose individual parts when a pack supports it. An alternative paint job can replace one ship while the rest of the collection stays active.

## Flight gallery

**The flight screenshots and the Mods page show optional packs.** The ship models, planet artwork, remastered HUD and 3D map shown here are separate from the patch download. Select a picture to see it full size.

| [![A Freij flying alongside a larger ship above Hades](docs/images/freij-escort.jpg)](docs/images/freij-escort.jpg) | [![Hades seen from the cockpit with the remastered flight display](docs/images/hades.jpg)](docs/images/hades.jpg) |
|:---:|:---:|
| **Flying in formation over Hades** | **Hades from the cockpit** |
| [![Blue and green shots converging on a target in a dogfight](docs/images/combat.jpg)](docs/images/combat.jpg) | [![3D navigation chart with a route from Hades to Anhur](docs/images/navigation.jpg)](docs/images/navigation.jpg) |
| **A dogfight at Nav Point 24** | **Plotting a course to Anhur** |

## First flight

1. Close the game and launcher. Back up your saves, controller profiles and settings. Run the [installer](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/releases/download/p2_dark_en_v0.5.1.69/Privateer2-Setup-0.5.1.69.exe) from outside the game folder.
2. Select your Steam or GOG installation, or browse to the Windows `DARK.EXE`. Setup checks the game files, movies, media libraries and local slots.
3. Pick **Separate copy** to keep the original untouched. Choose a new or empty local folder and check the space estimate. **Store integration** updates a registered installation in place. Store updates or verification may replace the patch.
4. Open `P2Launcher.exe` in the destination and check **Saves**. If the original used roaming profiles, check `%APPDATA%\p2_dark_en` before playing. Choose **Video → Enable enhanced graphics** to turn on widescreen, the new renderer and a 60 fps target.

| In flight | Press |
|---|---|
| Configure controls | <kbd>Alt</kbd> + <kbd>J</kbd> |
| Open flight options | <kbd>Alt</kbd> + <kbd>O</kbd> |
| Toggle fullscreen | <kbd>Alt</kbd> + <kbd>Enter</kbd> |
| Cycle radar range | <kbd>E</kbd> · A full orange bar shows maximum range |
| Switch radar type | <kbd>Alt</kbd> + <kbd>R</kbd> |

Keep the installer and the `before-0.5.1.69` folder for [rollback](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/installer/README.md#go-back). **Help → Start in recovery mode** runs the game once without mods and enhancements. Read any problem report before sharing it.

## Source and credits

To build 1.1.3, check out the [v1.1.3 source tag](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/tree/v1.1.3). The code on `main` predates the release. See the [build instructions](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/README.md#compiling), [installer source](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/tree/v1.1.3/installer) and [mod format](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/MODS.md).

This project builds on [Matt Wells’ Windows patch](https://github.com/mattwells77/Privateer_2_The_Darkening_Enhancement_Patch). Thanks to [MildewMan1](https://github.com/MildewMan1/DeadlockFixes) for the sound workaround, [radgametools](https://github.com/vogonsorg/radgametools) for the historical audio references, and [VideoLAN](https://www.videolan.org/vlc/libvlc.html) for libVLC. The [earlier README](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/34dceac5b007e8b2cc65b90ea6ad26fb6f6492a0/README.md) preserves the original notes for older editions and controller mappings.

[Patch licence](LICENSE) · [miniz licence](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/p2_dark_en/miniz/LICENSE) · [Video library notice](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch/blob/v1.1.3/NOTICE-libvlcpp.txt)
