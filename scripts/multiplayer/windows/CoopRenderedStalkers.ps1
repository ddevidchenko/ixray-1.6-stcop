function Get-CoopStalkerDraws {
    param([string] $Log, $Scope, [ValidateSet('stalker', 'mutant')][string] $Kind = 'stalker')

    $Prefix = [regex]::Escape("COOP-005a $Kind draw owner=$($Scope.profile) epoch=$($Scope.epoch)")
    $Fields = ' body=(\d+) generation=([1-9]\d*) life=([1-9]\d*) tick=(\d+) dead=([01]) pose=([0-9a-f]{8})'
    foreach ($Match in [regex]::Matches($Log, "(?m)^$Prefix$Fields\r?$")) {
        $Values = $Match.Groups
        $Tick = [uint32] $Values[4].Value
        if ($Tick -ge $Scope.tick) {
            [pscustomobject] @{
                body = [uint16] $Values[1].Value
                generation = [uint32] $Values[2].Value
                life = [uint32] $Values[3].Value
                tick = $Tick
                dead = $Values[5].Value -ceq '1'
                pose = $Values[6].Value
            }
        }
    }
}

function Get-CoopStalkerDeath {
    param([string] $Log, $Scope, [ValidateSet('stalker', 'mutant')][string] $Kind = 'stalker')

    if (!$Scope) { return }
    $Living = @{}
    foreach ($Draw in Get-CoopStalkerDraws $Log $Scope $Kind) {
        $Life = "$($Draw.body):$($Draw.generation):$($Draw.life)"
        if (!$Draw.dead) {
            if (!$Living.ContainsKey($Life) -or $Draw.tick -gt $Living[$Life]) { $Living[$Life] = $Draw.tick }
        }
        elseif ($Living.ContainsKey($Life) -and $Draw.tick -gt $Living[$Life]) {
            return [pscustomobject] @{
                body = $Draw.body; generation = $Draw.generation; life = $Draw.life
                aliveTick = $Living[$Life]; tick = $Draw.tick
            }
        }
    }
}

function Get-CoopStalkerEvidence {
    param([string] $FirstLog, [string] $SecondLog, $First, $Second, $Death, [ValidateSet('stalker', 'mutant')][string] $Kind = 'stalker')

    if (!$First -or !$Second -or !$Death -or $First.profile -eq $Second.profile -or $First.epoch -eq $Second.epoch -or
        $First.baseline -eq $Second.baseline -or $First.map -cne $Second.map -or $Second.tick -le $Death.tick -or
        $First.world -ne $Second.world -or $First.worldEpoch -ne $Second.worldEpoch -or
        $First.worker -ne $Second.worker -or $First.incarnation -ne $Second.incarnation) { return }

    $Baseline = [regex]::Escape("COOP-005a $Kind baseline owner=$($Second.profile) epoch=$($Second.epoch) body=$($Death.body) generation=$($Death.generation) life=$($Death.life) dead=1")
    if ($SecondLog -cnotmatch "(?m)^$Baseline\r?$") { return }

    $IsCorpse = {
        $_.dead -and $_.body -eq $Death.body -and $_.generation -eq $Death.generation -and
            $_.life -eq $Death.life -and $_.tick -gt $Second.tick
    }
    $FirstPoses = @{}
    foreach ($Draw in Get-CoopStalkerDraws $FirstLog $First $Kind | Where-Object $IsCorpse) {
        $FirstPoses[$Draw.tick] = $Draw.pose
    }
    foreach ($Draw in Get-CoopStalkerDraws $SecondLog $Second $Kind | Where-Object $IsCorpse) {
        if ($FirstPoses[$Draw.tick] -ceq $Draw.pose) {
            return [ordered] @{
                first = $First; second = $Second; corpse = $Death
                lateBaseline = $true; sharedTick = $Draw.tick; pose = $Draw.pose
            }
        }
    }
}

function Test-CoopStalkerWorker {
    param([string] $Log, [string] $Map)
    $Ready = [regex]::Escape("COOP-003 map worker ready: map=$Map clients=0")
    return [regex]::Matches($Log, "(?m)^$Ready\r?$").Count -eq 1 -and
        $Log -cnotmatch '\[SteamNetServer\] created on port|\[SteamNetClient\] Connecting to server at'
}

function Invoke-CoopRenderedStalkerCheckpoint {
    param([string] $Runtime, [string] $Map, [string] $BinaryDirectory, $Config)

    $Report.runtime.stage = 'starting native stalker replication'
    $Report.runtime.automated = $null
    $Report.runtime.visualObservation = 'pending'
    $Children = @()
    $Observed = @{ first = $null; second = $null; death = $null; evidence = $null }
    try {
        $Server = Join-Path $BinaryDirectory 'xrServerCLI.exe'
        $Client = Join-Path $BinaryDirectory 'xrEngine.exe'
        $CoordinatorArguments = @('--listen', '127.0.0.1', '0', '--run-for-ms', [string] ($Config.runSeconds * 1000),
            '--map-version', '1.0', ('"' + $Server + '"'), $Map)
        $Coordinator = Start-W0Process 'coordinator' (Join-Path $BinaryDirectory 'CoopCoordinator.exe') $CoordinatorArguments $Runtime -Standalone
        $Children += $Coordinator
        $CoordinatorOutput = Join-Path $Bundle $Coordinator.entry.stdout
        $Listener = '(?m)^COOP-003 coordinator phase=ready port=([1-9]\d{0,4}) workers=1\r?$'
        Wait-W0Evidence 'native stalker coordinator readiness' $Config.serverTimeoutSeconds {
            (Get-W0Log $CoordinatorOutput) -cmatch $Listener
        } $Children
        $Port = [int] [regex]::Match((Get-W0Log $CoordinatorOutput), $Listener).Groups[1].Value

        $OpenClient = {
            param([string] $Name)
            $Key = [guid]::NewGuid().ToString('N')
            $Arguments = @('-r2', '-coop_rendered_stalker_probe', '-start', "client(coop/127.0.0.1:$Port/$Key)")
            Start-W0Process $Name $Client $Arguments $Runtime @('rs_fullscreen 0', 'rs_device_active on', 'vid_mode 800x600')
        }
        $ReadClient = {
            param($Child)
            $Path = Get-W0EngineLog $Runtime $Child.root
            if ($Path) { Get-W0Log $Path } else { '' }
        }

        $FirstClient = & $OpenClient 'client-a'
        $Children += $FirstClient
        Wait-W0Evidence 'client A renders its assigned map' $Config.clientTimeoutSeconds {
            $Observed.first = Get-CoopRenderedReady (& $ReadClient $FirstClient) $Map
            return $null -ne $Observed.first
        } $Children
        Write-Host 'Keep the encounter visible in client A until the same stalker has been observed alive and dead.'
        Wait-W0Evidence 'client A submits living and dead poses of one stalker' $Config.encounterTimeoutSeconds {
            $Observed.death = Get-CoopStalkerDeath (& $ReadClient $FirstClient) $Observed.first
            return $null -ne $Observed.death
        } $Children

        $SecondClient = & $OpenClient 'client-b'
        $Children += $SecondClient
        Wait-W0Evidence 'client B loads the late baseline' $Config.clientTimeoutSeconds {
            $Observed.second = Get-CoopRenderedReady (& $ReadClient $SecondClient) $Map
            return $null -ne $Observed.second
        } $Children
        Write-Host 'Keep both windows visible and point both views at the same fallen stalker.'
        Wait-W0Evidence 'both renderers submit the same committed corpse pose' $Config.sharedPoseTimeoutSeconds {
            $Observed.evidence = Get-CoopStalkerEvidence (& $ReadClient $FirstClient) (& $ReadClient $SecondClient) $Observed.first $Observed.second $Observed.death
            return $null -ne $Observed.evidence
        } $Children
        $Report.runtime.automated = $Observed.evidence

        Write-Host 'Return to this terminal and press Y if the same corpse is visible in both windows, or N otherwise.'
        Wait-W0Evidence 'operator confirms the corpse in both windows' $Config.observationTimeoutSeconds {
            if (![Console]::KeyAvailable) { return $false }
            $Key = [Console]::ReadKey($true).Key
            if ($Key -eq 'N') {
                $Report.runtime.visualObservation = 'failed'
                throw 'The operator could not see the same corpse in both windows.'
            }
            return $Key -eq 'Y'
        } $Children
        $Report.runtime.visualObservation = 'confirmed'
    }
    finally {
        try { Complete-W0Processes $Children $Runtime }
        finally { Copy-CoopNativeWorkerLogs $Runtime }
    }

    $Report.runtime.stage = 'checking native worker log'
    $WorkerLog = @(Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-coordinator-*' |
        ForEach-Object { Get-W0Log $_.FullName }) -join [Environment]::NewLine
    if (!(Test-CoopStalkerWorker $WorkerLog $Map)) { throw 'Expected one native map worker without a game listener or internal client.' }
    $Report.runtime.automated.clientlessWorker = $true
    $Report.runtime.stage = 'completed'
    return 'coop_rendered_stalkers_passed'
}
