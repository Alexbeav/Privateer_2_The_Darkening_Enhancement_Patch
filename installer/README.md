# Windows installer for build 62

The installer embeds the exact build 62 patch ZIP. The patch comes from commit `ab775045acc8fd3980fc2b9537276a965459863a`. Its binary distribution contains the licences and installation instructions. The installer uses the same MIT licence as this fork. It shares the launcher's original eclipse drawing and application manifest.

## For players

Run `Privateer2-Setup-0.5.1.62.exe` from outside the game. It reads local Steam and GOG registration data and Steam library manifests. If more than one installation appears, select one. You can also use Browse or paste the game folder, Windows folder or path to DARK.EXE and press Check. A path passed on the command line opens the same review process.

Close the game and launcher. Back up your player files independently. Select **Review installation**, verify the full path, then choose **Install build 62**. Start P2Launcher.exe inside the selected Windows folder. Keep the installer. To reverse the changes, run the same installer again, select the same folder and review the rollback.

Setup recognises the supported English Windows executable by SHA-256. It rejects the DOS executable. It checks for compatible media libraries before installation. It includes no game files, films, media runtimes or mod packs. See the release notes for prerequisites. A modded or different edition may be refused.

Setup runs as the current user. It never writes registry keys or changes a computer's PowerShell settings. If local policies prevent the included PowerShell script from running, consult the administrator. The separately available patch ZIP includes INSTALL.txt and the same Setup.ps1. Keep any existing backup safe.

## For developers

Use a Windows machine with the .NET SDK, .NET Framework 4.8 targeting pack and Windows PowerShell 5.1. From the directory containing this file, supply the original release archive as an absolute path.

```powershell
$archive = (Resolve-Path -LiteralPath '..\..\release\p2_dark_en_fork_0.5.1.62.zip').Path
& '.\Build.ps1' -PatchZip $archive -Out '.\bin\candidate'
```

The version and ZIP digest are pinned in Privateer2Setup.csproj and Package.cs. Future releases need new pins. Ensure the corresponding patch ZIP passes its own regression before building. The Windows executable is the standalone installer. Its review screen is mandatory, including when a path is supplied with `-Game`. The unmodified Setup.ps1 inside the approved ZIP performs the final compatibility, locking, backup, file verification and rollback checks.
