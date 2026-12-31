# Execute from native-rebuild in Windows PowerShell 5.1 or PowerShell 7:
# .\tools\package-verse.ps1 -BuildDirectory ..\build-artifacts\verse-release -OutputDirectory ..\build-artifacts\dist
# OutputDirectory must be new. Use -DirectoryOnly for a local candidate.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [switch]$DirectoryOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$source = (Get-Item -LiteralPath "$PSScriptRoot/..").FullName
$build = (Get-Item -LiteralPath $BuildDirectory).FullName
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$name = 'verse-0.0.1-Windows-x64'
$stage = Join-Path $out $name
$utf8 = [Text.UTF8Encoding]::new($false)
$files = [Collections.Generic.SortedDictionary[string,string]]::new([StringComparer]::Ordinal)
$seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
if (Test-Path -LiteralPath $out) { throw "Refusing to reuse $out" }
if ((Test-Path -LiteralPath "$build/taskbar-runtime") -or
    (Test-Path -LiteralPath "$build/wallpaper-runtime/mpv.exe")) { throw 'Use a clean release build.' }

function Get-ContentDigest([string]$File) {
    $stream = [IO.File]::OpenRead($File)
    $hash = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','').ToLowerInvariant() }
    finally { $hash.Dispose(); $stream.Dispose() }
}
function Confirm-ReleaseFile([string]$File, [string]$Expected) {
    if ((Get-ContentDigest $File) -ne $Expected) { throw "Unexpected release file $File" }
}
function Copy-ReleaseFile([string]$Base, [string]$Relative, [string]$Target = $Relative, [string]$Expected = '') {
    foreach ($path in @($Relative, $Target)) {
        if (!$path -or $path -match '(^|/)(\.{1,2}|tests|node_modules|build-artifacts|taskbar-runtime|assets/fonts)(/|$)|(^/|//|[:\\])') {
            throw "Unsafe payload path $path"
        }
    }
    if (!$seen.Add($Target)) { throw "Duplicate payload $Target" }
    $inputPath = [IO.Path]::Combine($Base, $Relative)
    $destination = [IO.Path]::Combine($stage, $Target)
    if ([IO.File]::GetAttributes($inputPath) -band [IO.FileAttributes]::ReparsePoint) { throw "Redirected input $inputPath" }
    if (!$Expected) { $Expected = Get-ContentDigest $inputPath }
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
    [IO.File]::Copy($inputPath, $destination, $false)
    Confirm-ReleaseFile $destination $Expected
    $files.Add($Target, $Expected)
}
function Read-ReleaseManifest([string]$Header) {
    foreach ($line in [IO.File]::ReadAllLines("$build/generated/$Header")) {
        if ($line -cmatch '^\s*\{L"([^"]+)", (\d+)ULL, "([0-9a-f]{64})"\},$') {
            [pscustomobject]@{ Path = $Matches[1]; Length = [long]$Matches[2]; Digest = $Matches[3] }
        } elseif ($line -match '\{L"') { throw "Malformed $Header" }
    }
}

$exe = Get-Item -LiteralPath "$build/verse.exe"
if ($exe.VersionInfo.ProductName -cne 'verse' -or $exe.VersionInfo.FileVersion -ne '0.0.1') { throw 'Wrong version resource.' }
$pe = [IO.File]::ReadAllBytes($exe.FullName)
if ([BitConverter]::ToUInt16($pe, [BitConverter]::ToInt32($pe,60)+4) -ne 0x8664) { throw 'Expected x64 verse.exe.' }
Confirm-ReleaseFile "$source/packaging/lume.ico" '6a5c3e4280c3b373e13f86218dbff030ce10547e3cf1b7df7ddcc0417ddb91c2'
Confirm-ReleaseFile "$build/ui/assets/notifications/off-work-squidward.wav" '7b58e492cd11c59d02d95a331b05f5f76712519e95b552de584d95c457faa56e'
$components = @(Read-ReleaseManifest 'verse_component_manifest.h')
$expectedComponents = @('verseGlass.dll','verseIconHost.exe','verseMusicHost.exe',
    'verseMinimizeHost32.exe','verseMinimizeHost64.exe','verseMinimizeHook32.dll',
    'verseMinimizeHook64.dll','WebView2Loader.dll','wallpaper-runtime/lume-mpv-stream.dll')
if ($components.Count -ne 9 -or (Compare-Object $expectedComponents $components.Path -CaseSensitive)) { throw 'Wrong component set.' }
$ui = @(Read-ReleaseManifest 'ui_integrity_manifest.h')
$uiPaths = [IO.File]::ReadAllLines("$build/ui/payload-manifest.txt")
if (!$ui.Count -or ($ui.Path -join "|") -cne ($uiPaths -join "|") -or 'index.html' -cnotin $uiPaths) { throw 'UI manifests disagree.' }

[void](New-Item -ItemType Directory -Path $out)
Copy-ReleaseFile $build 'verse.exe'
foreach ($component in $components) {
    Copy-ReleaseFile $build $component.Path $component.Path $component.Digest
}
foreach ($item in $ui) {
    $rel = $item.Path
    Confirm-ReleaseFile "$source/ui/$rel" $item.Digest
    foreach ($folder in 'ui','ui-recovery') { Copy-ReleaseFile $build "ui/$rel" "$folder/$rel" $item.Digest }
}
foreach ($folder in 'ui','ui-recovery') { Copy-ReleaseFile $build 'ui/payload-manifest.txt' "$folder/payload-manifest.txt" }
foreach ($item in 'Import-Runtime.ps1','OPTIONAL-RUNTIMES.txt') {
    Copy-ReleaseFile $build $item $item (Get-ContentDigest "$source/packaging/optional-runtimes/$item")
}
foreach ($item in 'WebView2-LICENSE.txt','WebView2-NOTICE.txt','verseGlass.NOTICE','verseMinimize.NOTICE.md','verseMinimize.SOURCES.md') {
    Copy-ReleaseFile $build $item
}
Copy-ReleaseFile (Split-Path $source) 'LICENSE'
foreach ($item in 'dr-flac-LICENSE.txt','dr-flac-SOURCES.md','lunar-javascript-LICENSE.txt','lunar-javascript-SOURCES.md',
        'nlohmann-json-LICENSE.txt','nlohmann-json-SOURCES.md','opencc-data-LICENSE.txt','opencc-data-SOURCES.md',
        'opencc-js-LICENSE.txt','opencc-js-THIRD_PARTY_LICENSES.md') {
    Copy-ReleaseFile $source "licenses/$item"
}
foreach ($item in 'platform/windows/widget_ui/LICENSE','platform/windows/widget_ui/SOURCES.md',
        'platform/windows/music_providers/ONLINE_PROVENANCE.md','platform/windows/music_providers/FOLIA-PLAYBACK-SOURCES.md',
        'platform/windows/music_providers/NETEASE-API-LICENSE.txt','vendor/miniz/LICENSE','vendor/miniz/SOURCES.md',
        'platform/windows/clock/SOURCES.md','platform/windows/dynamic_island/assets/SOURCES.md','platform/windows/weather/assets/SOURCES.md') {
    Copy-ReleaseFile $source $item "licenses/$item"
}
[IO.File]::WriteAllText("$stage/NOTICE.txt", @'
verse 0.0.1 for Windows x64
Independent modification of Lume Desktop under GNU AGPL v3. See LICENSE.
Modified 2026-12-31. Changes include GlassFix19, independent app identity,
local storage, artwork, notifications and optional runtime distribution.
No upstream account, update or service affiliation is implied.
Corresponding source https://github.com/silent0flame/LumeDesktop-Color/tree/0.0.1
Release and source archive https://github.com/silent0flame/LumeDesktop-Color/releases/tag/0.0.1
Extract into a new directory and run verse.exe. Read OPTIONAL-RUNTIMES.txt
before enabling video wallpapers or Windows 11 taskbar transparency.
'@, $utf8)
$files.Add('NOTICE.txt', (Get-ContentDigest "$stage/NOTICE.txt"))
$lines = foreach ($key in $files.Keys) { "$($files[$key])  $key" }
[IO.File]::WriteAllLines("$out/$name.SHA256SUMS", [string[]]$lines, $utf8)
Write-Output "$stage ($($files.Count) files, $($ui.Count) UI files per copy)"
if (!$DirectoryOnly) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::Open("$out/$name.zip", 'Create')
    try {
        foreach ($key in $files.Keys) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, "$stage/$key", "$name/$key")
        }
    } finally { $archive.Dispose() }
    Get-FileHash -Algorithm SHA256 -LiteralPath "$out/$name.zip"
}
