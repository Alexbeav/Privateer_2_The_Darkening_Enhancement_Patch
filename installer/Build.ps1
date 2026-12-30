[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PatchZip,
    [Parameter(Mandatory=$true)][string]$Out,
    [switch]$Pin
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$archive = (Resolve-Path -LiteralPath $PatchZip).ProviderPath
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$project = Join-Path $PSScriptRoot 'Privateer2Setup.csproj'
$version = ([xml][IO.File]::ReadAllText($project)).Project.PropertyGroup.Version
if ($Pin) {
    $package = Join-Path $PSScriptRoot 'Package.cs'
    $digest = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    $text = [IO.File]::ReadAllText($package)
    [IO.File]::WriteAllText($package, [regex]::Replace($text, '(?<=const string Expected = ")[0-9a-f]{64}(?=")', $digest))
}
$expected = [regex]::Match([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'Package.cs')), 'const string Expected = "([0-9a-f]{64})"').Groups[1].Value
if (!$expected -or (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $expected) {
    throw 'The patch ZIP does not match the pinned release.'
}
$name = "Privateer2-Setup-$version.exe"
$target = Join-Path $output $name
if (Test-Path -LiteralPath $target) { throw 'Choose a new output directory to avoid replacing an existing installer.' }
$build = Join-Path $PSScriptRoot 'bin\verified-build'
& dotnet build $project -c Release --no-incremental -p:ContinuousIntegrationBuild=true "-p:PatchZip=$archive" -o $build -nologo -v q
if ($LASTEXITCODE -ne 0) { throw 'Installer build failed.' }
$exe = Join-Path $build $name
if ((Get-Item -LiteralPath $exe).VersionInfo.FileVersion -ne $version) { throw 'Wrong installer version.' }
[void][IO.Directory]::CreateDirectory($output)
[IO.File]::Copy($exe, $target, $false)
Get-FileHash -LiteralPath $target -Algorithm SHA256
