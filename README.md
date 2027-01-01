# Privateer 2: The Darkening Enhancement Patch
Version 1.1.3 (build 69) adds **No wait between side missions** to the launcher's Gameplay page.

Version 1.1.2 (build 68) shows pilots in the comms panel of the Remastered HUD again. The crosshair and radar grid of the original HUD blend with the view again.

Version 1.1.1 (build 67) fixes a crash when landing with the afterburner lit and **Engine glow and trails** on.

Version 1.1 (build 66) restores the gun-range ring and threat bars in forward flight. Each has a switch under **Gameplay → Combat**. The optional scripted Strafing and Patrol Cockpit packs demonstrate the [mod scripting API](MODS.md#mod-scripting-api-1).

Setup offers a separate enhanced copy by default. For a registered Steam or GOG Windows installation, setup also offers to update that installation in place. Back up your saves first. Choose the Windows version when the store asks. The launcher also offers direct play. The client controls playtime and overlay availability. Store repairs or updates may replace patched files.

The Mods page shows a gallery, author, optional mod page and load order details. See [Making a mod](MODS.md) for the pack format.

This patch was created for the Windows version (Deluxe Edition) of the PC game "Privateer 2: The Darkening".
This patch seems to work well with the [DOS to Windows Deluxe Edition Patch](https://originalthp.solsector.net/privateer2win95/ ""). Although it has not been fully tested at this time.

This patch uses DirectX 11 for rendering and will likely require Windows 10 or greater to use.

HD Movie playback is achieved using [libvlc](https://www.videolan.org/vlc/libvlc.html "libVLC is the core engine and the interface to the multimedia framework on which VLC media player is based.").

## Trying this fork

Use a separate copy of the English Windows game and its movies. Start with Matt Wells' 0.5.1 files and the 32-bit libVLC pack linked below. Unpack the fork ZIP outside the game and run **Setup.ps1** as described in **INSTALL.txt**. Keep the unpacked folder and the backup for rollback. The fork contains no game assets or mods. Heaven Sent 0.1.152 uses a different game executable and patch version. Keep it in its own folder.

- Open **P2Launcher.exe** first. Play checks the local save slots and required libraries before starting. Launching DARK.EXE directly skips that check. Keep an independent backup of your saves.
- Choose **Video > Enable enhanced graphics** for widescreen, new 3D rendering and 60 fps. **Gameplay > Classic** changes the gameplay switches independently.
- On **Mods**, enable a pack and use **Choose parts** if available. Press **Apply** and restart the game. Existing packs without a parts list keep their single switch. See [MODS.md](MODS.md) for shared resources and the pack format.
- The Play page shows the current display and active mods. The **GitHub** button next to the version opens [this fork](https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch) in your default browser. The launcher makes no automatic update checks.
- Proton support is experimental. The launcher offers inline choices under Wine to avoid menus that open in separate windows.

## Current list of enhancements:
- Support for better quality movies via [libvlc](https://www.videolan.org/vlc/libvlc.html "libVLC is the core engine and the interface to the multimedia framework on which VLC media player is based.") (no alternative movie packages exist at present). 
- Windows UAC compliance when the game is installed under "Program Files (x86)".
- Windowed mode, with window resizing options and mouse locking only when required in-game.
- An in-game Controller Setup utility, press (Alt + J). For mapping game actions to Joystick\Controller axes and buttons as well as Mouse buttons and wheels.
- Optional HD wide screen space view, see [Wide screen space](#wide-screen-space).
- Optional 60 fps space flight at the normal game speed, see [Smooth space flight](#smooth-space-flight).

- Mods with new models, textures and settings (see [MODS.md](MODS.md)) and a launcher for settings, saved games and mods.
- A copy of every saved game, see [Saved games](#saved-games).
- A recovery start and a problem report, see [When something goes wrong](#when-something-goes-wrong).

## Changes to how the game plays:
These are on by default and each has its own setting in the "[SPACE]" section, 0 for off. The launcher's "Classic" button on the Gameplay page turns all of them off. It also sets side missions, banking and the speed after the afterburner as in the original game, and leaves the new graphics as they are.
- "LONG_LANDING_RANGE": landing can be requested 48 units from a planet instead of 16. "NEW_LANDING_VIEW": the ship turns to the planet when landing.
- "GATE_ROUTES": the autopilot and the map use system jumps when that is shorter, for 200 credits each. Without 200 credits they use the original course.
- "SHOTS_FROM_GUNS": shots start in front of the gun after the ship has moved, for all ships.
- "FAR_OBJECTS": things are drawn up to 5120 units away instead of 1024.
- "SOFT_DEAD_ZONE": joystick movement starts from zero at the edge of the dead zone, which is half as wide for the same setting.
- "GUN_RANGE_MARK", "THREAT_MARK", "DAMAGE_EFFECTS": extra marks and effects. "FLIGHT_LOG": notes ships near you in "p2_flight.log".

These are in the "[MAIN]" section and off by default, 1 for on:
- "SHORT_STORY_WAITS": waits between steps of the main story take one minute.
- "NO_SIDE_MISSION_WAITS": the next side mission is offered at the first landing after you finish the last, instead of an hour of play after the last offer. The first offer of a new game keeps its 40 minutes. Aunt Maria and Nelson Ramirez wait in a bar without a message. While one of them waits, the next offer keeps the original hour.


## Acknowledgements:
- Most of the sound issues were fixed by rerouting function calls within the Miles Sound System library "WAIL32.DLL" to a newer version "MSS32.DLL". Credit for the method used should go to [MildewMan1](https://github.com/MildewMan1 ""), Who used this in his [DeadlockFixes](https://github.com/MildewMan1/DeadlockFixes "") project.
- I'd also like to thank the creators of [radgametools](https://github.com/vogonsorg/radgametools ""), a compilation of Bink, Smacker, miles, etc binaries. From which, after a lot of trial and error I found a version of "MSS32.DLL" with the least amount of sound stutter. This file was originally listed in their project as "6.1d-mss32.DLL".
  
## Installation:
- Click on [Releases](https://github.com/mattwells77/Privateer_2_The_Darkening_Enhancement_Patch/releases) and download the upstream 0.5.1 patch and [libvlc_min_pack_3.0.21.zip](https://github.com/mattwells77/Wing_Commander_III_Enhancement_Patch/releases/tag/libvlc_min_pack_3.0.21) files.
- You may wish to rename or back-up the original "WAIL32.DLL", as this file will be replaced by this patch.
- Extract the contents of these files to your Privateer 2 Install directory.
- Keep the ZIP of this fork separate. Follow its INSTALL.txt to install or roll back.
- Open P2Launcher.exe and choose Play.

#### CD version notes:
- The patch is expecting a complete hard drive install. If you intend to play the game from CD's set "NO_CD=0" in the "p2_dark_en.ini".

#### GOG DOS version notes:
- You must first upgrade to the Windows version to play. If installing [DOS to Windows Deluxe Edition Patch](https://originalthp.solsector.net/privateer2win95/ ""), you won't need to install the "Privateer 2 Enhancement patch by HCl" as his and my patches do similar things. You also shouldn't use the "LAUNCHER.EXE" that comes with the patch but instead run "DARK.EXE" to play the game.

## Notes:

#### Input Setup Screen:
- Press "Alt + J" in game to evoke the "Controller Setup" utility. Here you can map game actions to your controller/joystick and mouse, as well as re-map most keyboard functions. 

#### GUI Keyboard Control:
- The original game had very patchy keyboard support in the main GUI. In this patch the game can now be fully navigated with controller/keyboard. Use the arrow keys to change the cursor position, movement speed can be increase by holding down the "CTRL" key. The "SPACE" key is used in place of the mouse left-click (select) and the "TAB" key is use in place of the mouse right-click (cycle hotspots). In some instances the "RETURN" key is used eg. when selecting a highlighted item in the Load Game list(this is the original behaviour).
The cursor movement speed key can be changed in the "Alt + J" config screen.

#### Controller / Mouse remap functions:
- Press "Alt + J" in game to evoke the "Controller Setup" utility. One recent addition is the ability to map different functions when in menus and other 2D screen (GUI) or when flying in space. In the Controller and Mouse sections you will see several tabs labelled GUI, Space, Remap 1, Remap 2 etc. GUI and Space should hopefully be pretty self-explanatory. Among the Space button actions you will find some functions labelled "Remap 1 (Hold To Enable)", "Remap 2..." etc.  Pressing and holding a button defined with one of these will allow you to reuse many controller/mouse buttons for other purposes which you can define in the Remap tabs. The purpose here is to limit the need to use the keyboard if at all and potentially play the whole game with just a controller.


#### Wide screen space:
- Space flight can be displayed in high resolution wide screen. This is off by default. To enable it set the size in the "[SPACE]" section of "p2_dark_en.ini", eg. "WIDE_WIDTH=1920" and "WIDE_HEIGHT=1080". To turn it off set "WIDE=0". Setting both sizes to 0 turns it off only while the file has no "WIDE" line. Any other size that cannot be used counts as 1920x1080.
- The largest supported size is 2048 in either direction, the result is scaled to fit your display. The height must be at least 480 and the shape 4:3 or wider.
- The gauges, radar and comms move to the corners of the screen. "HUD_LAYOUT=0" keeps them in the centre 4:3 area. Menus and planet screens are unchanged.


#### Smooth space flight:
- The game moves everything a fixed amount per frame, so raising "CYCLE_HZ_SPACE" also speeds up the game. Setting "SMOOTH=1" in the "[SPACE]" section of "p2_dark_en.ini" instead shows extra in-between pictures for each game update: as many as your screen can show, up to 180 a second, or 60 with "SMOOTH_TO_SCREEN=0". On a screen slower than 60 Hz there are fewer. This is off by default. It works with or without the wide screen view.
- The game's speed stays the same as long as the computer keeps up. When it does not, the game slows down, as the original does.
- Ships, planets, stars, dust, target markers and lens flares are smoothed. The cockpit gauges, radar and comms still update at the normal rate.
- Controls respond up to 1/30 of a second later than without it.


#### Saved games:
- The game has ten slots. Each game you save is also copied to the folder "saves", next to your saved games, whether you start the game with the launcher or not. The last 50 are kept. One more can be there, see below.
- The launcher's "Saves" page shows the slots and the copies with their place, ship, credits, kills and rating. It puts a copy back into a slot, after copying what was there. A copy marked "Always keep" stays until you delete it; at most 40 can be marked. Only a complete saved game can be put into a slot. This checks that every part is there and has the right size, not what the game does with it.
- When there are more than 50 copies, the one put aside longest ago goes. Marked copies, games that are in a slot, and the game that was last replaced in a slot never go. With 40 marked and ten different games in the slots that makes 51.
- Nothing is cleaned up while it is not certain what is in every slot, because the oldest copy may then be the only good one of a damaged game. A slot is certain if it has the empty game that comes with Privateer 2, or a complete saved game.
- If a slot is damaged or its file is missing, the game and the launcher write that down as soon as they see it: with what is in the slot, in a file ending in "-damaged.iff", or with a short note with the same ending. Nothing is cleaned up while such a file is there, also if a whole game is in the slot by then, for instance because you or a synchronisation program put it there. Look at your slots first, then delete the damaged file or the note on the launcher's "Saves" page. If it cannot be written to "saves", the note is put beside your saved games, and goes to "saves" later. If nothing can be written at all, for instance on a full disk, a message says so and nothing is cleaned up until you close the game or the launcher. Nobody can remember it after that, so copy the folder "saves" to another place first.
- Only a file with a name as the patch makes it, with "-damaged.iff" at its end, stops the clean-up. If you rename it, for instance by putting a word before it, it is a file of your own: it is left alone, and it does not count any more.
- A small file in "saves" for each slot, "slot-1-has-its-own-file.txt" and so on, says that this slot has a file of its own and which game was last seen in it. So a lost file is not mistaken for a slot that was never used, and a game that something else took out of its slot counts as replaced now, not long ago. If two or more were taken out at once and there are more than 50 copies, a note is written for them. Check each displaced game before deleting the notes. When space is tight, only the most recent replacement is guaranteed a place after cleanup resumes.
- Opening Saves can record the first sight of a saved game even while the game is open. With separate user saves this also covers an empty slot file in the user folder. An existing record is only updated during an idle scan. If another program changes a record during replacement, look for a file ending in ".previous" beside it. Keep this file and the protection note until you have checked the contents.
- Before testing a new build, close the game and launcher. Back up the GAME*.IFF files, the whole saves folder and any p2_dark_en_protect_*.txt files beside the slots in both the game and user folders. Check the copies before continuing.
- The game and the launcher take turns at the saved games. While the launcher puts one into a slot the game waits with its start, at most ten seconds. The launcher does not put anything into a slot while the game runs, also if you start the game in the meantime. This works for this version of the patch, for one Windows user at a time.
- If another program, such as one that keeps folders in step, changes a slot while the launcher puts a game into it, the launcher stops and says so. A game that had to step aside then stays in the slot or in "saves", with a name ending in "-displaced.iff", which is never cleaned up.
- If the file of a slot is cut off or missing, Privateer 2 may close by itself when it starts. To repair that, close the game, open the launcher's "Saves" page, choose the last good copy of that game, choose the same slot, and press "Put into this slot". If there is a file that is no whole saved game, the launcher asks first. It keeps that file, byte for byte, as "Damaged file" among the copies. If there was no file, a note is there. If anything else is in the slot by then than what the page showed you, also a whole game, it changes nothing: look at it again and choose again. Then start the game and load the slot. Nothing is cleaned up until you delete the damaged file or the note on the same page. If there is no copy of that game, put any other one into the slot, so that the game starts again.
- Only files the patch or the launcher made are ever cleaned up: the name says when the copy was made (UTC) and holds a checksum of what is in it. Files you rename, change or put there yourself are left alone. So are copies of builds 52 and 53, whose names do not have the checksum: they stay until you delete them, and do not count.
- "KEEP_SAVES=0" in the "[MAIN]" section of "p2_dark_en.ini" turns the copies off while playing, those of damaged games and of a recovery start included. If a copy cannot be made, for instance on a full disk, the game saves all the same, and "p2_dark_en.log" says so.

#### When something goes wrong:
- Keys, controller profiles and the settings of the mouse are written to a new file first, which then takes the place of the old one. If that fails, the old file stays as it was and a message says so.
- "Start in recovery mode" on the launcher's "Help" page, or "DARK.EXE /recovery", starts once with the original graphics in a window and with all mods and this fork's additions off. Side missions follow the story, whatever is set. No setting, key or controller assignment is saved, also not what you change in the game during that time: it works until the game closes.
- Saving works during a recovery start. The game you save over is copied first, to a file ending in "-recovery.iff" which is never cleaned up. There is no new one if the same game is among the copies marked "Always keep" or was copied like this before, and none at all with "KEEP_SAVES=0". No other copy is made, renamed or removed. The log files are written as always.
- "Make a report" writes a text file to the folder "reports" with versions, checksums, graphics cards, mods, settings, logs and recent crashes. The names of the Windows user and the computer are taken out. It is not sent anywhere. Read it before you pass it on.
- The logs of the last four starts are kept: "p2_dark_en.log" and "p2_dark_en.1.log" to "p2_dark_en.3.log".


## Compiling:
- To compile, this project requires the [VLC media player sdk vlc-3.0.21](https://download.videolan.org/pub/videolan/vlc/last/win32/) and the [libvlcpp C++ bindings](https://github.com/videolan/libvlcpp). I've set up relative paths for these, and they should be installed adjacent to the projects solution folder to avoid the need to modify any project settings.
- The NuGet package Microsoft.Windows.CppWinRT 2.0.250303.1 is needed as well. Restore the packages of the solution before the first build.
- The launcher needs the .NET SDK, 8 or newer: "dotnet build launcher -c Release". It is in the solution but not built with it, because that also needs the .NET desktop part of Visual Studio.
- To have a Release build copy the new DLL to your game as "p2den.dll", set the environment variable "P2_GAME_FOLDER" to the folder of "DARK.EXE". Without it nothing is copied.
- "make_release.ps1" builds the patch, "WAIL32.dll" and the launcher and puts them into a zip with checksums. It refuses a source with changes that are not committed, and publishes nothing. "MSS32.dll", libvlc, mods and game files are not in the zip.

## Donations:
I don't need your money. If however, my work has inspired you with an overwhelming urge to part with some of your hard earned cash. Then have at it! Cheers.
| Paypal |
| ------ |
[![](https://www.paypalobjects.com/en_AU/i/btn/btn_donateCC_LG.gif)](https://www.paypal.com/donate/?business=9MPA8DTFJQFKW&no_recurring=1&currency_code=AUD)
