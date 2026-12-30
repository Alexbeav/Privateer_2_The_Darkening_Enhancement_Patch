# Windows installer for build 67

Run `Privateer2-Setup-0.5.1.67.exe` from outside the game. It needs a complete supported English Windows installation of Privateer 2, 30th Anniversary Edition. The download contains the launcher and patch. The game, movies, media runtimes and optional mods are separate.

## Install

Close the game and launcher. Back up your saves, controls and settings independently. Choose a detected installation or browse to the Windows folder or its `DARK.EXE`. You can also paste the path and press **Check**. The optional `-Game` argument only preselects a folder.

Choose one of these modes.

- **Separate copy** is the default. Choose a new or empty local folder. Check the source, destination and estimated disk space. Choose **Review installation**, then **Install build 67**. Run `P2Launcher.exe` from that folder. The copy includes movies, the ten local slots and local settings and controller profiles when present. Roaming profiles, mods, logs and previous backup histories stay behind. The original installation stays unchanged. If setup is interrupted, keep both folders until you have checked what happened.
- **Integrate with Steam** or **Integrate with GOG Galaxy** patches the selected store installation in place. Setup only offers this when the folder matches store registration. Check the warning, path and required space. Choose **Review installation**, then confirm the named store. Setup backs up the replaced files and settings. Existing save and settings locations still apply. Store updates or file verification can replace the patch. Cloud sync may change saves independently.

## Play

In an integrated installation, choose the Windows version of the game in the client. The launcher's **Play through Steam** or **Play through GOG Galaxy** button asks the client to start the registered game. **Play directly** starts the local Windows executable. If the client requests a different game or edition, cancel and check its library. Galaxy must be installed with the game imported. Overlay, playtime and cloud features depend on the client and its settings. The launcher leaves client configuration, shortcuts and launch arguments alone.

## Go back

Run this installer again. Select the folder you actually patched. For a separate copy browse to the new folder. Choose **Review rollback**, verify the path, then **Restore previous files**. This restores program files while keeping current saves and settings. Retain the backup folder until you have verified your game. Keep it under a different name if you reinstall. For a separate copy you can also play the untouched original.

## Compatibility

Setup checks the supported Windows executable, core game data, ten local slot files, media libraries and movie collections. The installed movie path must name a standard 30th Anniversary collection. Custom films, altered data, incomplete media sets, DOS copies, linked paths and different game versions may be refused. Space estimates use the destination volume's allocation units. Leave room for future backups and mods.

Setup runs as the current user without changing registry keys or PowerShell policy. Windows PowerShell 5.1 must be permitted to run the included script. The separate manual ZIP contains the same patch with an **in-place** script for an existing Windows folder. Make a separate copy yourself before using that script.

## Build

The release workflow builds the patch ZIP and this installer from the same tagged commit. `INSTALL.txt` in the ZIP names it. The installer shares the launcher's store discovery, eclipse drawing, manifest, save validation and settings helpers. `Windows-files.txt` records SHA-256 values for the 33 common game data files, paths of the 22 VLC plug-ins and byte lengths for the MP4 files, compared across the tested Steam and GOG Windows installations. It contains no game assets. The installer uses the same MIT licence as this fork.

Use a Windows machine with the .NET SDK, .NET Framework 4.8 targeting pack and Windows PowerShell 5.1. From this directory, supply an absolute path to the release archive. For example, with the ZIP in Downloads, run the following in PowerShell.

```powershell
$archive = Join-Path $HOME 'Downloads\p2_dark_en_fork_0.5.1.67.zip'
& '.\Build.ps1' -PatchZip $archive -Out '.\bin\candidate' -Pin
```

The version is in Privateer2Setup.csproj. The ZIP digest in Package.cs is all zeros in the repository, and `-Pin` writes the digest of the given ZIP there. The published setup source holds the digest of its release, so it needs no `-Pin`. Run the standalone setup tests against a supported game source and a fresh destination. The embedded Setup.ps1 performs the final compatibility, locking, backup, file verification and rollback checks in the selected destination.
