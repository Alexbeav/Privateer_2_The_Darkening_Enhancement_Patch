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
# While this is held, Windows starts no DARK.EXE from that folder, and no other installation gets past this line. It ends with this
# program, however that ends, and leaves nothing behind.
function Lock-Game([string]$Folder) {
    for ($i = 1; ; $i++) {
        try { $hold = [IO.File]::Open((Join-Path $Folder 'DARK.EXE'), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None); break }
        catch { if ($i -ge 10) { throw "DARK.EXE is in use, perhaps by another installation. Nothing was changed. $_" }; Start-Sleep -Milliseconds 300 }
    }
    try {
        $at = (Get-Item -LiteralPath $Folder).FullName.TrimEnd('\')
        if (Get-Process DARK, P2Launcher -ErrorAction SilentlyContinue | Where-Object { -not $_.Path -or (Split-Path $_.Path) -eq $at }) { throw 'Close the game and the launcher first. Nothing was changed.' }
    } catch { $hold.Dispose(); throw }
    $hold
}
# A new folder of this run alone. Only what this run puts there is ever deleted, and the folder itself only when it is empty.
function New-Work([string]$Folder) { $work = Join-Path $Folder "set-aside-$([guid]::NewGuid().ToString('N'))"; New-Item -ItemType Directory $work | Out-Null; $work }
function Remove-Work([string]$Work) { try { [IO.Directory]::Delete($Work) } catch { } }
# Deletes a file of this run's own folder if it still is what this run knows it to be. Otherwise it stays.
function Remove-Own([string]$Path, [string[]]$Known) { try { if ([IO.File]::Exists($Path) -and $Known -contains (Get-Sum $Path)) { [IO.File]::Delete($Path) } } catch { } }
# The file is the old one or the new one, never half of it. $Known are the checksums of the files that may go: all others belong to
# somebody else. What was in the place is moved out first and looked at there, so nothing can come in between: if it is not known, it
# goes back and this stops. With -Aside it stays in $Work instead, and its path is given back.
function Set-GameFile([string]$Folder, [string]$Name, [byte[]]$Bytes, [string]$Wanted, [string[]]$Known, [string]$Work, [switch]$Aside, $Applied) {
    $path = Join-Path $Folder $Name; $is = Get-Sum $path
    if ($is -eq $Wanted) { return }
    $strange = "$path was changed by something else. That file was left as it is."
    if ($is -ne 'absent' -and $Known -notcontains $is -and -not $Aside) { throw $strange }
    $new = Join-Path $Work "$([guid]::NewGuid().ToString('N')).new"; $out = Join-Path $Work "$(Split-Path $Name -Leaf).$([guid]::NewGuid().ToString('N').Substring(0, 8))"
    try {
        if ($Wanted -ne 'absent') { [IO.File]::WriteAllBytes($new, $Bytes); Assert-Sum $new $Wanted }
        if ($is -eq 'absent') { [IO.File]::Move($new, $path) }
        elseif ($Wanted -eq 'absent') { [IO.File]::Move($path, $out) }
        else { [IO.File]::Replace($new, $path, $out) }
    }
    catch {
        if ([IO.File]::Exists($out) -and -not [IO.File]::Exists($path)) {
            # A partial exchange changed the destination. Recovery must revisit it if this immediate repair fails.
            if ($null -ne $Applied) { $Applied.Add($Name) }
            [IO.File]::Move($out, $path)
            if ($null -ne $Applied) { [void]$Applied.Remove($Name) }
        }
        Remove-Own $new $Wanted
        throw
    }
    # The destination has changed, even if the displaced file cannot be read.
    if ($null -ne $Applied) { $Applied.Add($Name) }
    if (-not [IO.File]::Exists($out)) { return }
    if ($Known -contains (Get-Sum $out)) { Remove-Own $out $Known; return }
    if ($Aside) { return $out }
    if ($Wanted -eq 'absent') { [IO.File]::Move($out, $path) } else { [IO.File]::Replace($out, $path, $new); Remove-Own $new $Wanted }
    if ($null -ne $Applied) { [void]$Applied.Remove($Name) }
    throw $strange
}
# All of them or none: if one cannot be written, or is not the wanted one at the end, those that were changed go back. $Report says how
# that went. Left: another program changed it, so it stays. Aside: such a file was in the way, and is in $Work now. Bad: not put back.
function Set-GameFiles([string]$Folder, [string[]]$Names, [hashtable]$Files, [hashtable]$Sums, [hashtable]$Known, [string]$Work, [hashtable]$Report) {
    $old = @{}; $was = @{}; $changed = [Collections.Generic.List[string]]::new($Names.Length); $Report.Left = @(); $Report.Aside = @(); $Report.Bad = @()
    foreach ($name in $Names) {
        $path = Join-Path $Folder $name; $was[$name] = 'absent'; $old[$name] = $null
        if ([IO.File]::Exists($path)) { $old[$name] = [IO.File]::ReadAllBytes($path); $was[$name] = Get-HexSum $old[$name] }
    }
    try {
        foreach ($name in $Names) { Set-GameFile $Folder $name $Files[$name] $Sums[$name] $Known[$name] $Work -Applied $changed }
        foreach ($name in $Names) { Assert-Sum (Join-Path $Folder $name) $Sums[$name] }
    }
    catch {
        $why = $_
        foreach ($name in $changed) { try { $Report.Aside += @(Set-GameFile $Folder $name $old[$name] $was[$name] $Sums[$name] $Work -Aside) } catch { $Report.Bad += $name } }
        foreach ($name in $Names) { try { if ($Report.Bad -notcontains $name -and (Get-Sum (Join-Path $Folder $name)) -ne $was[$name]) { if ($changed -contains $name) { $Report.Bad += $name } else { $Report.Left += $name } } } catch { $Report.Bad += $name } }
        # If reading the displaced file failed, it may still be here even though recovery succeeded.
        try { $Report.Aside = @([IO.Directory]::GetFiles($Work)) }
        catch { $Report.Aside += (Join-Path $Work '*') }
        throw $why
    }
}
