function Get-CoopRenderedReady {
    param([string] $Log, [string] $Map)
    $Loaded = [regex]::Matches($Log, '(?m)^COOP-003 rendered LAN phase=loaded map=([a-z0-9_-]+) version=1\.0 profile=([1-9]\d*) epoch=([1-9]\d*) body=(\d+) generation=([1-9]\d*) lease=([1-9]\d*) world=([1-9]\d*) world_epoch=([1-9]\d*) worker=(\d+) incarnation=([1-9]\d*)\r?$')
    $Ready = [regex]::Matches($Log, '(?m)^COOP-003 rendered LAN phase=ready profile=([1-9]\d*) epoch=([1-9]\d*) body=(\d+) generation=([1-9]\d*) baseline=([1-9]\d*) barrier=([1-9]\d*) tick=(\d+)\r?$')
    $Presented = [regex]::Matches($Log, '(?m)^COOP-003 rendered LAN phase=presenting profile=([1-9]\d*)\r?$')
    if ($Loaded.Count -ne 1 -or $Ready.Count -ne 1 -or $Presented.Count -ne 1 -or
        $Loaded[0].Index -ge $Ready[0].Index -or $Ready[0].Index -ge $Presented[0].Index) { return $null }
    $Grant = $Loaded[0].Groups
    $Bound = $Ready[0].Groups
    if ($Grant[1].Value -cne $Map -or $Grant[2].Value -cne $Presented[0].Groups[1].Value) { return $null }
    for ($Field = 1; $Field -le 4; ++$Field) {
        if ($Grant[$Field + 1].Value -cne $Bound[$Field].Value) { return $null }
    }
    return [ordered] @{
        map = $Map; profile = [uint64] $Grant[2].Value; epoch = [uint32] $Grant[3].Value
        body = [uint16] $Grant[4].Value; generation = [uint32] $Grant[5].Value; lease = [uint64] $Grant[6].Value
        world = [uint64] $Grant[7].Value; worldEpoch = [uint32] $Grant[8].Value
        worker = [uint32] $Grant[9].Value; incarnation = [uint64] $Grant[10].Value
        baseline = [uint32] $Bound[5].Value; barrier = [uint32] $Bound[6].Value; tick = [uint32] $Bound[7].Value
    }
}

function Get-CoopRenderedMotion {
    param([string] $Log, $Observer, $Subject)
    if (!$Observer -or !$Subject) { return }
    $Marker = [regex]::Escape("COOP-003 rendered LAN phase=motion owner=$($Observer.profile) body=$($Subject.body) generation=$($Subject.generation) tick=")
    foreach ($Match in [regex]::Matches($Log, "(?m)^$Marker(\d+)\r?$")) {
        [uint32] $Match.Groups[1].Value
    }
}

function Test-CoopRenderedLateBaseline {
    param([string] $FirstLog, [string] $SecondLog, $First, $Second)
    if (!$First -or !$Second -or $First.world -ne $Second.world -or $First.worldEpoch -ne $Second.worldEpoch -or
        $First.worker -ne $Second.worker -or $First.incarnation -ne $Second.incarnation -or
        $First.body -eq $Second.body -or $First.profile -eq $Second.profile -or
        $First.epoch -eq $Second.epoch -or $First.baseline -eq $Second.baseline -or $First.tick -ge $Second.tick) { return $false }
    $Read = {
        param($Log, $Owner)
        $Marker = [regex]::Escape("COOP-003 rendered LAN phase=baseline-body owner=$Owner body=$($First.body) generation=$($First.generation)")
        [regex]::Match($Log, "(?m)^$Marker x=(-?\d+\.\d+) z=(-?\d+\.\d+)\r?$")
    }
    $Original = & $Read $FirstLog $First.profile
    $Late = & $Read $SecondLog $Second.profile
    if (!$Original.Success -or !$Late.Success) { return $false }
    $Culture = [Globalization.CultureInfo]::InvariantCulture
    $X = [double]::Parse($Original.Groups[1].Value, $Culture) - [double]::Parse($Late.Groups[1].Value, $Culture)
    $Z = [double]::Parse($Original.Groups[2].Value, $Culture) - [double]::Parse($Late.Groups[2].Value, $Culture)
    return ($X * $X + $Z * $Z) -gt .15 * .15
}

function New-CoopRenderedClientArguments {
    param([ValidateRange(1, 65535)][int] $Port, [ValidatePattern('^[0-9a-f]{32}$')][string] $Key)
    @('-r2', '-coop_rendered_lan_probe', '-start', "client(coop/127.0.0.1:$Port/$Key)")
}

function Invoke-CoopRenderedLanCheckpoint {
    param([string] $Runtime, [string] $Map, [string] $BinaryDirectory, $Config)
    $Report.nativeTwoMap.stage = 'rendered LAN checkpoint'
    $Report.runtime = [ordered] @{ stage = 'starting rendered co-op'; processes = @(); timedOut = $false; evidence = $null }
    $Children = @()
    try {
        $Server = Join-Path $BinaryDirectory 'xrServerCLI.exe'
        $Client = Join-Path $BinaryDirectory 'xrEngine.exe'
        $CoordinatorArguments = @('--listen', '127.0.0.1', '0', '--run-for-ms', '360000', '--map-version', '1.0', ('"' + $Server + '"'), $Map)
        $Coordinator = Start-W0Process 'coordinator' (Join-Path $BinaryDirectory 'CoopCoordinator.exe') $CoordinatorArguments $Runtime -Standalone
        $Children += $Coordinator
        $CoordinatorOutput = Join-Path $Bundle $Coordinator.entry.stdout
        $CoordinatorReady = '(?m)^COOP-003 coordinator phase=ready port=([1-9]\d{0,4}) workers=1\r?$'
        Wait-W0Evidence 'one-map coordinator readiness' $Config.serverTimeoutSeconds {
            (Get-W0Log $CoordinatorOutput) -cmatch $CoordinatorReady
        } $Children
        $Port = [int] [regex]::Match((Get-W0Log $CoordinatorOutput), $CoordinatorReady).Groups[1].Value
        $FirstKey = [guid]::NewGuid().ToString('N')
        $SecondKey = [guid]::NewGuid().ToString('N')
        $First = Start-W0Process 'client-a' $Client (New-CoopRenderedClientArguments $Port $FirstKey) $Runtime @('rs_fullscreen 0')
        $Children += $First
        $ReadLog = {
            param($Child)
            $Path = Get-W0EngineLog $Runtime $Child.root
            if ($Path) { Get-W0Log $Path } else { '' }
        }
        Wait-W0Evidence 'client A baseline, readiness and rendered frame' $Config.clientTimeoutSeconds {
            Get-CoopRenderedReady (& $ReadLog $First) $Map
        } $Children
        $A = Get-CoopRenderedReady (& $ReadLog $First) $Map
        Write-Host 'Focus client A and move it away from its starting point. The runner opens client B after observing the move.'
        Wait-W0Evidence 'client A authoritative movement' 80 {
            @(Get-CoopRenderedMotion (& $ReadLog $First) $A $A).Count -gt 0
        } $Children
        $Second = Start-W0Process 'client-b' $Client (New-CoopRenderedClientArguments $Port $SecondKey) $Runtime @('rs_fullscreen 0')
        $Children += $Second
        Wait-W0Evidence 'client B late baseline, readiness and rendered frame' $Config.clientTimeoutSeconds {
            Get-CoopRenderedReady (& $ReadLog $Second) $Map
        } $Children
        $B = Get-CoopRenderedReady (& $ReadLog $Second) $Map
        if (!(Test-CoopRenderedLateBaseline (& $ReadLog $First) (& $ReadLog $Second) $A $B)) {
            throw 'The second client baseline must contain the first survivor at its new position.'
        }
        Write-Host 'Move client B, then switch to A and move again. Check both windows show the same arena landmarks.'
        Wait-W0Evidence 'both clients observe the other survivor move' 80 {
            @(Get-CoopRenderedMotion (& $ReadLog $First) $A $B).Count -gt 0 -and
                @(Get-CoopRenderedMotion (& $ReadLog $Second) $B $A).Count -gt 0
        } $Children

        Write-Host 'Return to this terminal and press Y if both clients show the expected arena landmarks, or N otherwise.'
        Wait-W0Evidence 'operator confirms the arena presentation' 40 {
            if (![Console]::KeyAvailable) { return $false }
            $Key = [Console]::ReadKey($true).Key
            if ($Key -eq 'N') { throw 'The operator could not confirm the arena presentation in both clients.' }
            return $Key -eq 'Y'
        } $Children

        Write-Host 'Close client B, then focus client A and move again.'
        Wait-W0Evidence 'client B disconnects' 45 { $Second.process.HasExited } @($Coordinator, $First)
        if ($Second.process.ExitCode -ne 0) { throw 'Client B did not exit cleanly.' }
        $Before = @(Get-CoopRenderedMotion (& $ReadLog $First) $A $A).Count
        Wait-W0Evidence 'client A moves after client B disconnects' 45 {
            @(Get-CoopRenderedMotion (& $ReadLog $First) $A $A).Count -gt $Before
        } @($Coordinator, $First)
        $Report.runtime.evidence = [ordered] @{ first = $A; second = $B; lateBaseline = $true; mutualMovement = $true; landmarksObserved = $true; remainingClientMoved = $true }

        Write-Host 'Both rendered clients passed the movement checks. Waiting for the coordinator and its worker to shut down.'
        Wait-W0Evidence 'orderly coordinator shutdown' 360 { $Coordinator.process.HasExited } @()
        if ($Coordinator.process.ExitCode -ne 0 -or (Get-W0Log $CoordinatorOutput) -cnotmatch '(?m)^COOP-003 coordinator phase=stopped\r?$') {
            throw 'The coordinator did not stop cleanly.'
        }
        Copy-CoopNativeWorkerLogs $Runtime
        $WorkerLog = @(Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-coordinator-*' |
            ForEach-Object { Get-W0Log $_.FullName }) -join [Environment]::NewLine
        $WorkerReady = [regex]::Escape("COOP-003 map worker ready: map=$Map clients=0")
        if ([regex]::Matches($WorkerLog, "(?m)^$WorkerReady\r?$").Count -ne 1 -or
            $WorkerLog -cmatch '\[SteamNetServer\] created on port|\[SteamNetClient\] Connecting to server at') {
            throw 'Expected one native worker with no network peers.'
        }
        $Report.runtime.evidence.clientlessWorker = $true
        $Report.nativeTwoMap.stage = 'rendered LAN checkpoint complete'
        return 'coop_rendered_lan_passed'
    }
    finally {
        Complete-W0Processes $Children $Runtime
        Copy-CoopNativeWorkerLogs $Runtime
    }
}
