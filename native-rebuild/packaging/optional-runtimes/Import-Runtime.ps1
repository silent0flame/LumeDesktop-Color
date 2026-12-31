# PowerShell 5.1+. Offline only. Run from your own extracted verse folder.
[CmdletBinding(PositionalBinding=$false)]
param(
    [Parameter(Mandatory, ParameterSetName='Player')][string]$MpvArchive,
    [Parameter(Mandatory, ParameterSetName='Taskbar')][string]$TaskbarSource
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-LocalPath([string]$Path) {
    # Require existing components on a local volume. Never traverse junctions,
    # symbolic links, network/device paths or alternate data streams.
    if ($Path -notmatch '^[A-Za-z]:[\\/]' -or $Path.Substring(2).Contains(':') -or
        $Path -match '(^|[\\/])\.\.?([\\/]|$)' -or
        [IO.DriveInfo]::new($Path.Substring(0,3)).DriveType -notin @('Fixed','Removable')) {
        throw "Use an absolute local path without dot segments: $Path"
    }
    $full = [IO.Path]::GetFullPath($Path)
    $current = [IO.Path]::GetPathRoot($full)
    foreach ($part in $full.Substring($current.Length).Split('\')) {
        if (!$part) { continue }
        $current = [IO.Path]::Combine($current, $part)
        if ([IO.File]::GetAttributes($current) -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing a reparse point: $current"
        }
    }
}
function Copy-Input([string]$Source, [string]$Target) {
    Assert-LocalPath $Source
    if ([IO.FileInfo]::new($Source).Length -gt 32MB) { throw "Oversized input: $Source" }
    Assert-NewPath $Target
    [IO.File]::Copy($Source, $Target, $false)
}
function Assert-NewPath([string]$Path) {
    # File.Exists alone can miss a dangling link.
    $parent = [IO.Path]::GetDirectoryName($Path)
    Assert-LocalPath $parent
    if ([IO.Directory]::GetFileSystemEntries($parent, [IO.Path]::GetFileName($Path)).Length) {
        throw "Target already exists. Use a fresh extraction: $Path"
    }
}
function Assert-Hash([string]$Path, [string]$Expected) {
    Assert-LocalPath $Path
    $actual = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
    if ($actual -ne $Expected) { throw "Unexpected SHA-256 for $Path ($actual)" }
    Write-Output "$actual  $([IO.Path]::GetFileName($Path))"
}

$root = $PSScriptRoot
Assert-LocalPath $root
foreach ($required in 'verse.exe','OPTIONAL-RUNTIMES.txt','wallpaper-runtime\lume-mpv-stream.dll') {
    $path = Join-Path $root $required
    Assert-LocalPath $path
    if (![IO.File]::Exists($path)) { throw "Run from a fresh verse extraction. Missing $required" }
}
$player = $PSCmdlet.ParameterSetName -eq 'Player'
if ($player) {
    Assert-LocalPath $MpvArchive
    $destination = Join-Path $root 'wallpaper-runtime'
    $files = [ordered]@{
        'd3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
        'mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    }
    foreach ($name in $files.Keys) { Assert-NewPath (Join-Path $destination $name) }
    if ([IO.Directory]::GetFileSystemEntries($destination).Length -ne 1) {
        throw 'Only the original stream plugin is allowed in wallpaper-runtime before import.'
    }
    $tar = [IO.Path]::Combine([Environment]::SystemDirectory, 'tar.exe')
    if (![IO.File]::Exists($tar)) { throw 'Windows tar.exe unavailable. See OPTIONAL-RUNTIMES.txt.' }
} else {
    Assert-LocalPath $TaskbarSource
    $destination = Join-Path $root 'taskbar-runtime'
    Assert-NewPath $destination
    if (($root + '\').StartsWith([IO.Path]::GetFullPath($TaskbarSource).TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'The client must be outside the source folder.'
    }
}

$temp = Join-Path $root ('.runtime-' + [guid]::NewGuid().ToString('N'))
Assert-NewPath $temp
[void][IO.Directory]::CreateDirectory($temp)
try {
    Assert-LocalPath $temp
    if ($player) {
        # Verify a private snapshot, then extract only the two pinned members.
        $archive = Join-Path $temp 'player.7z'
        Copy-Input $MpvArchive $archive
        Assert-Hash $archive 'D74E88B5ACF6F4F4B72DAE66C01C439154FE343AB7ED02874B4AAEED651B8C89'
        & $tar -xf $archive -C $temp -- d3dcompiler_43.dll mpv.exe
        if ($LASTEXITCODE -ne 0) { throw 'Windows tar.exe cannot extract this 7z. See OPTIONAL-RUNTIMES.txt.' }
        foreach ($name in $files.Keys) { Assert-Hash (Join-Path $temp $name) $files[$name] }
        # No replace, same volume. Publish the executable last, so interruption
        # cannot leave a launchable player with a missing companion DLL.
        foreach ($name in $files.Keys) {
            $target = Join-Path $destination $name
            Assert-NewPath $target
            [IO.File]::Move((Join-Path $temp $name), $target)
        }
    } else {
        $manifest = Join-Path $temp 'SHA256SUMS.txt'
        $inputManifest = Join-Path $TaskbarSource 'SHA256SUMS.txt'
        Copy-Input $inputManifest $manifest
        Assert-Hash $manifest 'A9CF73447BEF26A47B78A52425F7DDA6F532210A735461CBB2795D9842D580D2'
        # Only the exact pinned list, including notices, source patch and licenses.
        $count = 0
        foreach ($line in [IO.File]::ReadAllLines($manifest)) {
            if ($line -cnotmatch '^([A-F0-9]{64}) \*((?:x64/|arm64/)?(?:Assets/|frameworks/)?[A-Za-z0-9_.-]+)$') {
                throw 'Invalid taskbar inventory.'
            }
            $expected = $Matches[1]
            $relative = $Matches[2]
            if ($relative.StartsWith('arm64/')) { continue }
            $source = Join-Path $TaskbarSource $relative
            $copy = Join-Path $temp $relative
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($copy))
            Copy-Input $source $copy
            Assert-Hash $copy $expected
            ++$count
        }
        if ($count -ne 24) { throw 'Incomplete taskbar inventory.' }
        Assert-NewPath $destination
        [IO.Directory]::Move($temp, $destination)
    }
    Write-Output "Imported into $destination. No imported code was started or installed."
} finally {
    if ([IO.Directory]::Exists($temp)) {
        Assert-LocalPath $temp
        if ([IO.Path]::GetDirectoryName($temp) -ne $root -or [IO.Path]::GetFileName($temp) -notmatch '^\.runtime-[a-f0-9]{32}$') {
            throw 'Unexpected staging directory.'
        }
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
