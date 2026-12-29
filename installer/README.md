# Windows installer for build 62, revision 2

Run `Privateer2-Setup-0.5.1.62-r2.exe` from outside the game. It uses an existing English 30th Anniversary Windows installation as the source for a separate playable copy. It contains the same build 62 patch ZIP as the first installer. No games, videos, media runtimes or mod packs are distributed with it.

## Install

1. Close Privateer 2 and its launcher. Back up your player files. Select an installation discovered through Steam or GOG, browse to its folder, or paste the path to the Windows `DARK.EXE` and press **Check**. The optional `-Game` argument only preselects a folder.
2. Enter a new or empty local folder under **Install the enhanced game to**. Each detected store has its own suggested location under your Windows profile's Games folder. The disk estimate includes copying the game and movies, the patch and rollback space. It uses Windows filesystem allocation units. Extra free space is useful for future saves and mods.
3. Choose **Review installation**, verify both paths, then **Install build 62**. Start `P2Launcher.exe` from the destination. The source remains in place. If setup is interrupted, keep the temporary copy and original until you have checked what happened.
4. To roll back the patch in the new copy, open Setup again, browse to the **destination** as the game folder, and choose **Review rollback → Restore previous files**. This restores program files while leaving saves and settings in the new copy. To return to the original game you can also simply start it from its store.

## Compatibility and player data

Setup checks the supported Windows executable, core game data, ten local slot files, media libraries and movie collections. The installed movie path must name a standard 30th Anniversary collection. Custom films, altered data, incomplete media sets, DOS copies, linked paths and different game versions may be refused. The version and local path are checked again before writing. A folder with an existing build 62 backup offers rollback.

Setup includes the selected installation's local slots and control profiles, keyboard file, preferences and controller presets if present. It keeps saves and settings local to the new copy. Roaming profiles, existing mod packs, log files and backup histories are excluded. Copy any separate player data yourself with the game and launcher closed.

Setup runs as the current user without changing registry keys or PowerShell policy. Windows PowerShell 5.1 must be permitted to run the included setup script. The separate manual ZIP contains the same patch with an **in-place** script for an existing Windows folder. Make a separate copy yourself before using that script.

## Build

The patch ZIP comes from commit `ab775045acc8fd3980fc2b9537276a965459863a`. The installer shares the launcher's eclipse drawing, manifest, save validation and settings helpers. `Windows-files.txt` records SHA-256 values for the 33 common game data files, paths of the 22 VLC plug-ins and byte lengths for the MP4 files, compared across the tested Steam and GOG Windows installations. It contains no game assets. The installer uses the same MIT licence as this fork.

Use a Windows machine with the .NET SDK, .NET Framework 4.8 targeting pack and Windows PowerShell 5.1. From this directory, supply an absolute path to the release archive. For example, with the ZIP in Downloads, run the following in PowerShell.

```powershell
$archive = Join-Path $HOME 'Downloads\p2_dark_en_fork_0.5.1.62.zip'
& '.\Build.ps1' -PatchZip $archive -Out '.\bin\candidate'
```

The version and ZIP digest are pinned in Privateer2Setup.csproj and Package.cs. Future releases need new pins. Run the standalone setup tests against a supported game source and a fresh destination. The embedded Setup.ps1 performs the final compatibility, locking, backup, file verification and rollback checks inside the copy.
