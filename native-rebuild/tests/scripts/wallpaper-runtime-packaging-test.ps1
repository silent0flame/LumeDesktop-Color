# Offline. Optional real inputs are only read, hashed and copied; no imported
# code runs. No client, certificate provider or AppX service is invoked.
param(
    [string]$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path,
    [string]$CMakePath = 'cmake',
    [string]$MpvArchive,
    [string]$TaskbarSource
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Check([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}
function Expect-Rejection([scriptblock]$Action, [string]$Reason) {
    try { & $Action | Out-Null }
    catch {
        if ($_.Exception.Message -match $Reason) { return }
        throw
    }
    throw "Expected failure: $Reason"
}
function Check-StageRejection([string]$Reason) {
    $ErrorActionPreference = 'Continue'
    $output = & $CMakePath @argsList 2>&1
    if ($LASTEXITCODE -eq 0 -or ($output -join ' ') -notmatch $Reason) {
        throw "Did not reject contaminated stage: $output"
    }
}
$src = Join-Path $RepositoryRoot 'native-rebuild'
$vendor = Join-Path $src 'vendor\taskbar-runtime'
Check (@(Get-ChildItem -LiteralPath $vendor -Recurse -File |
    Where-Object Extension -in '.exe','.dll','.appx','.pri','.jpeg','.ico','.docx').Count -eq 0) 'External taskbar files in source'
$stage = Join-Path $src 'cmake\StageTaskbar.cmake'
$installer = Get-Content -LiteralPath (Join-Path $src 'packaging\LumeSetup.iss') -Raw
Check ($installer -notmatch '(?im)^Source: .*\\(taskbar-runtime\\|mpv\.exe|d3dcompiler_43\.dll)') 'Installer permits external runtime'
Check ($installer.StartsWith('#error Legacy installer disabled')) 'Retired installer must fail closed'
foreach ($name in 'pack.ps1','package-original-pages.ps1') {
    $legacy = Get-Content -LiteralPath (Join-Path $PSScriptRoot $name) -Raw
    Check ($legacy -match "throw 'Legacy installer packaging is disabled" -and
           $legacy -notmatch 'IncludeWallpaperValidationRuntime|New-LumeSignedTaskbarPayload') 'Retired runtime path enabled'
}
$area = Join-Path $RepositoryRoot 'build-artifacts'
$root = Join-Path $area ('runtime-test-' + [guid]::NewGuid().ToString('N'))
$client = Join-Path $root 'verse offline'
$inputDir = Join-Path $root 'fixtures'
$player = Join-Path $client 'wallpaper-runtime'
$core = Join-Path $client 'taskbar-runtime'
$scriptPath = Join-Path $client 'Import-Runtime.ps1'
$plugin = Join-Path $inputDir 'lume-mpv-stream.dll'
$exe = Join-Path $player 'mpv.exe'
$dll = Join-Path $player 'd3dcompiler_43.dll'
[void][IO.Directory]::CreateDirectory($inputDir)
try {
    [IO.File]::WriteAllText($plugin, 'inert plugin marker')
    [IO.File]::WriteAllText((Join-Path $inputDir 'LumeTaskbarCore.exe'), 'must never be copied')
    $argsList = @("-DTASKBAR_SOURCE=$inputDir","-DTASKBAR_DESTINATION=$core","-DSTREAM_PLUGIN=$plugin",'-P',$stage)
    & $CMakePath @argsList
    Check ($LASTEXITCODE -eq 0) 'Staging failed'
    Check ((Get-ChildItem -LiteralPath $client -Recurse -File).Count -eq 3 -and
           !(Test-Path -LiteralPath $core) -and [IO.File]::Exists($scriptPath) -and
           [IO.File]::Exists((Join-Path $client 'OPTIONAL-RUNTIMES.txt')) -and
           [IO.File]::ReadAllText((Join-Path $player 'lume-mpv-stream.dll')) -eq 'inert plugin marker') 'Unexpected inventory'
    [IO.File]::WriteAllText((Join-Path $client 'verse.exe'), 'inert client marker')
    $audit = Join-Path $PSScriptRoot 'audit-wallpaper-validation-runtime.ps1'
    Expect-Rejection { & $audit -InstallDirectory $client } 'Optional player unavailable'
    $bad = Join-Path $inputDir 'invalid.7z'
    [IO.File]::WriteAllText($bad, 'invalid')
    [IO.File]::WriteAllText((Join-Path $inputDir 'SHA256SUMS.txt'), 'invalid')
    Expect-Rejection { & $scriptPath -MpvArchive $bad } 'Unexpected SHA-256'
    Expect-Rejection { & $scriptPath -TaskbarSource $inputDir } 'Unexpected SHA-256'
    Expect-Rejection { & $scriptPath -TaskbarSource '..\legacy' } 'absolute local path'
    Expect-Rejection { & $scriptPath -TaskbarSource $root } 'outside the source'
    Expect-Rejection { & $scriptPath -MpvArchive ($bad + ':test') } 'absolute local path'
    Check (![IO.File]::Exists($exe) -and ![IO.File]::Exists($dll) -and ![IO.Directory]::Exists($core)) 'Failed verification published a runtime'
    foreach ($path in $exe,$dll) {
        [IO.File]::WriteAllText($path,'keep')
        Check-StageRejection 'Unexpected wallpaper runtime'
        Expect-Rejection { & $scriptPath -MpvArchive $bad } 'Target already exists'
        Check ([IO.File]::ReadAllText($path) -eq 'keep') 'Existing target changed'
        [IO.File]::Delete($path)
    }
    [void][IO.Directory]::CreateDirectory($core)
    Check-StageRejection 'Unexpected taskbar payload'
    Expect-Rejection { & $scriptPath -TaskbarSource $inputDir } 'Target already exists'
    [IO.Directory]::Delete($core)
    $extra = Join-Path $player 'stray.dll'
    [IO.File]::WriteAllText($extra,'keep')
    Expect-Rejection { & $scriptPath -MpvArchive $bad } 'Only the original stream plugin'
    [IO.File]::Delete($extra)
    $link = Join-Path $root 'linked'
    New-Item -ItemType Junction -Path $link -Target $inputDir | Out-Null
    try {
        Expect-Rejection { & $scriptPath -MpvArchive (Join-Path $link 'invalid.7z') } 'reparse point'
        Expect-Rejection { & $scriptPath -TaskbarSource $link } 'reparse point'
    } finally { [IO.Directory]::Delete($link) }
    $redirected = Join-Path $root 'redirected'
    [void][IO.Directory]::CreateDirectory($redirected)
    [IO.File]::Copy($scriptPath,(Join-Path $redirected 'Import-Runtime.ps1'))
    [IO.File]::Copy((Join-Path $client 'OPTIONAL-RUNTIMES.txt'),(Join-Path $redirected 'OPTIONAL-RUNTIMES.txt'))
    [IO.File]::WriteAllText((Join-Path $redirected 'verse.exe'), 'inert client marker')
    $link = Join-Path $redirected 'wallpaper-runtime'
    New-Item -ItemType Junction -Path $link -Target $inputDir | Out-Null
    try {
        Expect-Rejection { & (Join-Path $redirected 'Import-Runtime.ps1') -MpvArchive $bad } 'reparse point'
    } finally { [IO.Directory]::Delete($link) }
    if ($MpvArchive) {
        $archiveLock = [IO.File]::OpenRead($MpvArchive)
        try { & $scriptPath -MpvArchive $MpvArchive } finally { $archiveLock.Dispose() }
        Check ((Get-FileHash -LiteralPath $exe).Hash -eq '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5' -and
               (Get-FileHash -LiteralPath $dll).Hash -eq '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345' -and
               (Get-ChildItem -LiteralPath $player -Force).Count -eq 3) 'Incorrect player import'
        Expect-Rejection { & $scriptPath -MpvArchive $MpvArchive } 'Target already exists'
        Check (@(& $audit -InstallDirectory $client).Count -eq 2) 'Expected a static hash audit of both files'
    }
    if ($TaskbarSource) {
        [IO.File]::Copy((Join-Path $TaskbarSource 'SHA256SUMS.txt'), (Join-Path $inputDir 'SHA256SUMS.txt'), $true)
        [void][IO.Directory]::CreateDirectory((Join-Path $inputDir 'x64'))
        [IO.File]::WriteAllText((Join-Path $inputDir 'x64\ProgramLog.dll'), 'tampered')
        Expect-Rejection { & $scriptPath -TaskbarSource $inputDir } 'Unexpected SHA-256 .*ProgramLog.dll'
        $coreLock = [IO.File]::OpenRead((Join-Path $TaskbarSource 'x64\LumeTaskbarCore.exe'))
        try { & $scriptPath -TaskbarSource $TaskbarSource } finally { $coreLock.Dispose() }
        Check ((Get-ChildItem -LiteralPath $core -Recurse -File).Count -eq 25 -and
               !(Test-Path -LiteralPath (Join-Path $core 'arm64'))) 'Incorrect x64 taskbar import'
        Expect-Rejection { & $scriptPath -TaskbarSource $TaskbarSource } 'Target already exists'
    }
    Check (@(Get-ChildItem -LiteralPath $client -Force -Filter '.runtime-*').Count -eq 0) 'Leaked staging directory'
    Write-Output "PASS: offline import guards, staging and source exclusions. Player fixture=$([bool]$MpvArchive), taskbar fixture=$([bool]$TaskbarSource)"
} finally {
    $resolved = (Resolve-Path -LiteralPath $root).Path
    if ([IO.Path]::GetDirectoryName($resolved) -eq (Resolve-Path -LiteralPath $area).Path -and
        [IO.Path]::GetFileName($resolved) -match '^runtime-test-[a-f0-9]{32}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
