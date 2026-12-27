# What the two blocks of INSTALL.txt and the author's own installer have in common. make_release.ps1 puts it into the blocks.
# Every file is read into memory once and compared with its checksum there. What was checked is what is written, whatever happens to
# the file it came from. "absent" stands for no file.
function Get-HexSum([byte[]]$Bytes) { $sha = [Security.Cryptography.SHA256]::Create(); try { -join ($sha.ComputeHash($Bytes) | ForEach-Object { $_.ToString('x2') }) } finally { $sha.Dispose() } }
function Get-Sum([string]$Path) { if ([IO.File]::Exists($Path)) { Get-HexSum ([IO.File]::ReadAllBytes($Path)) } else { 'absent' } }
function Assert-Sum([string]$Path, [string]$Wanted) { $is = Get-Sum $Path; if ($is -ne $Wanted) { throw "$Path is not the wanted file: $is, wanted $Wanted." } }
# A list of checksums: each of these names once, and no other.
function Read-List([string[]]$Lines, [string[]]$Names) {
    $sums = @{}
    foreach ($line in $Lines) {
        if (-not $line.Trim()) { continue }
        if ($line -cnotmatch '^([0-9a-f]{64}|absent)  (\S.*)$') { throw "The list of checksums cannot be read: $line" }
        $sum = $Matches[1]; $name = $Matches[2]
        if ($Names -cnotcontains $name) { throw "The list of checksums names $name, which does not belong there." }
        if ($sums.ContainsKey($name)) { throw "The list of checksums names $name twice." }
        $sums[$name] = $sum
    }
    foreach ($name in $Names) { if (-not $sums.ContainsKey($name)) { throw "The list of checksums does not name $name." } }
    $sums
}
function Read-Files([string]$Folder, [hashtable]$Sums) {
    $files = @{}
    foreach ($name in $Sums.Keys) {
        $path = Join-Path $Folder $name; $files[$name] = $null
        if ($Sums[$name] -eq 'absent') { Assert-Sum $path 'absent'; continue }
        if (-not [IO.File]::Exists($path)) { throw "$path is missing." }
        $files[$name] = [IO.File]::ReadAllBytes($path)
        if ((Get-HexSum $files[$name]) -ne $Sums[$name]) { throw "$path is damaged or was changed." }
    }
    $files
}
# Written beside its place and then exchanged, so the file is the old one or the new one, never half of it. What an earlier one that was
# cut off left beside it goes first.
function Set-GameFile([string]$Folder, [string]$Name, [byte[]]$Bytes, [string]$Wanted) {
    $path = Join-Path $Folder $Name
    foreach ($left in [IO.Directory]::GetFiles($Folder, "$Name.*.new")) { if ($left -match '\.[0-9a-f]{32}\.new$') { [IO.File]::Delete($left) } }
    if ((Get-Sum $path) -eq $Wanted) { return }
    if ($Wanted -eq 'absent') { [IO.File]::Delete($path) }
    else {
        $new = "$path.$([guid]::NewGuid().ToString('N')).new"
        try {
            [IO.File]::WriteAllBytes($new, $Bytes); Assert-Sum $new $Wanted
            if ([IO.File]::Exists($path)) { [IO.File]::Replace($new, $path, [NullString]::Value) } else { [IO.File]::Move($new, $path) }
        } finally { [IO.File]::Delete($new) }
    }
    Assert-Sum $path $Wanted
}
# All of them or none: if one cannot be written, or is not the wanted one at the end, those from before come back.
function Set-GameFiles([string]$Folder, [string[]]$Names, [hashtable]$Files, [hashtable]$Sums) {
    $old = @{}; $was = @{}
    foreach ($name in $Names) {
        $path = Join-Path $Folder $name; $was[$name] = 'absent'; $old[$name] = $null
        if ([IO.File]::Exists($path)) { $old[$name] = [IO.File]::ReadAllBytes($path); $was[$name] = Get-HexSum $old[$name] }
    }
    try {
        foreach ($name in $Names) { Set-GameFile $Folder $name $Files[$name] $Sums[$name] }
        foreach ($name in $Names) { Assert-Sum (Join-Path $Folder $name) $Sums[$name] }
    }
    catch {
        $why = $_; $bad = @()
        foreach ($name in $Names) { try { Set-GameFile $Folder $name $old[$name] $was[$name] } catch { $bad += $name } }
        if ($bad) { throw "It failed, and these files could not be put back: $($bad -join ', '). $why" }
        throw "The files that were there are in place again. $why"
    }
}
