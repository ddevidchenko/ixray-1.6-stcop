#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopTwoMap.ps1')

$Import = @{
    payloadDirectory = (Join-Path ([IO.Path]::GetTempPath()) 'extracted Anomaly/fixture')
    evidence = @{ maps = @(
        @{ map = 'l01_escape'; status = 'compatible'; aiNodes = 10; arrivals = @(@{ destination = 'k00_marsh'; levelNode = 15 }) }
        @{ map = 'k00_marsh'; status = 'compatible'; aiNodes = 20; arrivals = @(@{ destination = 'l01_escape'; levelNode = 4 }) }
    ) }
}
$Log = @'
COOP-003 split source_pid=10 target_pid=11
COOP-003 reunion passed
COOP-003 fault before-commit stopped_pid=21 exit=1 recovery_pid=20 recovery_map=0
COOP-003 fault after-commit stopped_pid=31 exit=1 recovery_pid=32 recovery_map=1
COOP-003 two-map IPC checks passed
'@
$Workers = @'
COOP-003 worker map=0 incarnation=1 grid_nodes=10 collision_faces=6
COOP-003 worker map=1 incarnation=1 grid_nodes=20 collision_faces=8
COOP-003 worker map=1 incarnation=2 grid_nodes=20 collision_faces=8
'@
$Failures = [Collections.Generic.List[string]]::new()
function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

$Arguments = @(New-CoopTwoMapArguments $Import)
Assert-Result (($Arguments -join '|') -ceq (@('--maps', (Join-Path $Import.payloadDirectory 'levels/l01_escape'), '4',
    (Join-Path $Import.payloadDirectory 'levels/k00_marsh'), '15') -join '|')) 'The worker gets both staged map directories and each incoming arrival node without shell splitting.'
$Evidence = Get-CoopTwoMapEvidence $Log $Workers $Import
Assert-Result ($Evidence.status -ceq 'passed' -and @($Evidence.faults).Count -eq 2 -and @($Evidence.workers).Count -eq 3) 'A successful checkpoint retains both faults and all loaded worker incarnations.'
foreach ($Case in @(
    $Log.Replace('target_pid=11', 'target_pid=10'),
    $Log.Replace('stopped_pid=31 exit=1', 'stopped_pid=31 exit=0'),
    $Log.Replace('recovery_pid=32 recovery_map=1', 'recovery_pid=31 recovery_map=1'),
    $Log.Replace('recovery_pid=32 recovery_map=1', 'recovery_pid=32 recovery_map=0'),
    $Log.Replace('COOP-003 reunion passed', ''),
    ($Log + "`nCOOP-003 two-map IPC checks passed")
)) {
    Assert-Result ((Get-CoopTwoMapEvidence $Case $Workers $Import).status -ceq 'failed') 'A success marker cannot hide invalid process identity, a missing reunion, or the wrong recovery.'
}
Assert-Result ((Get-CoopTwoMapEvidence $Log ($Workers.Replace('grid_nodes=20', 'grid_nodes=21')) $Import).status -ceq 'failed') 'A worker must open the same native grid that preflight checked.'
Assert-Result ((Get-CoopTwoMapEvidence $Log ($Workers.Replace('map=1 incarnation=2', 'map=0 incarnation=2')) $Import).status -ceq 'failed') 'The replacement must load the committed map with a fresh incarnation.'

$NativeMaps = @('mp_coop_source', 'mp_coop_target')
$NativeSource = 'COOP-003 native combat map=mp_coop_source pid=10'
$NativeTarget = 'COOP-003 native combat map=mp_coop_target pid=11'
$NativeLog = $Log.Replace('COOP-003 reunion passed', "$NativeSource`n$NativeTarget`nCOOP-003 reunion passed")
$NativeEvidence = Get-CoopTwoMapEvidence $NativeLog '' -NativeMaps $NativeMaps
Assert-Result ($NativeEvidence.status -ceq 'passed' -and @($NativeEvidence.combat).Count -eq 2) 'The native run requires fighting evidence for each live split worker.'
foreach ($InvalidNative in @(
    $Log,
    $NativeLog.Replace($NativeTarget, $NativeSource),
    $NativeLog.Replace('map=mp_coop_target pid=11', 'map=mp_coop_target pid=10'),
    $NativeLog.Replace('map=mp_coop_target pid=11', 'map=mp_other pid=11'),
    ($NativeLog.Replace($NativeTarget, '') + "`n$NativeTarget")
)) {
    Assert-Result ((Get-CoopTwoMapEvidence $InvalidNative '' -NativeMaps $NativeMaps).status -ceq 'failed') 'Native evidence must identify distinct split workers on the requested maps before reunion.'
}

$Incomplete = $Import.Clone()
$Incomplete.evidence = @{ maps = @($Import.evidence.maps[0]) }
$Rejected = $false
try { $null = New-CoopTwoMapArguments $Incomplete }
catch { $Rejected = $true }
Assert-Result $Rejected 'A probe cannot run against a preflight that omitted one map.'
$EarlyPass = "COOP-003 two-map IPC checks passed`n" + ($Log -replace '(?m)^COOP-003 two-map IPC checks passed$', '')
Assert-Result ((Get-CoopTwoMapEvidence $EarlyPass $Workers $Import).status -ceq 'failed') 'The verdict only follows completed recovery evidence.'

$RoundTrip = 'COOP-003 native snapshot phase=round-trip source_pid=10 target_pid=11 money=19023 items=3'
$BeforeSnapshot = 'COOP-003 native snapshot phase=before-commit source_pid=21 target_pid=20 money=19023 items=3'
$AfterSnapshot = 'COOP-003 native snapshot phase=after-commit source_pid=31 target_pid=32 money=19023 items=3'
$SourcePose = 'COOP-003 native pose phase=source-restored pid=20'
$DestinationPose = 'COOP-003 native pose phase=destination-arrival pid=32'
$SnapshotLog = $Log.Replace('COOP-003 reunion passed', "$RoundTrip`nCOOP-003 reunion passed").
    Replace('COOP-003 fault before-commit', "$SourcePose`n$BeforeSnapshot`nCOOP-003 fault before-commit").
    Replace('COOP-003 fault after-commit', "$DestinationPose`n$AfterSnapshot`nCOOP-003 fault after-commit")
$SnapshotEvidence = Get-CoopTwoMapEvidence $SnapshotLog '' -NativeMaps $NativeMaps -Snapshots
Assert-Result ($SnapshotEvidence.status -ceq 'passed' -and @($SnapshotEvidence.snapshots).Count -eq 3) 'Snapshot evidence includes transfer, source recovery, and destination recovery.'
Assert-Result ($SnapshotEvidence.Contains('poseOutcome') -and $SnapshotEvidence.poseOutcome -ceq 'ready') 'The checkpoint verifies the recovered live pose on both sides of the commit.'
$MissingPose = Get-CoopTwoMapEvidence ($SnapshotLog.Replace($SourcePose, 'COOP-003 native pose phase=missing')) '' -NativeMaps $NativeMaps -Snapshots
Assert-Result ($MissingPose.status -ceq 'failed' -and $MissingPose.Contains('poseOutcome') -and $MissingPose.poseOutcome -ceq 'missing') 'A pose-free survivor snapshot identifies the test-only revision.'
foreach ($InvalidSnapshot in @(
    $SnapshotLog.Replace($RoundTrip, ''),
    $SnapshotLog.Replace($BeforeSnapshot, $BeforeSnapshot.Replace('target_pid=20', 'target_pid=21')),
    $SnapshotLog.Replace($AfterSnapshot, $AfterSnapshot.Replace('items=3', 'items=2')),
    $SnapshotLog.Replace($RoundTrip, 'COOP-003 native snapshot phase=missing'),
    $SnapshotLog.Replace($AfterSnapshot, '') + "`n$AfterSnapshot",
    $SnapshotLog.Replace($SourcePose, ''),
    $SnapshotLog.Replace($SourcePose, $SourcePose.Replace('pid=20', 'pid=21')),
    $SnapshotLog.Replace($DestinationPose, '') + "`n$DestinationPose"
)) {
    Assert-Result ((Get-CoopTwoMapEvidence $InvalidSnapshot '' -NativeMaps $NativeMaps -Snapshots).status -ceq 'failed') 'The snapshot checkpoint rejects absent, incorrect or out-of-order state evidence.'
}

$Written = @'
COOP-003 restart phase=saved cut=before map=0 coordinator=17 source=21 target=22
COOP-003 restart phase=saved cut=after map=1 coordinator=17 source=23 target=24
'@
$Recovered = @'
COOP-003 restart phase=recovered cut=before map=0 coordinator=18 worker=25 incarnation=2
COOP-003 restart phase=recovered cut=after map=1 coordinator=18 worker=26 incarnation=2
'@
$RestartEvidence = Get-CoopRestartEvidence $Written $Recovered
Assert-Result ($RestartEvidence.status -ceq 'ready' -and @($RestartEvidence.recoveries).Count -eq 2) 'A coordinator restart must recover the correct map for both cut points.'
Assert-Result ((Get-CoopRestartEvidence 'COOP-003 restart phase=missing' '').status -ceq 'missing') 'The test-only coordinator reports its missing durable record.'
foreach ($Invalid in @(
    $Recovered.Replace('cut=before map=0', 'cut=before map=1'),
    $Recovered.Replace('coordinator=18', 'coordinator=17'),
    $Recovered.Replace('worker=25', 'worker=21'),
    $Recovered.Replace('incarnation=2', 'incarnation=1'),
    ($Recovered -replace '(?m)^.*cut=after.*$', '')
)) {
    Assert-Result ((Get-CoopRestartEvidence $Written $Invalid).status -ceq 'failed') 'Recovery must bind the durable choice to a new coordinator and worker.'
}

$ListenerLog = @'
COOP-003 coordinator phase=ready port=32123 workers=2
COOP-003 coordinator GNS peers connected=2
COOP-003 coordinator phase=stopped
'@
$ListenerWorkers = @'
COOP-003 map worker ready: map=mp_coop_source clients=0
COOP-003 map worker ready: map=mp_coop_target clients=0
'@
Assert-Result ((Get-CoopListenerEvidence $ListenerLog $ListenerWorkers $NativeMaps).status -ceq 'ready') 'One coordinator listener serves both peer connections while the two native workers run.'
Assert-Result ((Get-CoopListenerEvidence 'COOP-003 coordinator phase=listener-missing' '' $NativeMaps).status -ceq 'missing') 'The test-only build reports the absent listener.'
Assert-Result ((Get-CoopListenerEvidence ($ListenerLog + "`nCOOP-003 coordinator phase=ready port=12345 workers=2") $ListenerWorkers $NativeMaps).status -ceq 'failed') 'A second public listener cannot pass.'
Assert-Result ((Get-CoopListenerEvidence $ListenerLog ($ListenerWorkers.Replace('clients=0', 'clients=1')) $NativeMaps).status -ceq 'failed') 'Native workers must stay private.'
Assert-Result ((Get-CoopListenerEvidence $ListenerLog ($ListenerWorkers + "`n- [SteamNetServer] created on port 31234") $NativeMaps).status -ceq 'failed') 'Opening a worker listener is a regression.'

$AdmissionLog = $ListenerLog.Replace('COOP-003 coordinator phase=stopped', @'
COOP-003 coordinator admission phase=verified first=1 second=2 replay=1 duplicate-rejected=1
COOP-003 coordinator phase=stopped
'@)
$ActorLines = @'
COOP-003 worker survivor restored: map=0 profile=1 life=1 lease=1 body=42 clients=0
COOP-003 worker survivor restored: map=0 profile=2 life=1 lease=1 body=43 clients=0
'@
Assert-Result ((Get-CoopAdmissionEvidence $AdmissionLog ($ListenerWorkers + "`n" + $ActorLines) $NativeMaps).status -ceq 'ready') 'Two distinct profile grants match two native actor restores.'
Assert-Result ((Get-CoopAdmissionEvidence 'COOP-003 coordinator admission phase=missing' '' $NativeMaps).status -ceq 'missing') 'The test-only build reports the absent join path.'
foreach ($Invalid in @(
    ($ActorLines + "`n" + ($ActorLines -split '\r?\n')[0]),
    $ActorLines.Replace('body=43', 'body=42'),
    $ActorLines.Replace('profile=2', 'profile=3'),
    $ActorLines.Replace('map=0 profile=2', 'map=1 profile=2'),
    $ActorLines.Replace('clients=0', 'clients=1')
)) {
    Assert-Result ((Get-CoopAdmissionEvidence $AdmissionLog ($ListenerWorkers + "`n" + $Invalid) $NativeMaps).status -ceq 'failed') 'Duplicate, mismatched and wrong-worker restores fail the checkpoint.'
}

$ReplicationLine = 'COOP-003 coordinator replication phase=verified first=1 second=2 capture=43 watermark=2'
$ReplicationLog = @"
COOP-003 coordinator phase=ready port=40100 workers=1
COOP-003 coordinator GNS peers connected=2
$ReplicationLine
COOP-003 coordinator phase=stopped
"@
$ReplicationWorkerLog = @'
COOP-003 map worker ready: map=mp_coop_source clients=0
COOP-003 worker survivor restored: map=0 profile=1 life=1 lease=1 body=12 clients=0
COOP-003 worker survivor restored: map=0 profile=2 life=1 lease=1 body=13 clients=0
'@
$SeenReplication = Get-CoopReplicationEvidence $ReplicationLog $ReplicationWorkerLog $NativeMaps[0]
Assert-Result ($SeenReplication.status -ceq 'ready' -and $SeenReplication.actors.Count -eq 2 -and $SeenReplication.captureTick -eq 43) 'The coordinator checkpoint retains both native bodies and the late baseline tick.'
foreach ($Bad in @(
    $ReplicationLog.Replace($ReplicationLine, ''),
    $ReplicationLog.Replace('workers=1', 'workers=2'),
    $ReplicationLog.Replace('second=2', 'second=1'),
    $ReplicationLog.Replace('watermark=2', 'watermark=0')
)) {
    Assert-Result ((Get-CoopReplicationEvidence $Bad $ReplicationWorkerLog $NativeMaps[0]).status -ceq 'failed') 'A missing or mismatched replication result cannot pass.'
}
Assert-Result ((Get-CoopReplicationEvidence $ReplicationLog ($ReplicationWorkerLog.Replace('body=13', 'body=12')) $NativeMaps[0]).status -ceq 'failed') 'Two distinct authoritative bodies are required.'

$GameplayLog = @'
COOP-003 native gameplay phase=verified actor=0 body=4 generation=11 tick=62 pid=50
COOP-003 native gameplay phase=verified actor=1 body=5 generation=12 tick=75 pid=50
'@
$MapGameplayRecord = 'COOP-003 native map gameplay phase=verified tick=85 first=4 second=5 remaining_tick=97 pid=50'
$GameplayLog += "`n$MapGameplayRecord"
$GameplayWorkerLog = 'COOP-003 map worker ready: map=mp_coop_source clients=0'
$GameplayEvidence = Get-CoopGameplayEvidence $GameplayLog $GameplayWorkerLog $NativeMaps[0]
Assert-Result ($GameplayEvidence.status -ceq 'ready' -and $GameplayEvidence.actors.Count -eq 2) 'The gameplay checkpoint proves two different live bodies answered on one clientless worker.'
foreach ($Bad in @(
    $GameplayLog.Replace('body=5', 'body=4'),
    $GameplayLog.Replace('tick=75', 'tick=62'),
    $GameplayLog.Replace('tick=75 pid=50', 'tick=75 pid=51')
)) {
    Assert-Result ((Get-CoopGameplayEvidence $Bad $GameplayWorkerLog $NativeMaps[0]).status -ceq 'failed') 'Duplicate actor, tick or mismatched process evidence cannot pass.'
}
Assert-Result ((Get-CoopGameplayEvidence $GameplayLog ($GameplayWorkerLog.Replace('clients=0', 'clients=1')) $NativeMaps[0]).status -ceq 'failed') 'The worker log must prove clientless startup.'
Assert-Result ($GameplayEvidence.Contains('mapCapture') -and $GameplayEvidence.mapCapture.tick -eq 85 -and $GameplayEvidence.mapCapture.remainingTick -eq 97) 'The checkpoint retains the shared tick and the first post-fence roster evidence.'
foreach ($BadBatch in @(
    $GameplayLog.Replace($MapGameplayRecord, ''),
    $GameplayLog.Replace('first=4 second=5', 'first=4 second=6'),
    $GameplayLog.Replace('remaining_tick=97', 'remaining_tick=85'),
    $GameplayLog.Replace('tick=85 first=', 'tick=75 first='),
    $GameplayLog.Replace('remaining_tick=97 pid=50', 'remaining_tick=97 pid=51')
)) {
    Assert-Result ((Get-CoopGameplayEvidence $BadBatch $GameplayWorkerLog $NativeMaps[0]).status -ceq 'failed') 'Missing, stale or mismatched map capture evidence cannot pass.'
}


$Bundle = Join-Path ([IO.Path]::GetTempPath()) ('coop-two-map-' + [guid]::NewGuid().ToString('N'))
try {
    $null = [IO.Directory]::CreateDirectory((Join-Path $Bundle 'logs'))
    $Report = @{ import = $Import }
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-two-map' -and $Program -ceq 'CoopWorkerProbe.exe' -and $Directory -ceq $Bundle -and $Timeout -eq 180 -and
            $Steps[2] -ceq '4' -and $Steps[4] -ceq '15') 'The checkpoint runs the built probe with the paired arrival nodes and a process deadline.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-two-map.stdout.log') -Value $Log
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-two-map.stderr.log') -Value $Workers
        if ($FailedProcess) { throw 'Synthetic process failure after output.' }
    }
    $FailedProcess = $false
    $Result = Invoke-CoopTwoMapProbe 'CoopWorkerProbe.exe' $Bundle 180
    Assert-Result ($Result -ceq 'coop_two_map_ipc_passed' -and $Report.import.twoMap.status -ceq 'passed') 'The Windows wrapper records parsed successful evidence.'
    $FailedProcess = $true
    $Rejected = $false
    try { $null = Invoke-CoopTwoMapProbe 'CoopWorkerProbe.exe' $Bundle 180 }
    catch { $Rejected = $true }
    Assert-Result ($Rejected -and $Report.import.twoMap.status -ceq 'failed' -and $Report.import.twoMap.faults.Count -eq 2) 'A process failure cannot pass, and the runner retains partial evidence.'

    $Report.nativeTwoMap = @{ stage = 'fixture preflight'; evidence = $null }
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-two-map-native' -and $Program -ceq 'CoopWorkerProbe.exe' -and
            $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            ($Steps -join '|') -ceq '--native|isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'The native coordinator receives the built engine and both staged map names as distinct arguments.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-two-map-native.stdout.log') -Value $NativeLog
    }
    $Result = Invoke-CoopNativeTwoMapProbe 'CoopWorkerProbe.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420
    Assert-Result ($Result -ceq 'coop_two_map_native_combat_passed' -and $Report.nativeTwoMap.evidence.combat.Count -eq 2) 'The wrapper distinguishes native gameplay from the donor-data result.'

    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result (($Steps -join '|') -ceq '--native-snapshots|isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'Snapshot validation selects the walk-only native probe.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-two-map-native.stdout.log') -Value $SnapshotLog
    }
    $Result = Invoke-CoopNativeTwoMapProbe 'CoopWorkerProbe.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420 -Snapshots
    Assert-Result ($Result -ceq 'coop_two_map_native_snapshots_passed' -and $Report.nativeTwoMap.evidence.snapshotOutcome -ceq 'ready') 'The wrapper reports native snapshot evidence separately.'

    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-listener' -and $Program -ceq 'TestCoopCoordinator.exe' -and $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            ($Steps -join '|') -ceq '--native|isolated binary/CoopCoordinator.exe|isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'The listener checkpoint runs the standalone coordinator and stages both maps in the same working directory.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-listener.stdout.log') -Value $ListenerLog
        foreach ($Map in $NativeMaps) {
            $WorkerLogs = Join-Path $Bundle "coop-native-coordinator-$Map/logs"
            $null = [IO.Directory]::CreateDirectory($WorkerLogs)
            Set-Content -LiteralPath (Join-Path $WorkerLogs 'worker.log') -Value "COOP-003 map worker ready: map=$Map clients=0"
        }
    }
    $Result = Invoke-CoopNativeListenerProbe 'TestCoopCoordinator.exe' 'isolated binary/CoopCoordinator.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420
    Assert-Result ($Result -ceq 'coop_coordinator_listener_passed' -and $Report.nativeTwoMap.evidence.port -eq 32123) 'The runner collects separate worker logs and verifies the single coordinator port.'

    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-admission' -and $Program -ceq 'TestCoopCoordinator.exe' -and $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            ($Steps -join '|') -ceq '--native-admission|isolated binary/CoopCoordinator.exe|isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'The admission checkpoint selects the duplicate-join scenario with the staged native worker.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-admission.stdout.log') -Value $AdmissionLog
        Add-Content -LiteralPath (Join-Path $Bundle 'coop-native-coordinator-mp_coop_source/logs/worker.log') -Value $ActorLines
    }
    $Result = Invoke-CoopNativeListenerProbe 'TestCoopCoordinator.exe' 'isolated binary/CoopCoordinator.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420 -Admission
    Assert-Result ($Result -ceq 'coop_coordinator_admission_passed' -and $Report.nativeTwoMap.evidence.actors.Count -eq 2) 'The runner records the two verified native survivor bodies.'

    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-replication' -and $Program -ceq 'TestCoopCoordinator.exe' -and
            $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            ($Steps -join '|') -ceq '--native-replication|isolated binary/CoopCoordinator.exe|isolated binary/xrServerCLI.exe|mp_coop_source') 'The replication probe receives exactly the source map.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-replication.stdout.log') -Value $ReplicationLog
        $WorkerLogs = Join-Path $Bundle 'coop-native-coordinator-replication-0/logs'
        $null = [IO.Directory]::CreateDirectory($WorkerLogs)
        Set-Content -LiteralPath (Join-Path $WorkerLogs 'worker.log') -Value $ReplicationWorkerLog
    }
    Get-ChildItem -LiteralPath (Join-Path $Bundle 'logs') -File -Filter 'coop-native-coordinator-*' | Remove-Item -Force
    Get-ChildItem -LiteralPath $Bundle -Directory -Filter 'coop-native-coordinator-*' | Remove-Item -Recurse -Force
    $Result = Invoke-CoopNativeListenerProbe 'TestCoopCoordinator.exe' 'isolated binary/CoopCoordinator.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420 -Replication
    Assert-Result ($Result -ceq 'coop_coordinator_replication_passed' -and $Report.nativeTwoMap.evidence.actors.Count -eq 2) 'The runner publishes native replication evidence.'

    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        Assert-Result ($Name -ceq 'coop-worker-gameplay' -and $Program -ceq 'CoopWorkerProbe.exe' -and
            $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            ($Steps -join '|') -ceq '--native-gameplay|isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'Gameplay uses a separately bounded native actor probe.'
        Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-worker-gameplay.stdout.log') -Value $GameplayLog
        $WorkerLogs = Join-Path $Bundle 'coop-native-gameplay-0-1/logs'
        $null = [IO.Directory]::CreateDirectory($WorkerLogs)
        Set-Content -LiteralPath (Join-Path $WorkerLogs 'worker.log') -Value $GameplayWorkerLog
        if ($FailedGameplayProcess) { throw 'Synthetic gameplay process failure.' }
    }
    $FailedGameplayProcess = $false
    $Result = Invoke-CoopNativeGameplayProbe 'CoopWorkerProbe.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420
    Assert-Result ($Result -ceq 'coop_worker_gameplay_passed' -and $Report.nativeTwoMap.evidence.actors.Count -eq 2) 'The runner publishes native gameplay and actor evidence.'
    $FailedGameplayProcess = $true
    $Rejected = $false
    try { $null = Invoke-CoopNativeGameplayProbe 'CoopWorkerProbe.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420 }
    catch { $Rejected = $true }
    Assert-Result ($Rejected -and $Report.nativeTwoMap.evidence.status -ceq 'failed') 'A failed gameplay process takes precedence over emitted success evidence.'

    $Stages = [Collections.Generic.List[string]]::new()
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Steps, [string] $Directory, [int] $Timeout) {
        $Stages.Add($Steps[1])
        Assert-Result ($Name -ceq "coop-restart-$($Steps[1])" -and $Directory -ceq $Bundle -and $Timeout -eq 420 -and
            $Steps[0] -ceq '--native-journal' -and $Steps[2] -ceq (Join-Path $Bundle 'restart-journals') -and
            ($Steps[3..5] -join '|') -ceq 'isolated binary/xrServerCLI.exe|mp_coop_source|mp_coop_target') 'Each coordinator receives the same isolated journal directory and map pair.'
        $Output = if ($Steps[1] -ceq 'write') { $Written } else { $Recovered }
        Set-Content -LiteralPath (Join-Path $Bundle "logs/$Name.stdout.log") -Value $Output
    }
    $Result = Invoke-CoopNativeRestartProbe 'CoopWorkerProbe.exe' 'isolated binary/xrServerCLI.exe' $Bundle $NativeMaps 420
    Assert-Result ($Result -ceq 'coop_two_map_native_restart_passed' -and ($Stages -join '|') -ceq 'write|recover') 'The runner waits for the old coordinator before starting recovery.'
}
finally { Remove-Item -LiteralPath $Bundle -Recurse -Force }

if ($Failures.Count) { throw ($Failures -join [Environment]::NewLine) }
Write-Host 'COOP-003 two-map checkpoint evidence checks passed'

