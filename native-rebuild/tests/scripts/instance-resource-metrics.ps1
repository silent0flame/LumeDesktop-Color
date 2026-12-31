#requires -Version 7.2
# Pure transforms shared by the live sampler, archived CSV replay and fixture tests.
Set-StrictMode -Version Latest

function Get-InstanceSample($Counters, [int]$RootId, [long]$StartFileTime, $Seen, [int]$Index) {
    $byId = @{}
    foreach ($row in $Counters) {
        $id = [int]$row.IDProcess
        if (!$id) { continue } # Idle and _Total
        if ($byId.ContainsKey($id)) { throw "Duplicate PID at sample $Index" }
        $byId[$id] = $row
    }
    $root = $byId[$RootId]
    if (!$root -or $root.ElapsedTime -ne $StartFileTime -or !$root.Timestamp_Sys100NS) {
        throw "Missing or replaced root at sample $Index"
    }
    $tick = [long]$root.Timestamp_Sys100NS
    $at = [datetime]::FromFileTimeUtc($tick).ToString('o')
    $ids = @{ $RootId = $true }
    # Only a previously observed identity can survive the loss of its parent.
    do {
        $before = $ids.Count
        foreach ($id in $byId.Keys) {
            if ($ids.ContainsKey($id)) { continue }
            $row = $byId[$id]
            $parent = [int]$row.CreatingProcessID
            if ($Seen.ContainsKey("$id/$($row.ElapsedTime)") -or
                ($ids.ContainsKey($parent) -and (!$row.ElapsedTime -or $row.ElapsedTime -ge $byId[$parent].ElapsedTime))) {
                $ids[$id] = $true
            }
        }
    } while ($before -ne $ids.Count)

    $unresolved = 0
    foreach ($id in $byId.Keys) {
        if ($ids.ContainsKey($id)) { continue }
        $row = $byId[$id]
        if ($row.ElapsedTime -lt $StartFileTime) { continue }
        # No command lines or profiles. Flag plausible detached helpers for review.
        $parent = $byId[[int]$row.CreatingProcessID]
        if ($row.Name -match '^(Lume(IconHost|Music(Provider)?Host|TaskbarCore|MinimizeHost\d+)|mpv)(#\d+)?$' -or
            ($row.Name -like 'msedgewebview2*' -and (!$parent -or $parent.ElapsedTime -gt $row.ElapsedTime))) {
            $unresolved++
        }
    }
    $members = foreach ($id in ($ids.Keys | Sort-Object)) {
        $row = $byId[$id]
        if (!$row.ElapsedTime -or $row.Timestamp_Sys100NS -ne $tick) { throw "Invalid identity or mixed ticks at sample $Index" }
        $key = "$id/$($row.ElapsedTime)"
        if (!$Seen.ContainsKey($key)) { $Seen[$key] = "P$($Seen.Count + 1)" }
        $role = if ($id -eq $RootId) { 'shell' } else {
            switch -Regex ($row.Name -replace '#\d+$','') {
                '^LumeTaskbarCore$' { 'taskbar' }
                '^LumeIconHost$' { 'icons' }
                '^LumeMusic(Provider)?Host$' { 'music' }
                '^LumeMinimizeHost\d+$' { 'minimize' }
                '^mpv$' { 'wallpaper' }
                '^msedgewebview2$' { 'webview' }
                default { 'other' } # Unknown descendants still contribute.
            }
        }
        [pscustomobject]@{
            id=$id; sample=$Index; at=$at; instance=$Seen[$key]; role=$role
            started=[datetime]::FromFileTimeUtc($row.ElapsedTime).ToString('o')
            WorkingSetPrivate=$row.WorkingSetPrivate; PrivateBytes=$row.PrivateBytes; WorkingSet=$row.WorkingSet
            Cpu100ns=$row.PercentProcessorTime; GpuDedicated=$null; GpuShared=$null
        }
    }
    [pscustomobject]@{tick=$tick; at=$at; members=@($members); unresolved=$unresolved}
}

function Add-InstanceGpuMemory($Members, $GpuRows) {
    foreach ($member in $Members) {
        $rows = @($GpuRows | Where-Object { $_.Name -match "^pid_$($member.id)_" })
        if (!$rows.Count -or @($rows.Name | Sort-Object -Unique).Count -ne $rows.Count) { continue }
        foreach ($field in 'Dedicated','Shared') {
            $values = $rows."$($field)Usage"
            if ($null -notin $values) { $member."Gpu$field" = ($values | Measure-Object -Sum).Sum }
        }
    }
}

function Get-InstanceGpuBusy($Members, $EngineRows) {
    # As in measure-clock-resources, combine clients of the SAME physical engine.
    $engines = @{}
    $names = @{}
    foreach ($member in $Members) {
        $found = $false
        foreach ($row in $EngineRows) {
            if ($row.Name -notmatch "^pid_$($member.id)_(.+)$") { continue }
            $engine = $Matches[1]
            if ($names.ContainsKey($row.Name) -or $null -eq $row.UtilizationPercentage) { return $null }
            $names[$row.Name] = $true
            $found = $true
            $engines[$engine] += [long]$row.UtilizationPercentage
        }
        if (!$found) { return $null }
    }
    ($engines.Values | Measure-Object -Maximum).Maximum
}

function Get-InstancePhase([string]$Scenario, [double]$Seconds) {
    if ($Scenario -eq 'tray') { return 'stable' }
    if ($Seconds -lt 10) { return 'idle' }
    if ($Seconds -lt 40) { return 'action' }
    if ($Seconds -lt 55) { return 'cooldown' }
    return 'stable'
}

function Get-InstanceStats($Rows) {
    $result = [ordered]@{samples=$Rows.Count}
    foreach ($field in 'WorkingSetPrivate','PrivateBytes','WorkingSet','CpuPercent','GpuDedicated','GpuShared','GpuEnginePercent') {
        $values = @($Rows.$field | Where-Object { $null -ne $_ } | Sort-Object)
        $n = $values.Count
        $result[$field] = [ordered]@{
            count=$n
            mean=if ($n) { ($values | Measure-Object -Average).Average }
            p95=if ($n) { $values[[math]::Ceiling(0.95*$n)-1] }
            peak=if ($n) { $values[-1] }
        }
    }
    $result
}

# The isolated driver, not this sampler, observes UI readiness. Keep failed
# attempts and absent observations distinct from zero-latency completions.
function Get-InteractionReport($Scenario, $First, $Events) {
    if ($Scenario -eq 'tray') { return $null }
    $actions = if ($Scenario -eq 'dock') { 'hover','leave' } else { 'open','close' }
    $cycles = if ($Scenario -eq 'settings') { 2 } else { 5 }
    $latencies = @{}
    foreach ($name in $actions) { $latencies[$name] = [Collections.Generic.List[double]]::new() }
    $last = $First
    for ($i=0; $i -lt $Events.Count; $i++) {
        $event = $Events[$i]
        $start = [DateTimeOffset]::Parse($event.requestUtc)
        $offset = ($start-$First).TotalSeconds
        if ($event.action -ne $actions[$i%2] -or $offset -lt 10 -or $offset -ge 40 -or $start -le $last -or
            $i -ge 2*$cycles) { throw "Out-of-order or out-of-window action $i" }
        $last = $start
        if (!$event.readyUtc) { continue }
        $last = [DateTimeOffset]::Parse($event.readyUtc)
        if ($last -lt $start -or ($last-$First).TotalSeconds -ge 55) { throw "Invalid completion $i" }
        $latencies[$event.action].Add(($last-$start).TotalMilliseconds)
    }
    $results = [ordered]@{expected=2*$cycles; attempted=$Events.Count; completed=0}
    foreach ($name in $actions) {
        $times = @($latencies[$name] | Sort-Object)
        $results.completed += $times.Count
        $results[$name] = @{
            completed=$times.Count
            meanMs=if ($times.Count) { ($times | Measure-Object -Average).Average }
            p95Ms=if ($times.Count) { $times[[math]::Ceiling(.95*$times.Count)-1] }
            peakMs=if ($times.Count) { $times[-1] }
        }
    }
    $results
}

function Get-InstanceReport($State, $Processes, [ValidateSet('tray','settings','dock','launchpad')][string]$Scenario, $Events=@()) {
    $parts = $Processes | Group-Object sample -AsHashTable -AsString
    if (!$State.Count -or $parts.Count -ne $State.Count) { throw 'Missing or extra sample' }
    $legacy = !$State[0].PSObject.Properties['members']
    $previous = @{}
    $segment = 0
    $gaps = [Collections.Generic.List[double]]::new()
    $root = $null
    $totals = @(for ($i=0; $i -lt $State.Count; $i++) {
        $s = $State[$i]
        if (!$legacy -and $s.scenario -ne $Scenario) { throw "Mixed scenarios at $i" }
        $rows = $parts["$i"]
        if ($s.sample -ne "$i" -or !$rows -or @($rows.instance | Sort-Object -Unique).Count -ne $rows.Count -or
            (!$legacy -and $rows.Count -ne $s.members)) { throw "Incomplete or duplicate members at $i" }
        $time = [DateTimeOffset]::Parse($s.at)
        if (!$i) { $first = $time }
        else {
            $gap = ($time-$last).TotalSeconds
            if ($gap -le 0) { throw "Stale timestamp at $i" }
            $gaps.Add($gap)
        }
        $seconds = ($time-$first).TotalSeconds
        $phase = Get-InstancePhase $Scenario $seconds
        $shell = @($rows | Where-Object role -eq shell)
        if ($shell.Count -ne 1) { throw "Missing or ambiguous shell at $i" }
        $identity = "$($shell[0].instance)/$($shell[0].started)"
        if ($i -and $identity -ne $root) { throw "Root changed at $i" }
        $root = $identity
        $cohort = ($rows | ForEach-Object { "$($_.instance)/$($_.started)/$($_.role)" } | Sort-Object) -join ','
        $changed = !$i -or $cohort -ne $lastCohort
        if ($legacy -and $i -and $changed) { throw 'Archived fixed cohort changed' }
        if ($changed -or $phase -ne $lastPhase) { $segment++ }

        $sum = [ordered]@{sample=$i; at=$s.at; seconds=$seconds; phase=$phase; segment=$segment
            roles=($rows.role | Sort-Object) -join ','; members=$rows.Count}
        $current = @{}
        foreach ($row in $rows) {
            if ($row.at -ne $s.at -or !$row.instance -or !$row.started -or !$row.role -or $row.role -eq 'total') {
                throw "Time or member mismatch at $i"
            }
            if (!$legacy -and "$($row.Cpu100ns)" -match '^\d+$') { $current[$row.instance] = [long]$row.Cpu100ns }
        }
        foreach ($field in 'WorkingSetPrivate','PrivateBytes','WorkingSet','GpuDedicated','GpuShared') {
            $sum[$field] = $null
            if ($legacy -and $field -like 'Gpu*') { continue }
            $value = 0L
            foreach ($row in $rows) {
                if ("$($row.$field)" -notmatch '^\d+$') { $value = $null; break }
                $value += [long]$row.$field
            }
            $sum[$field] = $value
        }
        $sum.GpuEnginePercent = if (!$legacy -and "$($s.GpuEnginePercent)" -match '^\d+$') { [long]$s.GpuEnginePercent }
        $sum.CpuPercent = $null
        if (!$changed -and $phase -eq $lastPhase -and $previous.Count -eq $rows.Count -and $current.Count -eq $rows.Count) {
            $delta = 0L
            foreach ($key in $current.Keys) {
                if ($current[$key] -lt $previous[$key]) { $delta = $null; break }
                $delta += $current[$key] - $previous[$key]
            }
            if ($null -ne $delta) { $sum.CpuPercent = 100.0*$delta/($time-$last).Ticks }
        }
        $previous = $current
        $lastCohort = $cohort
        $last = $time
        $lastPhase = $phase
        [pscustomobject]$sum
    })
    $phases = [ordered]@{}
    foreach ($group in ($totals | Group-Object phase)) { $phases[$group.Name] = Get-InstanceStats $group.Group }
    $segments = @(foreach ($group in ($totals | Group-Object segment)) {
        $start = $group.Group[0]
        [pscustomobject]@{segment=$start.segment; phase=$start.phase; from=$start.sample; to=$group.Group[-1].sample
            roles=$start.roles; stats=Get-InstanceStats $group.Group}
    })
    $stable = @($totals | Where-Object phase -eq stable)
    $reasons = [Collections.Generic.List[string]]::new()
    $interactions = Get-InteractionReport $Scenario $first $Events
    if ($interactions -and $interactions.completed -ne $interactions.expected) { $reasons.Add('incomplete-actions') }
    if ($stable.Count -lt 61 -or ($stable[-1].seconds-$stable[0].seconds) -lt 60) { $reasons.Add('short-stable') }
    if (@($segments | Where-Object phase -eq stable).Count -ne 1) { $reasons.Add('unstable-cohort') }
    if (@($totals | Where-Object { $null -in @($_.WorkingSetPrivate,$_.PrivateBytes,$_.WorkingSet) }).Count) {
        $reasons.Add('missing-memory')
    }
    if (!$legacy -and @($State | Where-Object { $_.unresolved -ne '0' }).Count) { $reasons.Add('check-detached') }
    if ($Scenario -in 'launchpad','settings') {
        $visible = if ($Scenario -eq 'settings') { 'managerShown' } else { 'launchpadShown' }
        if (!@($totals | Where-Object { $_.phase -eq 'action' -and $State[$_.sample].$visible -gt 0 }).Count) {
            $reasons.Add('action-not-observed')
        }
    }
    foreach ($sample in $stable) {
        $s = $State[$sample.sample]
        if ($sample.roles -notmatch '(^|,)taskbar(,|$)' -or $s.managerShown -ne '0' -or $s.screens -ne '1' -or
            $s.wallShown -ne '1' -or $s.dockShown -ne '1' -or $s.islandShown -ne '1' -or $s.widgetsShown -ne '2' -or
            (!$legacy -and $s.launchpadShown -ne '0')) { $reasons.Add('check-tray-state'); break }
    }
    $spacing = $gaps | Measure-Object -Minimum -Maximum -Average
    if ($gaps.Count -and $spacing.Maximum -gt 2) { $reasons.Add('sampling-gap') }
    $status = if ($reasons.Count) { 'inconclusive' }
              elseif ($phases.stable.WorkingSetPrivate.peak -lt 100000000) { 'below' }
              else { 'at-or-above' }
    [pscustomobject]@{
        scenario=$Scenario; seconds=$totals[-1].seconds; samples=$totals.Count
        gapSeconds=@{min=$spacing.Minimum; mean=$spacing.Average; max=$spacing.Maximum}
        stableMemory=$status; reasons=$reasons; all=Get-InstanceStats $totals
        phases=$phases; segments=$segments; totals=$totals
        interactions=$interactions
    }
}
