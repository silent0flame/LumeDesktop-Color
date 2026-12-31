# Offline diagnostics. Never search for another installation, launch a player,
# inspect unrelated processes or change security settings.
param([Parameter(Mandatory)][string]$InstallDir)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $InstallDir).Path
if (!(Test-Path -LiteralPath (Join-Path $root 'verse.exe') -PathType Leaf)) {
    throw 'Specify the extracted directory containing verse.exe.'
}
$runtime = Join-Path $root 'wallpaper-runtime'
if (!(Test-Path -LiteralPath (Join-Path $runtime 'lume-mpv-stream.dll') -PathType Leaf)) {
    throw 'The stream plugin is missing. Extract a fresh copy of verse.'
}
$hashes = [ordered]@{
    'mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    'd3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
}
foreach ($name in $hashes.Keys) {
    $path = Join-Path $runtime $name
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Optional player unavailable ($name missing). See OPTIONAL-RUNTIMES.txt."
    }
    $hash = Get-FileHash -LiteralPath $path -Algorithm SHA256
    if ($hash.Hash -ne $hashes[$name]) { throw "Unexpected SHA-256 for $name" }
    Write-Output $hash
}
