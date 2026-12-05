function Get-CoopTravelScopes {
    param([string] $Log)
    $Loads = [regex]::Matches($Log, '(?m)^COOP-003 rendered LAN phase=loaded map=([a-z0-9_-]+) ')
    $Scopes = for ($Index = 0; $Index -lt $Loads.Count; ++$Index) {
        $Start = $Loads[$Index].Index
        $End = if ($Index + 1 -lt $Loads.Count) { $Loads[$Index + 1].Index } else { $Log.Length }
        $Segment = $Log.Substring($Start, $End - $Start)
        $Ready = Get-CoopRenderedReady $Segment $Loads[$Index].Groups[1].Value
        if (!$Ready) { break }
        [pscustomobject] @{ ready = $Ready; log = $Segment }
    }
    $Scopes
}

function Get-CoopTravelReplicaEvents {
    param([string] $Log, $Observer, $Body, [ValidateSet('spawn', 'retire')][string] $Phase)
    $Marker = [regex]::Escape("COOP-003 rendered LAN phase=$Phase owner=$($Observer.profile) epoch=$($Observer.epoch) body=$($Body.body) generation=$($Body.generation)")
    [regex]::Matches($Log, "(?m)^$Marker\r?$")
}

function Get-CoopTravelEvidence {
    param([string] $CoordinatorLog, [string] $TravellerLog, [string] $StayerLog, [string[]] $Maps, [ValidateSet('Reunion', 'Rollback', 'Recovery')][string] $Scenario = 'Reunion')
    $Rollback = $Scenario -eq 'Rollback'
    $Recovery = $Scenario -eq 'Recovery'
    $WorkerCount = if ($Recovery) { 3 } else { 2 }
    $ClientFailure = '(?m)^(?:! )?COOP-003 rendered LAN phase=(?:disconnected|load-failed|connect-failed)\r?$'
    if ($TravellerLog -cmatch $ClientFailure -or $StayerLog -cmatch $ClientFailure) { return }
    $Traveller = @(Get-CoopTravelScopes $TravellerLog)
    $Stayer = @(Get-CoopTravelScopes $StayerLog)
    $Route = if ($Rollback) { @(0, 0) } else { @(0, 1, 0) }
    $Assigned = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=assigned peer=(?<peer>[1-9]\d*) transport=(?<transport>[1-9]\d*) profile=(?<profile>[1-9]\d*) life=(?<life>[1-9]\d*) map=(?<worker>\d+) incarnation=(?<incarnation>[1-9]\d*) lease=(?<lease>[1-9]\d*) epoch=(?<epoch>[1-9]\d*)\r?$')
    $Procs = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=worker-started map=(?<worker>\d+) incarnation=(?<incarnation>[1-9]\d*) pid=(?<pid>[1-9]\d*)\r?$')
    if ($Traveller.Count -ne $Route.Count -or $Stayer.Count -ne 1 -or $Assigned.Count -ne ($Route.Count + 1) -or
        $Procs.Count -ne $WorkerCount -or $Procs[0].Groups['worker'].Value -cne '0' -or $Procs[1].Groups['worker'].Value -cne '1' -or
        @($Procs | ForEach-Object { $_.Groups['pid'].Value } | Sort-Object -Unique).Count -ne $WorkerCount -or
        [regex]::Matches($TravellerLog, '(?m)^COOP-003 rendered LAN phase=loaded ').Count -ne $Route.Count -or
        [regex]::Matches($StayerLog, '(?m)^COOP-003 rendered LAN phase=loaded ').Count -ne 1) { return }
    $A = $Traveller[0].ready
    $B = $Stayer[0].ready
    $Last = $Traveller[-1].ready
    if ($A.profile -eq $B.profile -or $B.map -cne $Maps[0] -or $B.worker -ne 0 -or
        $B.baseline -eq $A.baseline -or $Last.baseline -in @($A.baseline, $B.baseline) -or
        ($A.body -eq $Last.body -and $A.generation -eq $Last.generation)) { return }
    $FirstPeer = $Assigned[0].Groups
    $SecondPeer = $Assigned[1].Groups
    if ($FirstPeer['peer'].Value -ceq $SecondPeer['peer'].Value -or
        $FirstPeer['transport'].Value -ceq $SecondPeer['transport'].Value) { return }
    $Scopes = @($Traveller[0], $Stayer[0]) + @($Traveller | Select-Object -Skip 1)
    $Workers = @($Procs | ForEach-Object {
        [ordered] @{ map = [uint32] $_.Groups['worker'].Value; incarnation = [uint64] $_.Groups['incarnation'].Value; pid = [uint64] $_.Groups['pid'].Value }
    })
    if ($Recovery -and ($Workers[2].map -ne 1 -or $Workers[2].incarnation -ne $Workers[1].incarnation + 1)) { return }
    for ($Index = 0; $Index -lt $Scopes.Count; ++$Index) {
        $Ready = $Scopes[$Index].ready
        $Peer = $Assigned[$Index].Groups
        $Binding = $(if ($Index -eq 1) { $Assigned[1] } else { $Assigned[0] }).Groups
        $MapIndex = if ($Index -le 1) { 0 } else { $Route[$Index - 1] }
        $WorkerIndex = if ($Recovery -and $MapIndex -eq 1) { 2 } else { $MapIndex }
        if ($Ready.worker -ne $MapIndex -or $Ready.map -cne $Maps[$MapIndex] -or
            $Ready.incarnation -ne $Workers[$WorkerIndex].incarnation -or
            $Ready.world -ne $A.world -or $Ready.worldEpoch -ne $A.worldEpoch) { return }
        foreach ($Field in @('profile', 'worker', 'incarnation', 'lease', 'epoch')) {
            if ($Ready[$Field] -ne [uint64] $Peer[$Field].Value) { return }
        }
        foreach ($Field in @('peer', 'transport', 'life')) {
            if ($Binding[$Field].Value -cne $Peer[$Field].Value) { return }
            $Ready[$Field] = [uint64] $Peer[$Field].Value
        }
        if ($Index -ge 2) {
            $Previous = $Traveller[$Index - 2].ready
            if ($Ready.lease -le $Previous.lease -or $Ready.epoch -le $Previous.epoch) { return }
        }
    }

    $Requests = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=portal-requested source=(\d+) destination=(\d+) arrival=([1-9]\d*) profile=([1-9]\d*)\r?$')
    $PreCommit = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=checkpoint-pre-commit profile=([1-9]\d*) life=([1-9]\d*) source=(\d+) incarnation=([1-9]\d*) lease=([1-9]\d*) destination=(\d+) destination_incarnation=([1-9]\d*)\r?$')
    $PostCommit = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=checkpoint-post-commit profile=([1-9]\d*) life=([1-9]\d*) destination=(\d+) incarnation=([1-9]\d*) lease=([1-9]\d*) arrival=([1-9]\d*)\r?$')
    $Replacements = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=worker-replaced map=(\d+) incarnation=([1-9]\d*)\r?$')
    $Stops = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=worker-stop-confirmed map=(\d+) incarnation=([1-9]\d*)\r?$')
    $Failures = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=worker-(?:exchange-failed|exited) map=(\d+)(?: exit=-?\d+)? incarnation=([1-9]\d*)\r?$')
    if ($Requests.Count -ne $(if ($Rollback) { 1 } else { 2 })) { return }
    for ($Index = 0; $Index -lt $Requests.Count; ++$Index) {
        $Request = $Requests[$Index]
        if ($Request.Groups[1].Value -cne [string] $Index -or $Request.Groups[2].Value -cne [string] (1 - $Index) -or
            [uint64] $Request.Groups[4].Value -ne $A.profile -or $Request.Index -le $Assigned[$Index + 1].Index -or
            $Request.Index -ge $Assigned[$Index + 2].Index) { return }
    }
    $Fault = $null
    if ($Rollback -or $Recovery) {
        if ($PreCommit.Count -ne [int] $Rollback -or $PostCommit.Count -ne [int] $Recovery -or
            $Replacements.Count -ne [int] $Recovery -or $Stops.Count -ne 1 -or $Failures.Count -ne 1) { return }
        $Cut = if ($Rollback) { $PreCommit[0] } else { $PostCommit[0] }
        $Record = $Cut.Groups
        if ($Requests[0].Index -ge $Cut.Index -or $Cut.Index -ge $Failures[0].Index -or
            $Failures[0].Index -ge $Stops[0].Index -or $Stops[0].Index -ge $Assigned[2].Index -or
            [uint64] $Record[1].Value -ne $A.profile -or [uint64] $Record[2].Value -ne $A.life -or
            $Stops[0].Groups[1].Value -cne '1' -or $Failures[0].Groups[1].Value -cne '1' -or
            [uint64] $Stops[0].Groups[2].Value -ne $Workers[1].incarnation -or
            [uint64] $Failures[0].Groups[2].Value -ne $Workers[1].incarnation) { return }
        $Fault = [ordered] @{ destination = 1; incarnation = $Workers[1].incarnation; pid = $Workers[1].pid }
        if ($Rollback) {
            if ($Record[3].Value -cne '0' -or [uint64] $Record[4].Value -ne $A.incarnation -or
                [uint64] $Record[5].Value -ne $A.lease -or $Record[6].Value -cne '1' -or
                [uint64] $Record[7].Value -ne $Workers[1].incarnation) { return }
            $Fault.stage = 'pre-commit'
            $Fault.fencedLease = $A.lease
        }
        else {
            $Replacement = $Replacements[0]
            $Target = $Traveller[1].ready
            $CommittedLease = [uint64] $Record[5].Value
            if ($Record[3].Value -cne '1' -or [uint64] $Record[4].Value -ne $Workers[1].incarnation -or
                $CommittedLease -le $A.lease -or $CommittedLease -ge $Target.lease -or
                $Record[6].Value -cne $Requests[0].Groups[3].Value -or $Replacement.Groups[1].Value -cne '1' -or
                [uint64] $Replacement.Groups[2].Value -ne $Target.incarnation -or $Stops[0].Index -ge $Procs[2].Index -or
                $Procs[2].Index -ge $Replacement.Index -or $Replacement.Index -ge $Assigned[2].Index) { return }
            $Fault.stage = 'post-commit'
            $Fault.committedLease = $CommittedLease
            $Fault.arrival = [uint32] $Record[6].Value
            $Fault.replacementIncarnation = $Target.incarnation
            $Fault.replacementPid = $Workers[2].pid
        }
    }
    elseif ($PreCommit.Count -or $PostCommit.Count -or $Stops.Count -or $Failures.Count -or $Replacements.Count) {
        return
    }

    $Retired = @(Get-CoopTravelReplicaEvents $StayerLog $B $A retire)
    $Spawned = @(Get-CoopTravelReplicaEvents $StayerLog $B $Last spawn)
    if ($Retired.Count -ne 1 -or $Spawned.Count -ne 1 -or $Retired[0].Index -ge $Spawned[0].Index) { return }
    $SplitLog = $StayerLog.Substring($Retired[0].Index, $Spawned[0].Index - $Retired[0].Index)
    $ReunionLog = $StayerLog.Substring($Spawned[0].Index)
    $SplitMotion = @(Get-CoopRenderedMotion $SplitLog $B $B)
    $TravellerMotion = @(Get-CoopRenderedMotion $Traveller[-1].log $Last $B)
    $StayerMotion = @(Get-CoopRenderedMotion $ReunionLog $B $Last)
    $ContinuedMotion = @(Get-CoopRenderedMotion $ReunionLog $B $B)
    if (!$TravellerMotion.Count -or !$StayerMotion.Count -or !$ContinuedMotion.Count) { return }
    if (!$Rollback -and (!$SplitMotion.Count -or !@(Get-CoopRenderedMotion $Traveller[1].log $Traveller[1].ready $Traveller[1].ready).Count)) { return }
    [ordered] @{
        traveller = @($Traveller | ForEach-Object { $_.ready })
        stayer = $B
        workers = $Workers
        fault = $Fault
        portals = @($Requests | ForEach-Object {
            [ordered] @{ source = [uint32] $_.Groups[1].Value; destination = [uint32] $_.Groups[2].Value; arrival = [uint32] $_.Groups[3].Value }
        })
        stayerSplitTicks = $SplitMotion
        stayerAfterReturnTicks = $ContinuedMotion
        travellerObservedStayerTicks = $TravellerMotion
        stayerObservedTravellerTicks = $StayerMotion
    }
}

function Get-CoopTravelIpcEvidence {
    param([string] $CoordinatorLog, $Evidence)

    $Records = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=map-ipc\b[^\r\n]*')
    if ($Records.Count -ne $Evidence.workers.Count) { return }
    $ByWorker = @{}
    foreach ($Record in $Records) {
        if ($Record.Value -cnotmatch '^COOP-003 coordinator phase=map-ipc map=(\d+) incarnation=([1-9]\d*) samples=(\d+) total_ns=(\d+) max_ns=(\d+)$') { return }
        $Key = "$($Matches[1]):$($Matches[2])"
        if ($ByWorker.ContainsKey($Key)) { return }
        $ByWorker[$Key] = [ordered] @{ samples = [uint64] $Matches[3]; totalNs = [uint64] $Matches[4]; maxNs = [uint64] $Matches[5] }
    }

    $Assignments = @($Evidence.traveller) + @($Evidence.stayer)
    $Timings = [Collections.Generic.List[object]]::new()
    foreach ($Worker in $Evidence.workers) {
        $Timing = $ByWorker["$($Worker.map):$($Worker.incarnation)"]
        if (!$Timing) { return }
        $Assigned = @($Assignments | Where-Object { $_.worker -eq $Worker.map -and $_.incarnation -eq $Worker.incarnation }).Count -gt 0
        $MeanNs = if ($Timing.samples) { [double] $Timing.totalNs / $Timing.samples }
        if (($Timing.samples -gt 0) -ne $Assigned -or $Timing.maxNs -gt $Timing.totalNs -or
            (!$Timing.samples -and $Timing.totalNs) -or $MeanNs -gt $Timing.maxNs) { return }

        $Timings.Add([ordered] @{
            map = $Worker.map
            incarnation = $Worker.incarnation
            pid = $Worker.pid
            samples = $Timing.samples
            totalNs = $Timing.totalNs
            meanNs = $MeanNs
            maxNs = $Timing.maxNs
        })
    }
    return $Timings
}

function Get-CoopTravelWorkerStartupEvidence {
    param([string] $WorkerLog, $Worker, [string] $Map)

    $Records = [regex]::Matches($WorkerLog, '(?m)^COOP-003 map worker resources:[^\r\n]*')
    if ($Records.Count -ne 1 -or $Records[0].Value -cnotmatch '^COOP-003 map worker resources: map=([a-z0-9_-]+) pid=([1-9][0-9]*) startup_ms=([1-9][0-9]*) working_set_bytes=([1-9][0-9]*) peak_working_set_bytes=([1-9][0-9]*)$' -or
        $Matches[1] -cne $Map -or $Matches[2] -cne [string] $Worker.pid) { return }
    [uint64] $StartupMs = 0
    [uint64] $WorkingSetBytes = 0
    [uint64] $PeakWorkingSetBytes = 0
    if (![uint64]::TryParse($Matches[3], [ref] $StartupMs) -or
        ![uint64]::TryParse($Matches[4], [ref] $WorkingSetBytes) -or
        ![uint64]::TryParse($Matches[5], [ref] $PeakWorkingSetBytes) -or
        $PeakWorkingSetBytes -lt $WorkingSetBytes) { return }
    [ordered] @{
        map = $Worker.map
        incarnation = $Worker.incarnation
        pid = $Worker.pid
        startupMs = $StartupMs
        workingSetBytes = $WorkingSetBytes
        peakWorkingSetBytes = $PeakWorkingSetBytes
    }
}

function New-CoopTravelCoordinatorArguments {
    param([string] $Server, [string[]] $Maps, [uint32[]] $Arrivals, [ValidateSet('Reunion', 'Rollback', 'Recovery')][string] $Scenario = 'Reunion')
    @('--listen', '127.0.0.1', '0', '--run-for-ms', '360000', '--map-version', '1.0')
    switch ($Scenario) {
        'Rollback' { '--checkpoint-rollback' }
        'Recovery' { '--checkpoint-recovery' }
    }
    @('--portal', "$($Maps[0]):exit_to_target:$($Maps[1]):$($Arrivals[0])",
        '--portal', "$($Maps[1]):exit_to_source:$($Maps[0]):$($Arrivals[1])",
        ('"' + $Server + '"'), $Maps[0], $Maps[1])
}

function Invoke-CoopRenderedTravelCheckpoint {
    param([string] $Runtime, [string[]] $Maps, [uint32[]] $Arrivals, [string] $BinaryDirectory, $Config, [ValidateSet('Reunion', 'Rollback', 'Recovery')][string] $Scenario = 'Reunion')
    $Rollback = $Scenario -eq 'Rollback'
    $Recovery = $Scenario -eq 'Recovery'
    $Report.nativeTwoMap.stage = 'rendered two-map LAN checkpoint'
    $Report.runtime = [ordered] @{ stage = 'starting rendered co-op'; processes = @(); timedOut = $false; evidence = $null }
    $Children = @()
    try {
        $Server = Join-Path $BinaryDirectory 'xrServerCLI.exe'
        $Client = Join-Path $BinaryDirectory 'xrEngine.exe'
        $Arguments = New-CoopTravelCoordinatorArguments $Server $Maps $Arrivals -Scenario $Scenario
        $Coordinator = Start-W0Process 'coordinator' (Join-Path $BinaryDirectory 'CoopCoordinator.exe') $Arguments $Runtime -Standalone
        $Children += $Coordinator
        $CoordinatorOutput = Join-Path $Bundle $Coordinator.entry.stdout
        $ReadyLine = '(?m)^COOP-003 coordinator phase=ready port=([1-9]\d{0,4}) workers=2\r?$'
        Wait-W0Evidence 'two-map coordinator readiness' $Config.serverTimeoutSeconds {
            (Get-W0Log $CoordinatorOutput) -cmatch $ReadyLine
        } $Children
        $Port = [int] [regex]::Match((Get-W0Log $CoordinatorOutput), $ReadyLine).Groups[1].Value
        $ReadLog = {
            param($Child)
            $Path = Get-W0EngineLog $Runtime $Child.root
            if ($Path) { Get-W0Log $Path } else { '' }
        }
        foreach ($Name in @('client-a', 'client-b')) {
            $Key = [guid]::NewGuid().ToString('N')
            $Guest = Start-W0Process $Name $Client (New-CoopRenderedClientArguments $Port $Key) $Runtime @('rs_fullscreen 0')
            $Children += $Guest
            Wait-W0Evidence "$Name source baseline and rendered frame" $Config.clientTimeoutSeconds {
                Get-CoopRenderedReady (& $ReadLog $Guest) $Maps[0]
            } $Children
        }
        $First = $Children[1]
        $Second = $Children[2]
        $A = Get-CoopRenderedReady (& $ReadLog $First) $Maps[0]
        $B = Get-CoopRenderedReady (& $ReadLog $Second) $Maps[0]

        Write-Host 'Move A and B on the source away from the portal. The runner checks that both can see each other move.'
        Wait-W0Evidence 'both clients observe source movement' 80 {
            @(Get-CoopRenderedMotion (& $ReadLog $First) $A $B).Count -gt 0 -and
                @(Get-CoopRenderedMotion (& $ReadLog $Second) $B $A).Count -gt 0
        } $Children
        Write-Host 'Walk A into the source portal. Keep both game windows open.'
        if ($Recovery) {
            Write-Host 'The coordinator will stop the first destination worker and reopen the destination on its replacement. Keep A connected.'
        }
        if ($Rollback) {
            Wait-W0Evidence 'client A renders a recovered source assignment' $Config.clientTimeoutSeconds {
                $Scopes = @(Get-CoopTravelScopes (& $ReadLog $First))
                $Scopes.Count -eq 2 -and $Scopes[1].ready.map -ceq $Maps[0]
            } $Children
            Write-Host 'Check that A reappeared near the source portal and B stayed on the source. Move each client so both can see the other move.'
        }
        else {
            Wait-W0Evidence 'client A renders the destination assignment' $Config.clientTimeoutSeconds {
                $Scopes = @(Get-CoopTravelScopes (& $ReadLog $First))
                $Scopes.Count -eq 2 -and $Scopes[1].ready.map -ceq $Maps[1] -and
                    (!$Recovery -or $Scopes[1].ready.incarnation -gt 1)
            } $Children
            Write-Host 'Check A shows the destination and B shows the source. Move each client away from the portals while split.'
            Wait-W0Evidence 'both clients move on separate maps' 80 {
                $Scopes = @(Get-CoopTravelScopes (& $ReadLog $First))
                $SecondLog = & $ReadLog $Second
                $Retired = @(Get-CoopTravelReplicaEvents $SecondLog $B $A retire)
                $Scopes.Count -eq 2 -and $Retired.Count -eq 1 -and
                    @(Get-CoopRenderedMotion $Scopes[1].log $Scopes[1].ready $Scopes[1].ready).Count -gt 0 -and
                    @(Get-CoopRenderedMotion ($SecondLog.Substring($Retired[0].Index)) $B $B).Count -gt 0
            } $Children
            Write-Host 'Walk A into the return portal. Once A is back on the source, move both clients again.'
        }

        Wait-W0Evidence 'same-connection reassignment and mutual movement on the source' 80 {
            Get-CoopTravelEvidence (Get-W0Log $CoordinatorOutput) (& $ReadLog $First) (& $ReadLog $Second) $Maps -Scenario $Scenario
        } $Children
        $TravellerLog = & $ReadLog $First
        $StayerLog = & $ReadLog $Second
        $Evidence = Get-CoopTravelEvidence (Get-W0Log $CoordinatorOutput) $TravellerLog $StayerLog $Maps -Scenario $Scenario
        $ExpectedArrivals = if ($Rollback) { @($Arrivals[0]) } else { $Arrivals }
        if (!$Evidence -or (Compare-Object @($Evidence.portals.arrival) $ExpectedArrivals -SyncWindow 0)) {
            throw 'The recorded travel must use the configured portal arrivals.'
        }
        $Evidence.clientPids = @($First.entry.pid, $Second.entry.pid)
        $Evidence.landmarksObserved = $false
        $Report.runtime.evidence = $Evidence
        if ($Rollback) {
            Write-Host 'Press Y if A returned near the source portal and B stayed in the original arena. Press N otherwise.'
        }
        else {
            Write-Host 'Press Y if A showed the destination arena, B stayed on the source, and both showed the source again after reunion. Press N otherwise.'
        }
        Wait-W0Evidence 'operator confirms the native arena presentation' 40 {
            if (![Console]::KeyAvailable) { return $false }
            $Key = [Console]::ReadKey($true).Key
            if ($Key -eq 'N') { throw 'The operator could not confirm the expected native arena presentation.' }
            return $Key -eq 'Y'
        } $Children
        $Evidence.landmarksObserved = $true

        Write-Host 'Close both game windows. The coordinator will stop at the end of its run.'
        Wait-W0Evidence 'both clients close' 45 { $First.process.HasExited -and $Second.process.HasExited } @($Coordinator)
        if ($First.process.ExitCode -ne 0 -or $Second.process.ExitCode -ne 0) { throw 'A rendered client did not exit cleanly.' }
        Wait-W0Evidence 'coordinator and worker shutdown' 360 { $Coordinator.process.HasExited } @()
        $ExpectedExit = [int] ($Scenario -ne 'Reunion')
        $FinalLog = Get-W0Log $CoordinatorOutput
        if ($Coordinator.process.ExitCode -ne $ExpectedExit -or $FinalLog -cnotmatch '(?m)^COOP-003 coordinator phase=stopped\r?$') {
            throw "Expected an orderly coordinator shutdown with exit code $ExpectedExit."
        }
        if (!(Get-CoopTravelEvidence $FinalLog $TravellerLog $StayerLog $Maps -Scenario $Scenario)) {
            throw 'The completed coordinator log contains unexpected assignments or worker failures.'
        }
        $Report.runtime.stage = 'collecting map gameplay IPC timing'
        $Timing = @(Get-CoopTravelIpcEvidence $FinalLog $Evidence)
        if ($Timing.Count -ne $Evidence.workers.Count) { throw 'Expected map gameplay IPC timing for each worker incarnation.' }
        $Evidence.mapGameplayIpc = $Timing
        $Report.runtime.stage = 'collecting native worker startup and working set'
        $Evidence.workerStartup = @(foreach ($Worker in $Evidence.workers) {
            $Overlay = "coop-native-coordinator-$($A.world)-$($Worker.map)"
            if ($Worker.incarnation -ne 1) { $Overlay += "-$($Worker.incarnation)" }
            $Path = Get-W0EngineLog $Runtime $Overlay
            $WorkerLog = if ($Path) { Get-W0Log $Path } else { '' }
            $Map = [regex]::Escape($Maps[$Worker.map])
            if ([regex]::Matches($WorkerLog, "(?m)^COOP-003 map worker ready: map=$Map clients=0\r?$").Count -ne 1 -or
                $WorkerLog -cmatch '\[SteamNetServer\] created on port|\[SteamNetClient\] Connecting to server at') {
                throw "Expected a native worker with no network peers in $Overlay."
            }
            $Startup = Get-CoopTravelWorkerStartupEvidence $WorkerLog $Worker $Maps[$Worker.map]
            if (!$Startup) { throw "Expected startup and working set for worker PID $($Worker.pid) in $Overlay." }
            $Startup
        })
        $Evidence.clientlessWorkers = $true
        $Journal = "coop-survivors-$($A.world)"
        foreach ($Survivor in @($Evidence.traveller[0], $Evidence.stayer)) {
            $File = Join-Path $Runtime "$Journal/$($Survivor.profile)-$($Survivor.life).ctj"
            $Entry = Get-Item -LiteralPath $File -ErrorAction SilentlyContinue
            if (!$Entry -or $Entry.Length -eq 0) { throw "Missing survivor journal $File." }
        }
        $Evidence.journalDirectory = $Journal
        $Report.nativeTwoMap.stage = 'rendered travel checkpoint complete'
        $Report.runtime.stage = 'complete'
        return "coop_rendered_$($Scenario.ToLowerInvariant())_passed"
    }
    finally {
        try { Complete-W0Processes $Children $Runtime }
        finally {
            Copy-CoopNativeWorkerLogs $Runtime
            Get-ChildItem -LiteralPath $Runtime -Directory -Filter 'coop-survivors-*' |
                Copy-Item -Destination $Bundle -Recurse -Force
        }
    }
}
