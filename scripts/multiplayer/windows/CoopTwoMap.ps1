function New-CoopTwoMapArguments {
    param($Import)

    '--maps'
    foreach ($Map in 'l01_escape', 'k00_marsh') {
        $Target = @($Import.evidence.maps | Where-Object map -CEQ $Map)
        $Source = @($Import.evidence.maps | Where-Object map -CNE $Map)
        if ($Target.Count -ne 1 -or $Target[0].status -cne 'compatible' -or $Source.Count -ne 1 -or $Source[0].status -cne 'compatible') {
            throw 'The worker probe needs a compatible preflight for both Cordon and the Great Swamps.'
        }
        $Arrival = $Source[0].arrivals | Where-Object destination -CEQ $Map | Select-Object -First 1
        if (!$Arrival -or $Arrival.levelNode -ge $Target[0].aiNodes) { throw "Missing preflight arrival node for $Map." }
        Join-Path $Import.payloadDirectory "levels/$Map"
        [string] $Arrival.levelNode
    }
}

function Get-CoopTwoMapEvidence {
    param([string] $Log, [string] $WorkerLog, $Import, [string[]] $NativeMaps = @(), [switch] $Snapshots)

    $Evidence = [ordered] @{ status = 'failed'; error = $null; split = $null; faults = @(); workers = @() }
    if ($Snapshots) {
        $Evidence.snapshotOutcome = 'invalid'
        $Evidence.poseOutcome = 'invalid'
        if ($Log -cmatch '(?m)^COOP-003 native snapshot phase=missing\r?$') {
            $Evidence.snapshotOutcome = 'missing'
            $Evidence.error = 'Native fence replied without survivor bytes.'
            return $Evidence
        }
        if ($Log -cmatch '(?m)^COOP-003 native pose phase=missing\r?$') {
            $Evidence.poseOutcome = 'missing'
            $Evidence.error = 'Native recovery snapshots did not carry the survivor pose.'
            return $Evidence
        }
    }
    try {
        $Split = [regex]::Matches($Log, '(?m)^COOP-003 split source_pid=([1-9]\d*) target_pid=([1-9]\d*)\r?$')
        $Reunion = [regex]::Matches($Log, '(?m)^COOP-003 reunion passed\r?$')
        $Verdict = [regex]::Matches($Log, '(?m)^COOP-003 two-map IPC checks passed\r?$')
        if ($Split.Count -ne 1 -or $Reunion.Count -ne 1 -or $Verdict.Count -ne 1 -or
            $Split[0].Index -ge $Reunion[0].Index -or $Split[0].Groups[1].Value -ceq $Split[0].Groups[2].Value) {
            throw 'Missing or invalid split, reunion or verdict record.'
        }
        $Evidence.split = [ordered] @{ sourcePid = [uint64] $Split[0].Groups[1].Value; targetPid = [uint64] $Split[0].Groups[2].Value }
        $PreviousIndex = $Reunion[0].Index
        foreach ($Fault in @(@{ name = 'before-commit'; map = 0 }, @{ name = 'after-commit'; map = 1 })) {
            $Matches = [regex]::Matches($Log, "(?m)^COOP-003 fault $($Fault.name) stopped_pid=([1-9]\d*) exit=(-?\d+) recovery_pid=([1-9]\d*) recovery_map=$($Fault.map)\r?$")
            if ($Matches.Count -ne 1 -or $Matches[0].Index -le $PreviousIndex -or $Matches[0].Index -ge $Verdict[0].Index) {
                throw "Missing or out-of-order $($Fault.name) recovery for map $($Fault.map)."
            }
            $PreviousIndex = $Matches[0].Index
            $Stopped = [uint64] $Matches[0].Groups[1].Value
            $Exit = [int] $Matches[0].Groups[2].Value
            $Replacement = [uint64] $Matches[0].Groups[3].Value
            if ($Exit -eq 0 -or $Stopped -eq $Replacement) { throw "The $($Fault.name) fault did not stop a distinct worker process." }
            $Evidence.faults += [ordered] @{ point = $Fault.name; stoppedPid = $Stopped; exitCode = $Exit; recoveryPid = $Replacement; map = $Fault.map }
        }

        if ($Snapshots) {
            $Records = [regex]::Matches($Log, '(?m)^COOP-003 native snapshot phase=(round-trip|before-commit|after-commit) source_pid=([1-9]\d*) target_pid=([1-9]\d*) money=19023 items=3\r?$')
            if ($Records.Count -ne 3) { throw 'Expected evidence for all three native snapshot scenarios.' }
            $Stages = @(
                @{ Name = 'round-trip'; Source = $Evidence.split.sourcePid; Target = $Evidence.split.targetPid; End = $Reunion[0].Index },
                @{ Name = 'before-commit'; Source = $Evidence.faults[0].stoppedPid; Target = $Evidence.faults[0].recoveryPid; End = $Log.IndexOf('COOP-003 fault before-commit') },
                @{ Name = 'after-commit'; Source = $Evidence.faults[1].stoppedPid; Target = $Evidence.faults[1].recoveryPid; End = $Log.IndexOf('COOP-003 fault after-commit') }
            )
            $Start = $Split[0].Index
            $Evidence.snapshots = @(for ($Index = 0; $Index -lt $Stages.Count; ++$Index) {
                $Stage = $Stages[$Index]
                $Record = $Records[$Index]
                if ($Record.Index -le $Start -or $Record.Index -ge $Stage.End -or $Record.Groups[1].Value -cne $Stage.Name -or
                    [uint64] $Record.Groups[2].Value -ne $Stage.Source -or [uint64] $Record.Groups[3].Value -ne $Stage.Target) {
                    throw "Snapshot evidence did not match the $($Stage.Name) workers."
                }
                $Start = $Stage.End
                [ordered] @{ phase = $Stage.Name; sourcePid = $Stage.Source; targetPid = $Stage.Target; money = 19023; items = 3 }
            })
            $Evidence.snapshotOutcome = 'ready'
            $Poses = [regex]::Matches($Log, '(?m)^COOP-003 native pose phase=(source-restored|destination-arrival) pid=([1-9]\d*)\r?$')
            if ($Poses.Count -ne 2) { throw 'Expected both native recovery pose observations.' }
            $Start = $Reunion[0].Index
            $Evidence.poses = @(for ($Index = 0; $Index -lt $Poses.Count; ++$Index) {
                $Record = $Poses[$Index]
                $Phase = @('source-restored', 'destination-arrival')[$Index]
                $RestoredPid = [uint64] $Record.Groups[2].Value
                if ($Record.Index -le $Start -or $Record.Index -ge $Records[$Index + 1].Index -or
                    $Record.Groups[1].Value -cne $Phase -or $RestoredPid -ne $Evidence.faults[$Index].recoveryPid) {
                    throw "Pose evidence did not match the $Phase worker."
                }
                $Start = $Stages[$Index + 1].End
                [ordered] @{ phase = $Phase; pid = $RestoredPid }
            })
            $Evidence.poseOutcome = 'ready'
            $Evidence.status = 'passed'
            return $Evidence
        }

        if ($NativeMaps.Count) {
            $Combat = [regex]::Matches($Log, '(?m)^COOP-003 native combat map=([a-z0-9_-]+) pid=([1-9]\d*)\r?$')
            $SplitPids = @($Evidence.split.sourcePid, $Evidence.split.targetPid)
            if ($NativeMaps.Count -ne 2 -or $Combat.Count -ne 2) { throw 'Expected two native combat results.' }
            $Evidence.combat = @(for ($Index = 0; $Index -lt 2; ++$Index) {
                $Record = $Combat[$Index]
                $WorkerPid = [uint64] $Record.Groups[2].Value
                if ($Record.Index -le $Split[0].Index -or $Record.Index -ge $Reunion[0].Index -or
                    $Record.Groups[1].Value -cne $NativeMaps[$Index] -or $WorkerPid -ne $SplitPids[$Index]) {
                    throw 'Native combat must come from the requested split workers before reunion.'
                }
                [ordered] @{ map = $NativeMaps[$Index]; pid = $WorkerPid }
            })
            $Evidence.status = 'passed'
            return $Evidence
        }

        $Names = @('l01_escape', 'k00_marsh')
        $Seen = @{}
        foreach ($Record in [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker map=(\d+) incarnation=([1-9]\d*) grid_nodes=([1-9]\d*) collision_faces=([1-9]\d*)\r?$')) {
            $MapId = [int] $Record.Groups[1].Value
            $Incarnation = [uint64] $Record.Groups[2].Value
            if ($MapId -ge $Names.Count) { throw "Worker opened an unexpected map ID $MapId." }
            $Map = $Names[$MapId]
            $Nodes = [uint32] $Record.Groups[3].Value
            $Faces = [uint32] $Record.Groups[4].Value
            $Expected = @($Import.evidence.maps | Where-Object map -CEQ $Map)
            if ($Expected.Count -ne 1 -or $Nodes -ne $Expected[0].aiNodes) { throw "Worker grid disagrees with preflight for $Map." }
            $Key = "$MapId/$Incarnation"
            if ($Seen.ContainsKey($Key) -and $Seen[$Key].collisionFaces -ne $Faces) { throw "Worker collision counts disagree for $Map." }
            $Seen[$Key] = [ordered] @{ map = $Map; incarnation = $Incarnation; gridNodes = $Nodes; collisionFaces = $Faces }
        }
        foreach ($Key in '0/1', '1/1', '1/2') {
            if (!$Seen.ContainsKey($Key)) { throw "Missing loaded worker evidence for map/incarnation $Key." }
            $Evidence.workers += $Seen[$Key]
        }
        $Evidence.status = 'passed'
    }
    catch { $Evidence.error = $_.Exception.Message }
    return $Evidence
}

function Build-CoopTwoMapProbe {
    param([string] $Source, [string] $Workspace, [string] $CMake, $Config)

    $WorkerSource = Join-Path $Source 'src/test/multiplayer/portable'
    $WorkerBuild = Join-Path $Workspace 'worker'
    $Configure = @('-S', $WorkerSource, '-B', $WorkerBuild, '-A', 'x64', '-DIXRAY_COOP_WORKER_PROBE=ON')
    $null = Invoke-CheckpointStep 'configure-coop-worker' $CMake $Configure $Source $Config.configureTimeoutSeconds
    $null = Invoke-CheckpointStep 'build-coop-worker' $CMake @('--build', $WorkerBuild, '--config', $Config.configuration,
        '--parallel', '--target', 'CoopWorkerProbe') $Source $Config.buildTimeoutSeconds
    Join-Path $WorkerBuild "$($Config.configuration)/CoopWorkerProbe.exe"
}

function Initialize-CoopNativeTwoMapRuntime {
    param([string] $GameDataRoot, [string[]] $Maps, [string] $Workspace, $Config, [switch] $Snapshots, [switch] $Portals)

    $Install = Get-Item -LiteralPath $GameDataRoot
    if ($Install -isnot [IO.DirectoryInfo] -or ($Install.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Use an existing physical IX-Ray game-data directory.'
    }
    $InstallPrefix = [IO.Path]::TrimEndingDirectorySeparator($Install.FullName) + [IO.Path]::DirectorySeparatorChar
    if ($Bundle.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase) -or
        $Workspace.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Use workspace and results roots outside the game-data installation.'
    }
    $Report.nativeTwoMap = [ordered] @{ stage = 'fixture preflight'; maps = $Maps; inputFiles = @(); evidence = $null }
    $Required = @('level', 'level.ltx', 'level.geom', 'level.cform', 'w1-fixture.json') + $Config.stalkerNavigation.files
    if (!$Snapshots -or $Portals) { $Required += 'level.spawn' }
    foreach ($Map in $Maps) {
        $Level = Join-Path $Install.FullName "gamedata/levels/$Map"
        if (Test-Path -LiteralPath (Join-Path $Level 'alife.spawn')) { throw "Stage $Map using the W1 arena fixture procedure." }
        foreach ($Name in $Required) {
            $Asset = Get-Item -LiteralPath (Join-Path $Level $Name) -ErrorAction SilentlyContinue
            if ($Asset -isnot [IO.FileInfo] -or !$Asset.Length -or ($Asset.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw "The paired W1 arenas require a nonempty loose $Name for $Map."
            }
        }
    }
    $Runtime = (New-Item -ItemType Directory -Path (Join-Path $Workspace 'native-runtime')).FullName
    Copy-W0RuntimeAssets $Install.FullName $Runtime $Config
    foreach ($Map in $Maps) {
        foreach ($Name in $Required) {
            $Relative = "gamedata/levels/$Map/$Name"
            $Hash = (Get-FileHash -LiteralPath (Join-Path $Runtime $Relative) -Algorithm SHA256).Hash
            $Report.nativeTwoMap.inputFiles += [ordered] @{ path = $Relative; sha256 = $Hash }
        }
        Copy-Item -LiteralPath (Join-Path $Runtime "gamedata/levels/$Map/w1-fixture.json") -Destination (Join-Path $Bundle "$Map.w1-fixture.json")
    }
    return $Runtime
}

function Copy-CoopNativeWorkerLogs {
    param([string] $Runtime)
    foreach ($Overlay in Get-ChildItem -LiteralPath $Runtime -Filter 'coop-native-*' -Directory) {
        foreach ($File in Get-ChildItem -LiteralPath (Join-Path $Overlay.FullName 'logs') -File -ErrorAction SilentlyContinue) {
            Copy-Item -LiteralPath $File.FullName -Destination (Join-Path $Bundle "logs/$($Overlay.Name)-$($File.Name)")
        }
    }
}

function Get-CoopListenerEvidence {
    param([string] $Log, [string] $WorkerLog, [string[]] $Maps)
    $Evidence = [ordered] @{ status = 'failed'; error = $null; port = $null; maps = @() }
    if ($Log -cmatch '(?m)^COOP-003 coordinator phase=listener-missing\r?$') {
        $Evidence.status = 'missing'
        $Evidence.error = 'The coordinator did not open a LAN listener.'
        return $Evidence
    }

    $ExpectedWorkers = $Maps.Count
    $Ready = [regex]::Matches($Log, "(?m)^COOP-003 coordinator phase=ready port=([1-9]\d{0,4}) workers=$ExpectedWorkers\r?$")
    $Peers = [regex]::Matches($Log, '(?m)^COOP-003 coordinator GNS peers connected=2\r?$')
    $Stopped = [regex]::Matches($Log, '(?m)^COOP-003 coordinator phase=stopped\r?$')
    $Workers = [regex]::Matches($WorkerLog, '(?m)^COOP-003 map worker ready: map=([a-z0-9_-]+) clients=0\r?$')
    if ($Ready.Count -ne 1 -or $Peers.Count -ne 1 -or $Stopped.Count -ne 1 -or $Workers.Count -ne $ExpectedWorkers -or
        $WorkerLog -cmatch '\[SteamNetServer\] created on port|\[SteamNetClient\] Connecting to server at' -or
        $Ready[0].Index -ge $Peers[0].Index -or $Peers[0].Index -ge $Stopped[0].Index -or
        [int] $Ready[0].Groups[1].Value -gt 65535) {
        $Evidence.error = 'Expected one listener, two connected test peers, the expected private workers and an orderly shutdown.'
        return $Evidence
    }

    $WorkerMaps = @($Workers | ForEach-Object { $_.Groups[1].Value })
    if (Compare-Object @($Maps | Sort-Object) @($WorkerMaps | Sort-Object) -CaseSensitive) {
        $Evidence.error = 'The private worker maps did not match the checkpoint.'
        return $Evidence
    }
    $Evidence.port = [int] $Ready[0].Groups[1].Value
    $Evidence.maps = $WorkerMaps
    $Evidence.status = 'ready'
    return $Evidence
}

function Get-CoopAdmissionEvidence {
    param([string] $Log, [string] $WorkerLog, [string[]] $Maps)
    if ($Log -cmatch '(?m)^COOP-003 coordinator admission phase=missing\r?$') {
        return [ordered] @{ status = 'missing'; error = 'The first GNS join did not receive a worker-backed survivor grant.' }
    }

    $Evidence = Get-CoopListenerEvidence $Log $WorkerLog $Maps
    if ($Evidence.status -cne 'ready') { return $Evidence }

    $Proof = [regex]::Matches($Log, '(?m)^COOP-003 coordinator admission phase=verified first=([1-9]\d*) second=([1-9]\d*) replay=1 duplicate-rejected=1\r?$')
    $RestoreLines = [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker survivor restored:')
    $Actors = [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker survivor restored: map=0 profile=([1-9]\d*) life=1 lease=1 body=(\d+) clients=0\r?$')
    if ($Proof.Count -ne 1 -or $RestoreLines.Count -ne 2 -or $Actors.Count -ne 2 -or
        $Proof[0].Index -le $Log.IndexOf('COOP-003 coordinator GNS peers connected=2') -or
        $Proof[0].Index -ge $Log.IndexOf('COOP-003 coordinator phase=stopped') -or
        $Proof[0].Groups[1].Value -ceq $Proof[0].Groups[2].Value -or
        $Actors[0].Groups[2].Value -ceq $Actors[1].Groups[2].Value -or
        $Actors[0].Groups[1].Value -cne $Proof[0].Groups[1].Value -or
        $Actors[1].Groups[1].Value -cne $Proof[0].Groups[2].Value) {
        $Evidence.status = 'failed'
        $Evidence.error = 'Expected one native actor restore per admitted profile and proof of replay and duplicate-claim handling.'
        return $Evidence
    }
    $Evidence.actors = @($Actors | ForEach-Object { @{ profile = $_.Groups[1].Value; body = $_.Groups[2].Value } })
    return $Evidence
}

function Get-CoopReplicationEvidence {
    param([string] $Log, [string] $WorkerLog, [string] $Map)
    $Evidence = Get-CoopListenerEvidence $Log $WorkerLog @($Map)
    if ($Evidence.status -cne 'ready') { return $Evidence }
    $Proof = [regex]::Matches($Log, '(?m)^COOP-003 coordinator replication phase=verified first=([1-9]\d*) second=([1-9]\d*) capture=([1-9]\d*) watermark=([1-9]\d*)\r?$')
    $Restores = [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker survivor restored:')
    $Actors = [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker survivor restored: map=0 profile=([1-9]\d*) life=1 lease=1 body=(\d+) clients=0\r?$')
    if ($Proof.Count -ne 1 -or $Restores.Count -ne 2 -or $Actors.Count -ne 2 -or
        $Proof[0].Index -le $Log.IndexOf('COOP-003 coordinator GNS peers connected=2') -or
        $Proof[0].Index -ge $Log.IndexOf('COOP-003 coordinator phase=stopped') -or
        $Proof[0].Groups[1].Value -ceq $Proof[0].Groups[2].Value -or
        $Actors[0].Groups[1].Value -cne $Proof[0].Groups[1].Value -or
        $Actors[1].Groups[1].Value -cne $Proof[0].Groups[2].Value -or
        $Actors[0].Groups[2].Value -ceq $Actors[1].Groups[2].Value) {
        $Evidence.status = 'failed'
        $Evidence.error = 'Expected two distinct worker-owned bodies, a late baseline and live replication proof.'
        return $Evidence
    }
    $Evidence.actors = @($Actors | ForEach-Object { @{ profile = $_.Groups[1].Value; body = $_.Groups[2].Value } })
    $Evidence.captureTick = [uint32] $Proof[0].Groups[3].Value
    $Evidence.spawnWatermark = [uint32] $Proof[0].Groups[4].Value
    return $Evidence
}

function Invoke-CoopNativeListenerProbe {
    param([string] $Probe, [string] $Coordinator, [string] $Engine, [string] $Runtime, [string[]] $Maps, [int] $Timeout, [switch] $Admission, [switch] $Replication)
    $Check = if ($Replication) { 'replication' } elseif ($Admission) { 'admission' } else { 'listener' }
    $Mode = if ($Replication) { '--native-replication' } elseif ($Admission) { '--native-admission' } else { '--native' }
    if ($Replication) { $Maps = @($Maps[0]) }
    $Report.nativeTwoMap.stage = "native coordinator $Check"
    $ProcessError = $null
    try { $null = Invoke-CheckpointStep "coop-$Check" $Probe (@($Mode, $Coordinator, $Engine) + $Maps) $Runtime $Timeout }
    catch { $ProcessError = $_.Exception.Message }
    Copy-CoopNativeWorkerLogs $Runtime
    $Path = Join-Path $Bundle "logs/coop-$Check.stdout.log"
    $Log = if (Test-Path -LiteralPath $Path) { [IO.File]::ReadAllText($Path) } else { '' }
    $WorkerLog = @(Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-coordinator-*' |
        ForEach-Object { [IO.File]::ReadAllText($_.FullName) }) -join "`n"
    $Evidence = if ($Replication) { Get-CoopReplicationEvidence $Log $WorkerLog $Maps[0] }
        elseif ($Admission) { Get-CoopAdmissionEvidence $Log $WorkerLog $Maps }
        else { Get-CoopListenerEvidence $Log $WorkerLog $Maps }
    $Report.nativeTwoMap.evidence = $Evidence
    if ($ProcessError) { $Evidence.processError = $ProcessError }
    if ($ProcessError -or $Evidence.status -cne 'ready') { throw "Native coordinator $Check validation failed. See nativeTwoMap.evidence and the worker logs." }
    $Report.nativeTwoMap.stage = "native coordinator $Check complete"
    return "coop_coordinator_${Check}_passed"
}

function Get-CoopRestartEvidence {
    param([string] $Written, [string] $Recovered)
    $Evidence = [ordered] @{ status = 'failed'; error = $null; recoveries = @() }
    if ($Written -cmatch '(?m)^COOP-003 restart phase=missing\r?$') {
        $Evidence.status = 'missing'
        $Evidence.error = 'The source fence did not produce a durable record.'
        return $Evidence
    }

    $SavedRecords = [regex]::Matches($Written, '(?m)^COOP-003 restart phase=saved cut=(before|after) map=([01]) coordinator=([1-9]\d*) source=([1-9]\d*) target=([1-9]\d*)\r?$')
    $RecoveredRecords = [regex]::Matches($Recovered, '(?m)^COOP-003 restart phase=recovered cut=(before|after) map=([01]) coordinator=([1-9]\d*) worker=([1-9]\d*) incarnation=2\r?$')
    if ($SavedRecords.Count -ne 2 -or $RecoveredRecords.Count -ne 2) {
        $Evidence.error = 'Expected both saved and recovered cut points.'
        return $Evidence
    }
    $Writer = [uint64] $SavedRecords[0].Groups[3].Value
    $Reader = [uint64] $RecoveredRecords[0].Groups[3].Value
    for ($Map = 0; $Map -lt 2; ++$Map) {
        $Cut = @('before', 'after')[$Map]
        $Saved = $SavedRecords[$Map]
        $Restored = $RecoveredRecords[$Map]
        $OldWorkers = @([uint64] $Saved.Groups[4].Value, [uint64] $Saved.Groups[5].Value)
        $Worker = [uint64] $Restored.Groups[4].Value
        if ($Writer -eq $Reader -or $Saved.Groups[3].Value -ne $Writer -or $Restored.Groups[3].Value -ne $Reader -or
            $Saved.Groups[1].Value -cne $Cut -or $Restored.Groups[1].Value -cne $Cut -or
            $Saved.Groups[2].Value -ne $Map -or $Restored.Groups[2].Value -ne $Map -or
            $OldWorkers[0] -eq $OldWorkers[1] -or $OldWorkers -contains $Worker) {
            $Evidence.error = "Recovery for $Cut did not use the committed map on a new coordinator and worker."
            return $Evidence
        }
        $Evidence.recoveries += [ordered] @{ cut = $Cut; map = $Map; writerPid = $Writer; readerPid = $Reader; workerPid = $Worker }
    }
    $Evidence.status = 'ready'
    return $Evidence
}

function Invoke-CoopNativeRestartProbe {
    param([string] $Program, [string] $Engine, [string] $Runtime, [string[]] $Maps, [int] $Timeout)
    $Report.nativeTwoMap.stage = 'native coordinator restart'
    $Journals = (New-Item -ItemType Directory -Path (Join-Path $Runtime 'restart-journals')).FullName
    $Report.nativeTwoMap.journalDirectory = $Journals
    $ProcessError = $null
    try {
        foreach ($Action in 'write', 'recover') {
            $null = Invoke-CheckpointStep "coop-restart-$Action" $Program (@('--native-journal', $Action, $Journals, $Engine) + $Maps) $Runtime $Timeout
        }
    }
    catch { $ProcessError = $_.Exception.Message }
    Copy-CoopNativeWorkerLogs $Runtime
    $Logs = @(foreach ($Action in 'write', 'recover') {
        $Path = Join-Path $Bundle "logs/coop-restart-$Action.stdout.log"
        if (Test-Path -LiteralPath $Path) { [IO.File]::ReadAllText($Path) } else { '' }
    })
    $Evidence = Get-CoopRestartEvidence $Logs[0] $Logs[1]
    $Report.nativeTwoMap.evidence = $Evidence
    if ($ProcessError) { $Evidence.processError = $ProcessError }
    if ($ProcessError -or $Evidence.status -cne 'ready') { throw 'Native coordinator restart validation failed. See nativeTwoMap.evidence and the worker logs.' }
    $Report.nativeTwoMap.stage = 'native coordinator restart complete'
    return 'coop_two_map_native_restart_passed'
}

function Invoke-CoopNativeTwoMapProbe {
    param([string] $Program, [string] $Engine, [string] $Runtime, [string[]] $Maps, [int] $Timeout, [switch] $Snapshots)

    $Report.nativeTwoMap.stage = 'native two-map worker IPC'
    $ProcessError = $null
    $ProbeMode = if ($Snapshots) { '--native-snapshots' } else { '--native' }
    try { $null = Invoke-CheckpointStep 'coop-two-map-native' $Program (@($ProbeMode, $Engine) + $Maps) $Runtime $Timeout }
    catch { $ProcessError = $_.Exception.Message }
    Copy-CoopNativeWorkerLogs $Runtime
    $LogPath = Join-Path $Bundle 'logs/coop-two-map-native.stdout.log'
    $Log = if (Test-Path -LiteralPath $LogPath) { [IO.File]::ReadAllText($LogPath) } else { '' }
    $Evidence = Get-CoopTwoMapEvidence $Log '' -NativeMaps $Maps -Snapshots:$Snapshots
    $Report.nativeTwoMap.evidence = $Evidence
    if ($ProcessError) {
        $Evidence.status = 'failed'
        $Evidence.processError = $ProcessError
    }
    if ($Evidence.status -cne 'passed') { throw 'Native two-map worker validation failed. See nativeTwoMap.evidence and the worker logs.' }
    $Report.nativeTwoMap.stage = 'native two-map worker IPC complete'
    if ($Snapshots) { return 'coop_two_map_native_snapshots_passed' }
    return 'coop_two_map_native_combat_passed'
}

function Invoke-CoopTwoMapProbe {
    param([string] $Program, [string] $Workspace, [int] $Timeout)

    $Report.import.stage = 'two-map worker IPC'
    $Arguments = @(New-CoopTwoMapArguments $Report.import)
    $ProcessError = $null
    try { $null = Invoke-CheckpointStep 'coop-two-map' $Program $Arguments $Workspace $Timeout }
    catch { $ProcessError = $_.Exception.Message }
    $Logs = @(foreach ($Name in 'stdout', 'stderr') {
        $Path = Join-Path $Bundle "logs/coop-two-map.$Name.log"
        if (Test-Path -LiteralPath $Path -PathType Leaf) { [IO.File]::ReadAllText($Path) } else { '' }
    })
    $Evidence = Get-CoopTwoMapEvidence $Logs[0] $Logs[1] $Report.import
    $Report.import.twoMap = $Evidence
    if ($ProcessError) {
        $Evidence.status = 'failed'
        $Evidence.processError = $ProcessError
    }
    if ($Evidence.status -cne 'passed') { throw 'The two-map worker IPC check failed. See import.twoMap and both coop-two-map logs.' }
    $Report.import.stage = 'two-map worker IPC complete'
    return 'coop_two_map_ipc_passed'
}


function Get-CoopGameplayEvidence {
    param([string] $Log, [string] $WorkerLog, [string] $Map)
    $Evidence = [ordered] @{ status = 'failed'; error = $null; map = $Map; actors = @(); mapCapture = $null }
    $Records = [regex]::Matches($Log, '(?m)^COOP-003 native gameplay phase=verified actor=([01]) body=(\d+) generation=([1-9]\d*) tick=([1-9]\d*) pid=([1-9]\d*)\r?$')
    $Ready = [regex]::Escape("COOP-003 map worker ready: map=$Map clients=0")
    if ($Records.Count -ne 2 -or $WorkerLog -cnotmatch "(?m)^$Ready\r?$") {
        $Evidence.error = 'Expected both native actor checks and a clientless worker.'
        return $Evidence
    }
    for ($Index = 0; $Index -lt 2; ++$Index) {
        $Fields = $Records[$Index].Groups
        if ([int] $Fields[1].Value -ne $Index -or [uint16] $Fields[2].Value -eq 65535) {
            $Evidence.error = 'The native actors were missing or out of order.'
            return $Evidence
        }
        $Evidence.actors += [ordered] @{
            body = [uint16] $Fields[2].Value; generation = [uint32] $Fields[3].Value
            tick = [uint32] $Fields[4].Value; workerPid = [uint64] $Fields[5].Value
        }
    }
    $First, $Second = $Evidence.actors
    if ($First.body -eq $Second.body -or $First.workerPid -ne $Second.workerPid -or $First.tick -ge $Second.tick) {
        $Evidence.error = 'Expected two distinct bodies from ordered ticks on the same worker.'
        return $Evidence
    }
    $Captures = [regex]::Matches($Log, '(?m)^COOP-003 native map gameplay phase=verified tick=([1-9]\d*) first=(\d+) second=(\d+) remaining_tick=([1-9]\d*) pid=([1-9]\d*)\r?$')
    if ($Captures.Count -ne 1 -or $Captures[0].Index -le $Records[1].Index) {
        $Evidence.error = 'Expected one verified map capture after the individual actor checks.'
        return $Evidence
    }
    $Fields = $Captures[0].Groups
    $Tick = [uint32] $Fields[1].Value
    $RemainingTick = [uint32] $Fields[4].Value
    if ([uint16] $Fields[2].Value -ne $First.body -or [uint16] $Fields[3].Value -ne $Second.body -or
        [uint64] $Fields[5].Value -ne $First.workerPid -or $Tick -le $Second.tick -or $RemainingTick -le $Tick) {
        $Evidence.error = 'The map capture must contain the same bodies and show a later post-fence tick on the same worker.'
        return $Evidence
    }
    $Evidence.mapCapture = [ordered] @{ tick = $Tick; remainingTick = $RemainingTick; workerPid = $First.workerPid }
    $Evidence.status = 'ready'
    return $Evidence
}

function Invoke-CoopNativeGameplayProbe {
    param([string] $Program, [string] $Engine, [string] $Runtime, [string[]] $Maps, [int] $Timeout)
    $Report.nativeTwoMap.stage = 'native worker gameplay IPC'
    $ProcessError = $null
    try {
        $null = Invoke-CheckpointStep 'coop-worker-gameplay' $Program (@('--native-gameplay', $Engine) + $Maps) $Runtime $Timeout
    }
    catch { $ProcessError = $_.Exception.Message }
    Copy-CoopNativeWorkerLogs $Runtime
    $LogPath = Join-Path $Bundle 'logs/coop-worker-gameplay.stdout.log'
    $Log = if (Test-Path -LiteralPath $LogPath) { [IO.File]::ReadAllText($LogPath) } else { '' }
    $WorkerLogs = @(Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-gameplay-0-1-*.log' |
        ForEach-Object { [IO.File]::ReadAllText($_.FullName) })
    $Evidence = Get-CoopGameplayEvidence $Log ($WorkerLogs -join "`n") $Maps[0]
    $Report.nativeTwoMap.evidence = $Evidence
    if ($ProcessError) {
        $Evidence.status = 'failed'
        $Evidence.processError = $ProcessError
    }
    if ($Evidence.status -cne 'ready') { throw 'Native worker gameplay validation failed. See nativeTwoMap.evidence and the worker logs.' }
    $Report.nativeTwoMap.stage = 'native worker gameplay IPC complete'
    return 'coop_worker_gameplay_passed'
}
