#requires -Version 7.2
# Synthetic only. No process/window enumeration or disk writes.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/instance-resource-metrics.ps1"

function Assert-Check([bool]$Condition, [string]$Label) {
    if (!$Condition) { throw "Failed: $Label" }
}
function Assert-Rejected([scriptblock]$Action, [string]$Message) {
    try { & $Action | Out-Null } catch {
        if ($_.Exception.Message -like "*$Message*") { return }
        throw
    }
    throw "Expected rejection: $Message"
}
function New-Counter($Id, $Parent, $Birth, $Name, $Bytes=100) {
    [pscustomobject]@{
        IDProcess=$Id; CreatingProcessID=$Parent; ElapsedTime=$Birth; Name=$Name
        Timestamp_Sys100NS=134000000000000000L + $index*10000000L
        WorkingSetPrivate=$Bytes; PrivateBytes=60000000; WorkingSet=75000000
        PercentProcessorTime=$index*1000000L
    }
}
function New-Run([int]$Seconds=65, [switch]$Dynamic) {
    $seen = @{}
    $state = @()
    $data = @()
    foreach ($index in 0..$Seconds) {
        $counters = @(
            New-Counter 10 1 100 LumeShell 70000000
            New-Counter 11 10 110 'LumeTaskbarCore#2' 29000000
            New-Counter 18 1 80 Widget
            New-Counter 19 18 140 msedgewebview2 900000000
            New-Counter 20 10 90 msedgewebview2 900000000 # older than apparent parent
            if ($Dynamic) {
                if ($index -in 12..16) { New-Counter 13 12 130 'msedgewebview2#1' 5000000 }
                if ($index -in 12..14) { New-Counter 12 10 120 msedgewebview2 6000000 }
                if ($index -ge 15) { New-Counter 12 18 150 Widget }
                if ($index -eq 30) { New-Counter 16 11 160 Unknown 3000000 }
            }
        )
        $snap = Get-InstanceSample $counters 10 100 $seen $index
        $state += [pscustomobject]@{
            sample=$index; at=$snap.at; members=$snap.members.Count; unresolved=$snap.unresolved
            scenario=if ($Dynamic) { 'launchpad' } else { 'tray' }
            managerShown=0; screens=1; dockShown=1; wallShown=1; islandShown=1; widgetsShown=2; GpuEnginePercent=$null
            launchpadShown=[int]($Dynamic -and $index -in 12..16)
        }
        $data += $snap.members
    }
    [pscustomobject]@{state=$state; data=$data}
}

$index = 0
$root = New-Counter 10 1 100 LumeShell
$child = New-Counter 11 10 120 worker
Assert-Rejected { Get-InstanceSample @($root,$root) 10 100 @{} 0 } 'Duplicate PID'
Assert-Rejected { Get-InstanceSample @($root) 10 99 @{} 0 } 'replaced root'
Assert-Rejected { Get-InstanceSample @($child) 10 100 @{} 0 } 'Missing'
$child.Timestamp_Sys100NS++
Assert-Rejected { Get-InstanceSample @($root,$child) 10 100 @{} 0 } 'mixed ticks'
$detached = Get-InstanceSample @($root,(New-Counter 21 99 125 mpv)) 10 100 @{} 0
Assert-Check ($detached.unresolved -eq 1 -and $detached.members.Count -eq 1) 'detached player requires review'
$gpu = @(
    [pscustomobject]@{Name='pid_100_luid_a'; DedicatedUsage=999; SharedUsage=999}
    [pscustomobject]@{Name='pid_10_luid_a'; DedicatedUsage=5; SharedUsage=0}
    [pscustomobject]@{Name='pid_10_luid_b'; DedicatedUsage=7; SharedUsage=$null}
)
Add-InstanceGpuMemory $detached.members $gpu
Assert-Check ($detached.members[0].GpuDedicated -eq 12 -and $null -eq $detached.members[0].GpuShared) 'GPU adapters, exact PID and missing fields'
$engines = @(
    [pscustomobject]@{Name='pid_10_luid_a_eng_1'; UtilizationPercentage=25}
    [pscustomobject]@{Name='pid_10_luid_a_eng_0'; UtilizationPercentage=32}
    [pscustomobject]@{Name='pid_11_luid_a_eng_1'; UtilizationPercentage=15}
)
$members = @(@{id=10},@{id=11})
Assert-Check ((Get-InstanceGpuBusy $members $engines) -eq 40) 'GPU busiest engine'
Assert-Check ($null -eq (Get-InstanceGpuBusy $members $engines[0..1])) 'missing GPU engine rows'

$x = New-Run 120 -Dynamic
$epoch = [DateTimeOffset]::Parse($x.state[0].at)
$events = @(foreach ($i in 0..9) {
    $request = $epoch.AddSeconds(11+3*$i)
    [pscustomobject]@{action=@('open','close')[$i%2]; requestUtc=$request.ToString('o'); readyUtc=$request.AddMilliseconds(125).ToString('o')}
})
$r = Get-InstanceReport $x.state $x.data launchpad $events
Assert-Check ($r.stableMemory -eq 'below' -and $r.phases.stable.samples -eq 66) 'recovery window'
Assert-Check ($r.phases.action.WorkingSetPrivate.peak -eq 110000000 -and $r.segments.Count -eq 9) 'join, orphan, exit and unknown child'
Assert-Check ($r.totals[15].WorkingSetPrivate -eq 104000000 -and $r.totals[17].WorkingSetPrivate -eq 99000000) 'retained descendant and reused parent'
Assert-Check ($null -eq $r.totals[0].CpuPercent -and $null -eq $r.totals[10].CpuPercent -and
    $null -eq $r.totals[12].CpuPercent -and $null -eq $r.totals[17].CpuPercent -and
    $r.totals[13].CpuPercent -eq 40) 'CPU deltas only on contiguous identical members and phase'
Assert-Check ($null -eq $r.all.GpuShared.peak -and $r.all.GpuShared.count -eq 0) 'optional metrics stay null'
$noActions = Get-InstanceReport $x.state $x.data launchpad
Assert-Check ($noActions.reasons -contains 'incomplete-actions' -and $null -eq $noActions.interactions.open.meanMs) 'missing latency'
$x.state | ForEach-Object { $_.scenario='tray' }
Assert-Check ((Get-InstanceReport $x.state $x.data tray).reasons -contains 'unstable-cohort') 'changing group is not steady'

$events = @(
    [pscustomobject]@{action='open'; requestUtc=$epoch.AddSeconds(11).ToString('o'); readyUtc=$epoch.AddMilliseconds(11125).ToString('o')}
    [pscustomobject]@{action='close'; requestUtc=$epoch.AddSeconds(21).ToString('o'); readyUtc=''}
)
$latency = Get-InteractionReport settings $epoch $events
Assert-Check ($latency.expected -eq 4 -and $latency.attempted -eq 2 -and $latency.open.p95Ms -eq 125 -and
    $latency.close.completed -eq 0 -and $null -eq $latency.close.peakMs) 'settings latency and timeout'
Assert-Rejected { Get-InteractionReport settings $epoch ($events+$events) } 'Out-of-order'
Assert-Check ((Get-InteractionReport dock $epoch @()).expected -eq 10) 'hover and leave schedule'

$x = New-Run
$x.data[0].WorkingSetPrivate = 71000000
$x.data[3].WorkingSetPrivate = 30000000
$r = Get-InstanceReport $x.state $x.data tray
Assert-Check ($r.stableMemory -eq 'at-or-above' -and $r.all.WorkingSetPrivate.peak -eq 100000000 -and
    $r.all.WorkingSetPrivate.p95 -eq 99000000) 'strict decimal limit and synchronous peak'
$x.data[0].WorkingSetPrivate = $null
$x.data[1].Cpu100ns = $null
$r = Get-InstanceReport $x.state $x.data tray
Assert-Check ($r.stableMemory -eq 'inconclusive' -and $r.all.WorkingSetPrivate.count -eq 65 -and
    $null -eq $r.totals[0].WorkingSetPrivate -and $null -eq $r.totals[1].CpuPercent) 'missing is not zero'
Assert-Rejected { Get-InstanceReport $x.state ($x.data+$x.data[0]) tray } 'duplicate members'
Assert-Rejected { Get-InstanceReport $x.state $x.data[1..131] tray } 'Incomplete'
$x.data[0].at = $x.state[1].at
Assert-Rejected { Get-InstanceReport $x.state $x.data tray } 'Time or member mismatch'
$x.state[1].at = $x.state[0].at
$x.data[0].at = $x.state[0].at
Assert-Rejected { Get-InstanceReport $x.state $x.data tray } 'Stale timestamp'
'PASS instance resource fixtures'
