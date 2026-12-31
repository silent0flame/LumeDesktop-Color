#requires -Version 7.2
# No implicit process discovery. See instance-resources.md for isolation and the action schedule.
[CmdletBinding(DefaultParameterSetName='Replay')]
param(
    [Parameter(Mandatory, ParameterSetName='Replay')][string]$Prefix,
    [Parameter(Mandatory, ParameterSetName='Live')][ValidateRange(1,2147483647)][int]$RootId,
    [Parameter(Mandatory, ParameterSetName='Live')][ValidateRange(1,[long]::MaxValue)][long]$StartFileTime,
    [Parameter(Mandatory, ParameterSetName='Live')][ValidatePattern('^[a-zA-Z0-9_-]{1,64}$')][string]$Run,
    [Parameter(Mandatory, ParameterSetName='Live')][ValidateSet('tray','launchpad','settings','dock')][string]$Scenario,
    [Parameter(ParameterSetName='Live')][switch]$Gpu
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/instance-resource-metrics.ps1"

function Read-InstanceActions {
    if ($Scenario -ne 'tray' -and (Test-Path -LiteralPath "$Prefix-actions.csv")) {
        Import-Csv -LiteralPath "$Prefix-actions.csv"
    }
}

if ($PSCmdlet.ParameterSetName -eq 'Replay') {
    $state = @(Import-Csv -LiteralPath "$Prefix-state.csv")
    $processes = @(Import-Csv -LiteralPath "$Prefix-process.csv")
    $scenario = if ($state.Count -and $state[0].PSObject.Properties['scenario']) { $state[0].scenario } else { 'tray' }
    Get-InstanceReport $state $processes $scenario @(Read-InstanceActions)
    return
}

if (!$IsWindows) { throw 'Live sampling requires Windows' }
$artifacts = [IO.Path]::GetFullPath("$PSScriptRoot/../../../build-artifacts")
$root = Get-Process -Id $RootId
if ($root.StartTime.ToFileTimeUtc() -ne $StartFileTime -or $root.ProcessName -ne 'LumeShell' -or
    !$root.Path -or !$root.Path.StartsWith("$artifacts\",[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Expected the exact isolated LumeShell build in this worktree'
}
# Inspect only window classes owned by this process on the sampler desktop.
if (!('InstanceBenchmark.Surfaces' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
namespace InstanceBenchmark {
    public static class Surfaces {
        delegate bool Visitor(IntPtr hwnd, IntPtr data);
        [DllImport("user32")] static extern bool EnumWindows(Visitor visit, IntPtr data);
        [DllImport("user32")] static extern bool EnumChildWindows(IntPtr parent, Visitor visit, IntPtr data);
        [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
        [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int size);
        [DllImport("user32")] static extern bool IsWindowVisible(IntPtr hwnd);
        [DllImport("user32")] static extern bool IsIconic(IntPtr hwnd);
        [DllImport("user32")] static extern int GetSystemMetrics(int id);
        public static int[] Read(uint pid) {
            var counts = new int[7];
            counts[6] = GetSystemMetrics(80);
            Visitor count = (hwnd, data) => {
                uint owner;
                GetWindowThreadProcessId(hwnd, out owner);
                if (owner != pid || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return true;
                var name = new StringBuilder(256);
                GetClassName(hwnd, name, name.Capacity);
                switch (name.ToString()) {
                    case "LumeOriginalPageWindow": counts[0]++; break;
                    case "LumeNativeDesktopDock": counts[1]++; break;
                    case "silent0flame.verse.WallpaperHost": counts[2]++; break;
                    case "LumeWindowsDynamicIsland": counts[3]++; break;
                    case "LumeNativeDesktopClock": case "LumeNativeDesktopCalendar":
                    case "LumeNativeDesktopWidget": counts[4]++; break;
                    case "LumeDockLaunchpad": counts[5]++; break;
                }
                return true;
            };
            if (!EnumWindows((hwnd, data) => {
                count(hwnd, data);
                EnumChildWindows(hwnd, count, data);
                return true;
            }, IntPtr.Zero)) throw new Exception("Window enumeration failed");
            return counts;
        }
    }
}
'@
}
$folder = Join-Path $artifacts "instance-benchmark/$Run"
$null = New-Item -ItemType Directory -Path $folder
$prefix = Join-Path $folder capture
$seen = @{}
$state = [Collections.Generic.List[object]]::new()
$processes = [Collections.Generic.List[object]]::new()
$duration = if ($Scenario -eq 'tray') { 65 } else { 120 }
$clock = [Diagnostics.Stopwatch]::StartNew()
do {
    $i = $state.Count
    $delay = $i*1000 - $clock.ElapsedMilliseconds
    if ($delay -gt 0) { Start-Sleep -Milliseconds $delay }
    if ($clock.Elapsed.TotalSeconds -gt $duration+10) { throw 'Provider timeout or no progress' }
    $raw = Get-CimInstance Win32_PerfRawData_PerfProc_Process -Property IDProcess,CreatingProcessID,Name,ElapsedTime,
        WorkingSetPrivate,PrivateBytes,WorkingSet,Timestamp_Sys100NS,PercentProcessorTime
    $snap = Get-InstanceSample $raw $RootId $StartFileTime $seen $i
    if (!$i) {
        $first = $snap.tick
        Set-Content -LiteralPath "$folder/start.txt" -Value $snap.at
    } elseif ($snap.tick -le $last) { throw 'Stale provider timestamp' }
    $last = $snap.tick
    $elapsed = ($last-$first)/1e7
    $w = [InstanceBenchmark.Surfaces]::Read($RootId)
    $gpuStatus = 'disabled'
    $busy = $null
    if ($Gpu) {
        $filter = ($snap.members | ForEach-Object { "Name LIKE 'pid_$($_.id)[_]%'" }) -join ' OR '
        try {
            $rows = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory -Filter $filter -Property Name,DedicatedUsage,SharedUsage)
            $gpuStatus = 'queried'
        } catch { $rows = @(); $gpuStatus = 'unavailable' }
        try {
            $engines = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine -Filter $filter -Property Name,UtilizationPercentage)
        } catch { $engines = @(); $gpuStatus += '/engine-unavailable' }
        # The GPU provider only keys by PID. Discard counters if the process has gone or changed.
        $verified = 0
        foreach ($member in $snap.members) {
            try { $created = (Get-Process -Id $member.id).StartTime.ToFileTimeUtc() } catch { continue }
            if ($created -eq [DateTimeOffset]::Parse($member.started).ToFileTime()) {
                $verified++
                Add-InstanceGpuMemory @($member) $rows
            }
        }
        if ($verified -eq $snap.members.Count) { $busy = Get-InstanceGpuBusy $snap.members $engines }
    }
    if ($root.HasExited) { throw 'Root exited during sampling' }
    foreach ($member in $snap.members) { $processes.Add(($member | Select-Object -Property * -ExcludeProperty id)) }
    $state.Add([pscustomobject]@{
        sample=$i; at=$snap.at; scenario=$Scenario; members=$snap.members.Count; unresolved=$snap.unresolved
        managerShown=$w[0]; dockShown=$w[1]; wallShown=$w[2]; islandShown=$w[3]
        widgetsShown=$w[4]; launchpadShown=$w[5]; screens=$w[6]; gpu=$gpuStatus; GpuEnginePercent=$busy
    })
} while ($elapsed -lt $duration)
$state | Export-Csv -LiteralPath "$prefix-state.csv"
$processes | Export-Csv -LiteralPath "$prefix-process.csv"
$result = Get-InstanceReport $state $processes $Scenario @(Read-InstanceActions)
$result.totals | Export-Csv -LiteralPath "$prefix-totals.csv"
$result | Select-Object -Property * -ExcludeProperty totals | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath "$prefix-summary.json"
$result
