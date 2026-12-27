<#
Builds the patch, WAIL32.dll and the launcher and puts them into one zip with a list of checksums.
Nothing is sent anywhere: the zip stays in the folder given with -Out.

  .\make_release.ps1                     from a clean copy of the source, all changes committed
  .\make_release.ps1 -AllowChanges       to try it out; the zip is marked "-test"

Needs Visual Studio 2022 or its Build Tools with C++, the .NET SDK, and what README.md lists under "Compiling".
#>
[CmdletBinding()]
param([string]$Out = (Join-Path $PSScriptRoot '..\release'), [switch]$AllowChanges)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

function Invoke-Tool([string]$What, [string]$Program, [string[]]$Arguments) {
    $lines = & $Program @Arguments 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { $lines | Select-Object -Last 30 | Out-Host; throw "$What failed." }
    $lines
}

$source = $PSScriptRoot
$commit = "$(Invoke-Tool 'git' 'git' @('-C', $source, 'rev-parse', 'HEAD'))".Trim()
$isChanged = [bool](Invoke-Tool 'git' 'git' @('-C', $source, 'status', '--porcelain'))
if ($isChanged -and -not $AllowChanges) { throw 'There are changes which are not committed. Commit them, or use -AllowChanges for a test.' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio or its Build Tools were not found.' }
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'MSBuild was not found.' }

$Out = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out))
$work = Join-Path $Out ('build-' + $commit.Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

# The same source gives the same files, in whichever folder it is: no build time in them, and no path of this computer.
$before = $env:_CL_, $env:_LINK_, $env:P2_GAME_FOLDER
try {
    $env:_CL_ = "/Brepro `"/d1trimfile:$source`""; $env:_LINK_ = '/Brepro /PDBALTPATH:%_PDB%'; $env:P2_GAME_FOLDER = ''
    foreach ($project in 'p2_dark_en', 'WAIL32') {
        Write-Host "Building $project"
        Invoke-Tool $project $msbuild @((Join-Path $source "$project\$project.vcxproj"), '/t:Rebuild', '/m', '/nologo', '/v:minimal', '/p:Configuration=Release', '/p:Platform=Win32',
            "/p:SolutionDir=$source\", "/p:OutDir=$work\$project\", "/p:IntDir=$work\obj-$project\", '/p:PostBuildEventUseInBuild=false') | Out-Null
    }
} finally { $env:_CL_, $env:_LINK_, $env:P2_GAME_FOLDER = $before }
Write-Host 'Building the launcher'
# Git may give the texts either kind of line end, and the compiler's result depends on it. So it gets a copy with one kind.
function Get-Text([string]$Path) { ,[Text.Encoding]::UTF8.GetBytes(([Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($Path)) -replace "`r?`n", "`r`n")) }
$launcher = "$work\launcher-source"
if (Test-Path -LiteralPath $launcher) { Remove-Item -LiteralPath $launcher -Recurse -Force }
New-Item -ItemType Directory $launcher | Out-Null
foreach ($file in Get-ChildItem -LiteralPath "$source\launcher" -File) { [IO.File]::WriteAllBytes("$launcher\$($file.Name)", (Get-Text $file.FullName)) }
Invoke-Tool 'The launcher' 'dotnet' @('build', "$launcher\P2Launcher.csproj", '-c', 'Release', '--no-incremental', '-nologo', '-v', 'q', '-p:ContinuousIntegrationBuild=true', '-o', "$work\launcher") | Out-Null

$version = (Get-Item -LiteralPath "$work\p2_dark_en\p2_dark_en.dll").VersionInfo
$number = '{0}.{1}.{2}.{3}' -f $version.FileMajorPart, $version.FileMinorPart, $version.FileBuildPart, $version.FilePrivatePart
$launcherNumber = (Get-Item -LiteralPath "$work\launcher\P2Launcher.exe").VersionInfo.FileVersion
if ($launcherNumber -ne $number) { throw "The launcher says it is $launcherNumber, the patch $number. Change launcher\P2Launcher.csproj." }
$name = "p2_dark_en_fork_$number" + $(if ($isChanged) { '-test' })

# Only what is named here goes in. Game files, MSS32.dll, VLC and mods never do.
$files = [ordered]@{
    'LICENSE.txt'               = "$source\LICENSE"
    'LICENSE-miniz.txt'         = "$source\p2_dark_en\miniz\LICENSE"
    'MODS.md'                   = "$source\MODS.md"
    'P2Launcher.exe'            = "$work\launcher\P2Launcher.exe"
    'P2Launcher.exe.config'     = "$work\launcher\P2Launcher.exe.config"
    'WAIL32.dll'                = "$work\WAIL32\WAIL32.dll"
    'p2_dark_en_readme.md'      = "$source\README.md"
    'p2den.dll'                 = "$work\p2_dark_en\p2_dark_en.dll"
}
$content = [ordered]@{}
foreach ($file in $files.Keys) {
    $data = if ($file -match '\.(txt|md)$') { Get-Text $files[$file] } else { [IO.File]::ReadAllBytes($files[$file]) }
    foreach ($text in [Text.Encoding]::ASCII.GetString($data), [Text.Encoding]::Unicode.GetString($data)) {
        foreach ($path in [Environment]::GetFolderPath('UserProfile'), $source) {
            if ($text.IndexOf($path, [StringComparison]::OrdinalIgnoreCase) -ge 0) { throw "$file holds a path of this computer." }
        }
    }
    $content[$file] = $data
}
# The files that are named in it are the ones in this zip, whatever they are. The functions are the same as in the author's installer.
$common = ([IO.File]::ReadAllLines("$source\install_common.ps1") | Where-Object { $_ -notmatch '^#' } | ForEach-Object { "    $_" }) -join "`r`n"
$names = @($content.Keys) + 'INSTALL.txt', 'SHA256SUMS.txt'
$text = [Text.Encoding]::ASCII.GetString((Get-Text "$source\install.txt")).Replace('@NUMBER@', $number).Replace('@SOURCE@', "$commit$(if ($isChanged) { ' with changes that are not committed' })").
    Replace('@COMMON@', $common).Replace('@LIST@', '    ' + ($names -join "`r`n    ")).Replace('@NAMES@', "'" + ($names -join "', '") + "'")
if ($text -match '@[A-Z]+@') { throw "install.txt still holds $($Matches[0])." }
$content['INSTALL.txt'] = [Text.Encoding]::ASCII.GetBytes($text)
$sha = [Security.Cryptography.SHA256]::Create()
function Get-Sum([byte[]]$Data) { [BitConverter]::ToString($sha.ComputeHash($Data)).Replace('-', '').ToLowerInvariant() }
$content['SHA256SUMS.txt'] = [Text.Encoding]::ASCII.GetBytes((($content.Keys | ForEach-Object { "$(Get-Sum $content[$_])  $_" }) -join "`n") + "`n")

Add-Type -AssemblyName System.IO.Compression
$zip = Join-Path $Out "$name.zip"
# Every file has the time of the commit.
$time = [DateTimeOffset]::FromUnixTimeSeconds([long]"$(Invoke-Tool 'git' 'git' @('-C', $source, 'log', '-1', '--format=%ct'))".Trim())
$stream = [IO.File]::Create($zip)
$archive = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in $content.Keys) {
        $entry = $archive.CreateEntry($file, [IO.Compression.CompressionLevel]::Optimal)
        $entry.LastWriteTime = $time
        $to = $entry.Open()
        $to.Write($content[$file], 0, $content[$file].Length)
        $to.Dispose()
    }
} finally { $archive.Dispose(); $stream.Dispose() }

$sum = Get-Sum ([IO.File]::ReadAllBytes($zip))
[IO.File]::WriteAllText("$zip.sha256", "$sum  $name.zip`n")
Write-Host "$zip`n$((Get-Item -LiteralPath $zip).Length) bytes, SHA-256 $sum`nNothing was published."
