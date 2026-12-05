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
    param([string] $CoordinatorLog, [string] $TravellerLog, [string] $StayerLog, [string[]] $Maps, [switch] $Rollback)
    $ClientFailure = '(?m)^(?:! )?COOP-003 rendered LAN phase=(?:disconnected|load-failed|connect-failed)\r?$'
    if ($TravellerLog -cmatch $ClientFailure -or $StayerLog -cmatch $ClientFailure) { return }
    $Traveller = @(Get-CoopTravelScopes $TravellerLog)
    $Stayer = @(Get-CoopTravelScopes $StayerLog)
    $Route = if ($Rollback) { @(0, 0) } else { @(0, 1, 0) }
    $Assigned = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=assigned peer=(?<peer>[1-9]\d*) transport=(?<transport>[1-9]\d*) profile=(?<profile>[1-9]\d*) life=(?<life>[1-9]\d*) map=(?<worker>\d+) incarnation=(?<incarnation>[1-9]\d*) lease=(?<lease>[1-9]\d*) epoch=(?<epoch>[1-9]\d*)\r?$')
    $Procs = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=worker-started map=(?<worker>\d+) incarnation=(?<incarnation>[1-9]\d*) pid=(?<pid>[1-9]\d*)\r?$')
    if ($Traveller.Count -ne $Route.Count -or $Stayer.Count -ne 1 -or $Assigned.Count -ne ($Route.Count + 1) -or
        $Procs.Count -ne 2 -or $Procs[0].Groups['worker'].Value -cne '0' -or $Procs[1].Groups['worker'].Value -cne '1' -or
        $Procs[0].Groups['pid'].Value -ceq $Procs[1].Groups['pid'].Value -or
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
    for ($Index = 0; $Index -lt $Scopes.Count; ++$Index) {
        $Ready = $Scopes[$Index].ready
        $Peer = $Assigned[$Index].Groups
        $Binding = $(if ($Index -eq 1) { $Assigned[1] } else { $Assigned[0] }).Groups
        $MapIndex = if ($Index -le 1) { 0 } else { $Route[$Index - 1] }
        if ($Ready.worker -ne $MapIndex -or $Ready.map -cne $Maps[$MapIndex] -or
            $Ready.incarnation -ne $Workers[$MapIndex].incarnation -or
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
    $Cuts = [regex]::Matches($CoordinatorLog, '(?m)^COOP-003 coordinator phase=checkpoint-pre-commit profile=([1-9]\d*) life=([1-9]\d*) source=(\d+) incarnation=([1-9]\d*) lease=([1-9]\d*) destination=(\d+) destination_incarnation=([1-9]\d*)\r?$')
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
    if ($Rollback) {
        if ($Cuts.Count -ne 1 -or $Stops.Count -ne 1 -or $Failures.Count -ne 1 -or $Requests[0].Index -ge $Cuts[0].Index -or
            $Cuts[0].Index -ge $Failures[0].Index -or $Failures[0].Index -ge $Stops[0].Index -or
            $Stops[0].Index -ge $Assigned[2].Index) { return }
        $Cut = $Cuts[0].Groups
        if ([uint64] $Cut[1].Value -ne $A.profile -or [uint64] $Cut[2].Value -ne $A.life -or $Cut[3].Value -cne '0' -or
            [uint64] $Cut[4].Value -ne $A.incarnation -or [uint64] $Cut[5].Value -ne $A.lease -or $Cut[6].Value -cne '1' -or
            [uint64] $Cut[7].Value -ne $Workers[1].incarnation -or $Stops[0].Groups[1].Value -cne '1' -or
            $Stops[0].Groups[2].Value -cne $Cut[7].Value -or $Failures[0].Groups[1].Value -cne '1' -or
            $Failures[0].Groups[2].Value -cne $Cut[7].Value) { return }
        $Fault = [ordered] @{ destination = 1; incarnation = $Workers[1].incarnation; pid = $Workers[1].pid; fencedLease = $A.lease }
    }
    elseif ($Cuts.Count -or $Stops.Count -or $Failures.Count) {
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

function New-CoopTravelCoordinatorArguments {
    param([string] $Server, [string[]] $Maps, [uint32[]] $Arrivals, [switch] $Rollback)
    @('--listen', '127.0.0.1', '0', '--run-for-ms', '360000', '--map-version', '1.0')
    if ($Rollback) { '--checkpoint-rollback' }
    @('--portal', "$($Maps[0]):exit_to_target:$($Maps[1]):$($Arrivals[0])",
        '--portal', "$($Maps[1]):exit_to_source:$($Maps[0]):$($Arrivals[1])",
        ('"' + $Server + '"'), $Maps[0], $Maps[1])
}

function Invoke-CoopRenderedTravelCheckpoint {
    param([string] $Runtime, [string[]] $Maps, [uint32[]] $Arrivals, [string] $BinaryDirectory, $Config, [switch] $Rollback)
    $Report.nativeTwoMap.stage = 'rendered two-map LAN checkpoint'
    $Report.runtime = [ordered] @{ stage = 'starting rendered co-op'; processes = @(); timedOut = $false; evidence = $null }
    $Children = @()
    try {
        $Server = Join-Path $BinaryDirectory 'xrServerCLI.exe'
        $Client = Join-Path $BinaryDirectory 'xrEngine.exe'
        $Arguments = New-CoopTravelCoordinatorArguments $Server $Maps $Arrivals -Rollback:$Rollback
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
                $Scopes.Count -eq 2 -and $Scopes[1].ready.map -ceq $Maps[1]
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
            Get-CoopTravelEvidence (Get-W0Log $CoordinatorOutput) (& $ReadLog $First) (& $ReadLog $Second) $Maps -Rollback:$Rollback
        } $Children
        $TravellerLog = & $ReadLog $First
        $StayerLog = & $ReadLog $Second
        $Evidence = Get-CoopTravelEvidence (Get-W0Log $CoordinatorOutput) $TravellerLog $StayerLog $Maps -Rollback:$Rollback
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
        $ExpectedExit = [int] $Rollback.IsPresent
        $FinalLog = Get-W0Log $CoordinatorOutput
        if ($Coordinator.process.ExitCode -ne $ExpectedExit -or $FinalLog -cnotmatch '(?m)^COOP-003 coordinator phase=stopped\r?$') {
            throw "Expected an orderly coordinator shutdown with exit code $ExpectedExit."
        }
        if (!(Get-CoopTravelEvidence $FinalLog $TravellerLog $StayerLog $Maps -Rollback:$Rollback)) {
            throw 'The completed coordinator log contains unexpected assignments or worker failures.'
        }
        Copy-CoopNativeWorkerLogs $Runtime
        $WorkerLog = @(Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-coordinator-*' |
            ForEach-Object { Get-W0Log $_.FullName }) -join [Environment]::NewLine
        $ReadyMaps = @([regex]::Matches($WorkerLog, '(?m)^COOP-003 map worker ready: map=([a-z0-9_-]+) clients=0\r?$') |
            ForEach-Object { $_.Groups[1].Value })
        if ($ReadyMaps.Count -ne 2 -or (Compare-Object $Maps $ReadyMaps -CaseSensitive) -or
            $WorkerLog -cmatch '\[SteamNetServer\] created on port|\[SteamNetClient\] Connecting to server at') {
            throw 'Expected two native workers with no network peers.'
        }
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
        if ($Rollback) { return 'coop_rendered_rollback_passed' }
        return 'coop_rendered_reunion_passed'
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
