#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopRenderedLan.ps1')
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopRenderedTravel.ps1')

$Map = 'mp_coop_source'
$FirstLog = @'
COOP-003 rendered LAN phase=loaded map=mp_coop_source version=1.0 profile=1 epoch=9 body=7 generation=8 lease=1 world=45 world_epoch=1 worker=0 incarnation=1
COOP-003 rendered LAN phase=baseline-body owner=1 body=7 generation=8 x=0.000 z=1.000
COOP-003 rendered LAN phase=ready profile=1 epoch=9 body=7 generation=8 baseline=1 barrier=1 tick=20
COOP-003 rendered LAN phase=presenting profile=1
COOP-003 rendered LAN phase=motion owner=1 body=7 generation=8 tick=30
COOP-003 rendered LAN phase=motion owner=1 body=9 generation=10 tick=49
'@
$SecondLog = @'
COOP-003 rendered LAN phase=loaded map=mp_coop_source version=1.0 profile=2 epoch=10 body=9 generation=10 lease=1 world=45 world_epoch=1 worker=0 incarnation=1
COOP-003 rendered LAN phase=baseline-body owner=2 body=7 generation=8 x=0.000 z=2.000
COOP-003 rendered LAN phase=baseline-body owner=2 body=9 generation=10 x=0.000 z=1.000
COOP-003 rendered LAN phase=ready profile=2 epoch=10 body=9 generation=10 baseline=2 barrier=2 tick=40
COOP-003 rendered LAN phase=presenting profile=2
COOP-003 rendered LAN phase=motion owner=2 body=7 generation=8 tick=51
'@
function Assert-Result([bool] $Passed, [string] $Text) {
    if (!$Passed) { throw $Text }
}
$First = Get-CoopRenderedReady $FirstLog $Map
$Second = Get-CoopRenderedReady $SecondLog $Map
Assert-Result ($First -and $Second -and $First.body -eq 7 -and $Second.body -eq 9) 'Each client must have loaded, bound and taken a render turn.'
Assert-Result (!(Get-CoopRenderedReady ($FirstLog.Replace('phase=presenting', 'phase=missing')) $Map)) 'Readiness alone does not establish a rendered frame.'
Assert-Result (!(Get-CoopRenderedReady ($FirstLog.Replace('phase=ready profile=1 epoch=9 body=7 generation=8', 'phase=ready profile=1 epoch=9 body=7 generation=5')) $Map)) 'Readiness must match the granted body generation.'
Assert-Result ((Get-CoopRenderedMotion $FirstLog $First $Second) -eq 49 -and (Get-CoopRenderedMotion $SecondLog $Second $First) -eq 51) 'Movement evidence must use the other client body.'
Assert-Result (@(Get-CoopRenderedMotion ($SecondLog.Replace('body=7 generation=8 tick=51', 'body=7 generation=7 tick=51')) $Second $First).Count -eq 0) 'A retired generation cannot prove movement.'
Assert-Result (Test-CoopRenderedLateBaseline $FirstLog $SecondLog $First $Second) 'The late baseline must include the first survivor after movement.'
Assert-Result (!(Test-CoopRenderedLateBaseline $FirstLog ($SecondLog.Replace('body=7 generation=8 x=0.000 z=2.000', 'body=7 generation=8 x=0.000 z=1.000')) $First $Second)) 'Two default spawn poses cannot prove a late baseline.'
$DifferentWorld = Get-CoopRenderedReady ($SecondLog.Replace('world=45', 'world=46')) $Map
Assert-Result (!(Test-CoopRenderedLateBaseline $FirstLog $SecondLog $First $DifferentWorld)) 'Baseline evidence must be scoped to one world and worker.'
$Arguments = New-CoopRenderedClientArguments 40100 '10000000000000000000000000000001'
Assert-Result (($Arguments -join '|') -ceq '-r2|-coop_rendered_lan_probe|-start|client(coop/127.0.0.1:40100/10000000000000000000000000000001)') 'The checkpoint uses the actual rendered client entry point.'
function New-TravelScope([string] $Map, [int] $Epoch, [int] $Body, [int] $Generation, [int] $Lease, [int] $Worker, [int] $Baseline) {
    @"
COOP-003 rendered LAN phase=loaded map=$Map version=1.0 profile=1 epoch=$Epoch body=$Body generation=$Generation lease=$Lease world=45 world_epoch=1 worker=$Worker incarnation=1
COOP-003 rendered LAN phase=ready profile=1 epoch=$Epoch body=$Body generation=$Generation baseline=$Baseline barrier=$Baseline tick=20
COOP-003 rendered LAN phase=presenting profile=1
"@
}
$Maps = @($Map, 'mp_coop_target')
$Workers = @'
COOP-003 coordinator phase=worker-started map=0 incarnation=1 pid=101
COOP-003 coordinator phase=worker-started map=1 incarnation=1 pid=102
COOP-003 coordinator phase=ready port=40100 workers=2
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=0 incarnation=1 lease=1 epoch=9
COOP-003 coordinator phase=assigned peer=42 transport=10 profile=2 life=1 map=0 incarnation=1 lease=1 epoch=10
COOP-003 coordinator phase=portal-requested source=0 destination=1 arrival=2 profile=1
'@
$ReunionHost = $Workers + "`n" + @'
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=1 incarnation=1 lease=2 epoch=10
COOP-003 coordinator phase=portal-requested source=1 destination=0 arrival=3 profile=1
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=0 incarnation=1 lease=3 epoch=11
'@
$RollbackHost = $Workers + "`n" + @'
COOP-003 coordinator phase=checkpoint-pre-commit profile=1 life=1 source=0 incarnation=1 lease=1 destination=1 destination_incarnation=1
COOP-003 coordinator phase=worker-exchange-failed map=1 incarnation=1
COOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=0 incarnation=1 lease=3 epoch=10
'@
$RecoveryHost = $Workers + "`n" + @'
COOP-003 coordinator phase=checkpoint-post-commit profile=1 life=1 destination=1 incarnation=1 lease=2 arrival=2
COOP-003 coordinator phase=worker-exchange-failed map=1 incarnation=1
COOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1
COOP-003 coordinator phase=worker-started map=1 incarnation=2 pid=103
COOP-003 coordinator phase=worker-replaced map=1 incarnation=2
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=1 incarnation=2 lease=3 epoch=10
COOP-003 coordinator phase=portal-requested source=1 destination=0 arrival=3 profile=1
COOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=0 incarnation=1 lease=4 epoch=11
'@
$Target = (New-TravelScope $Maps[1] 10 7 8 2 1 1) + "`nCOOP-003 rendered LAN phase=motion owner=1 body=7 generation=8 tick=25"
$AtSource = (New-TravelScope $Map 11 7 11 3 0 3) + "`nCOOP-003 rendered LAN phase=motion owner=1 body=9 generation=10 tick=81"
$ReunionClient = @($FirstLog, $Target, $AtSource) -join "`n"
$RollbackClient = @($FirstLog, $AtSource.Replace('epoch=11', 'epoch=10')) -join "`n"
$ReplicaEvents = @'
COOP-003 rendered LAN phase=retire owner=2 epoch=10 body=7 generation=8
COOP-003 rendered LAN phase=motion owner=2 body=9 generation=10 tick=63
COOP-003 rendered LAN phase=spawn owner=2 epoch=10 body=7 generation=11
COOP-003 rendered LAN phase=motion owner=2 body=9 generation=10 tick=81
COOP-003 rendered LAN phase=motion owner=2 body=7 generation=11 tick=83
'@
$Stayer = @($SecondLog, $ReplicaEvents) -join "`n"
$Evidence = Get-CoopTravelEvidence $ReunionHost $ReunionClient $Stayer $Maps
Assert-Result ($Evidence -and $Evidence.traveller.Count -eq 3 -and $Evidence.stayer.baseline -eq 2) 'The traveller rejoins on its original transport while B keeps its baseline.'
$Evidence = Get-CoopTravelEvidence $RollbackHost $RollbackClient $Stayer $Maps -Scenario Rollback
Assert-Result ($Evidence -and $Evidence.traveller.Count -eq 2 -and $Evidence.fault.destination -eq 1) 'A confirmed destination exit before commit yields a fresh source assignment on the same connection.'
foreach ($InvalidHost in @(
    $ReunionHost.Replace('transport=9 profile=1 life=1 map=1', 'transport=12 profile=1 life=1 map=1'),
    $ReunionHost.Replace('peer=41 transport=9 profile=1 life=1 map=1', 'peer=55 transport=9 profile=1 life=1 map=1'),
    $ReunionHost.Replace('life=1 map=0 incarnation=1 lease=3', 'life=2 map=0 incarnation=1 lease=3'),
    $ReunionHost.Replace('source=1 destination=0', 'source=0 destination=1'),
    $ReunionHost.Replace('lease=3 epoch=11', 'lease=2 epoch=11'),
    $ReunionHost.Replace('lease=3 epoch=11', 'lease=3 epoch=9')
)) {
    Assert-Result (!(Get-CoopTravelEvidence $InvalidHost $ReunionClient $Stayer $Maps)) 'Changed transport, life, route, or assignment scope invalidates reunion evidence.'
}
foreach ($InvalidStayer in @(
    $Stayer.Replace('phase=retire owner=2 epoch=10', 'phase=retire owner=2 epoch=11'),
    $Stayer.Replace('body=9 generation=10 tick=63', 'body=7 generation=8 tick=63'),
    $Stayer.Replace('phase=spawn owner=2 epoch=10 body=7 generation=11', 'phase=spawn owner=2 epoch=10 body=7 generation=8'),
    $Stayer.Replace('body=7 generation=11 tick=83', 'body=7 generation=8 tick=83'),
    ($Stayer + "`n" + $SecondLog)
)) {
    Assert-Result (!(Get-CoopTravelEvidence $ReunionHost $ReunionClient $InvalidStayer $Maps)) 'B must retire the original actor, move while split, and see the replacement on its original ready scope.'
}
$NoTargetMove = $ReunionClient.Replace('body=7 generation=8 tick=25', 'body=9 generation=10 tick=25')
Assert-Result (!(Get-CoopTravelEvidence $ReunionHost $NoTargetMove $Stayer $Maps)) 'Source movement with reused body IDs cannot stand in for destination movement.'
Assert-Result (!(Get-CoopTravelEvidence $ReunionHost ($ReunionClient + "`nCOOP-003 rendered LAN phase=disconnected") $Stayer $Maps)) 'A disconnect invalidates the run even after reunion.'
foreach ($InvalidRollback in @(
    $RollbackHost.Replace('phase=checkpoint-pre-commit', 'phase=worker-failed'),
    $RollbackHost.Replace('phase=worker-stop-confirmed map=1', 'phase=worker-stop-confirmed map=0'),
    $RollbackHost.Replace('phase=worker-stop-confirmed map=1 incarnation=1', 'phase=worker-stop-confirmed map=1 incarnation=2'),
    $RollbackHost.Replace('phase=worker-stop-confirmed map=1 incarnation=1', 'phase=worker-exchange-failed map=1 incarnation=1'),
    ($RollbackHost.Replace("`nCOOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1", '') + "`nCOOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1"),
    ($RollbackHost + "`nCOOP-003 coordinator phase=worker-exchange-failed map=0 incarnation=1"),
    ($RollbackHost + "`nCOOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=1 incarnation=1 lease=4 epoch=11")
)) {
    Assert-Result (!(Get-CoopTravelEvidence $InvalidRollback $RollbackClient $Stayer $Maps -Scenario Rollback)) 'Rollback requires the named destination process to exit before reassignment and forbids a destination assignment.'
}
$RecoveredTarget = $Target.Replace('lease=2', 'lease=3').Replace('incarnation=1', 'incarnation=2')
$RecoveryClient = @($FirstLog, $RecoveredTarget, $AtSource.Replace('lease=3', 'lease=4')) -join "`n"
$Evidence = Get-CoopTravelEvidence $RecoveryHost $RecoveryClient $Stayer $Maps -Scenario Recovery
Assert-Result ($Evidence -and $Evidence.traveller[1].incarnation -eq 2 -and $Evidence.stayer.baseline -eq 2 -and
    $Evidence.fault.committedLease -eq 2 -and $Evidence.fault.replacementPid -eq 103) 'Post-commit recovery uses a fresh destination process and reassigns the original connection.'
foreach ($InvalidRecovery in @(
    $RecoveryHost.Replace('phase=checkpoint-post-commit', 'phase=checkpoint-pre-commit'),
    $RecoveryHost.Replace('lease=2 arrival=2', 'lease=2 arrival=1'),
    $RecoveryHost.Replace('lease=2 arrival=2', 'lease=3 arrival=2'),
    $RecoveryHost.Replace('incarnation=2 pid=103', 'incarnation=2 pid=102'),
    $RecoveryHost.Replace('phase=worker-replaced map=1 incarnation=2', 'phase=worker-replaced map=1 incarnation=1'),
    $RecoveryHost.Replace('phase=worker-stop-confirmed map=1 incarnation=1', 'phase=worker-stop-confirmed map=1 incarnation=2'),
    $RecoveryHost.Replace('map=1 incarnation=2 lease=3 epoch=10', 'map=1 incarnation=1 lease=3 epoch=10'),
    $RecoveryHost.Replace('transport=9 profile=1 life=1 map=1 incarnation=2', 'transport=12 profile=1 life=1 map=1 incarnation=2'),
    ($RecoveryHost.Replace("`nCOOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1", '') +
        "`nCOOP-003 coordinator phase=worker-stop-confirmed map=1 incarnation=1"),
    ($RecoveryHost + "`nCOOP-003 coordinator phase=assigned peer=41 transport=9 profile=1 life=1 map=1 incarnation=1 lease=2 epoch=10")
)) {
    Assert-Result (!(Get-CoopTravelEvidence $InvalidRecovery $RecoveryClient $Stayer $Maps -Scenario Recovery)) 'Recovery rejects a wrong commit, process, assignment, or event order.'
}
Assert-Result (!(Get-CoopTravelEvidence $RecoveryHost $ReunionClient $Stayer $Maps -Scenario Recovery)) 'The recovered client must render and bind the replacement incarnation.'
Assert-Result (!(Get-CoopTravelEvidence $RecoveryHost $RecoveryClient ($Stayer + "`n" + $SecondLog) $Maps -Scenario Recovery)) 'The staying client must retain its original baseline during recovery.'
$TravelArguments = @(New-CoopTravelCoordinatorArguments 'C:\W0 build\xrServerCLI.exe' $Maps @(2, 3))
$RollbackArguments = @(New-CoopTravelCoordinatorArguments 'C:\W0 build\xrServerCLI.exe' $Maps @(2, 3) -Scenario Rollback)
$RecoveryArguments = @(New-CoopTravelCoordinatorArguments 'C:\W0 build\xrServerCLI.exe' $Maps @(2, 3) -Scenario Recovery)
$Expected = '--listen|127.0.0.1|0|--run-for-ms|360000|--map-version|1.0|--portal|mp_coop_source:exit_to_target:mp_coop_target:2|--portal|mp_coop_target:exit_to_source:mp_coop_source:3|"C:\W0 build\xrServerCLI.exe"|mp_coop_source|mp_coop_target'
Assert-Result (($TravelArguments -join '|') -ceq $Expected) 'The checkpoint must pass both real portal routes, in order, and quote the server path.'
Assert-Result (($RollbackArguments -join '|') -ceq $Expected.Replace('1.0|--portal', '1.0|--checkpoint-rollback|--portal')) 'Only the rollback run injects the pre-commit fault.'
Assert-Result (($RecoveryArguments -join '|') -ceq $Expected.Replace('1.0|--portal', '1.0|--checkpoint-recovery|--portal')) 'Only the recovery run injects the post-commit fault.'

& {
    $Temp = Join-Path ([IO.Path]::GetTempPath()) "coop-rendered-travel-$([guid]::NewGuid().ToString('N'))"
    try {
        foreach ($Case in @('Reunion', 'Rollback', 'Recovery', 'MissingReplacementSample')) {
            $Scenario = if ($Case -eq 'MissingReplacementSample') { 'Recovery' } else { $Case }
            $Runtime = Join-Path $Temp "runtime-$Case"
            $Bundle = Join-Path $Temp "bundle-$Case"
            $DestLog = if ($Scenario -eq 'Recovery') { $RecoveredTarget } else { $Target }
            $FinalTraveller = switch ($Scenario) { 'Rollback' { $RollbackClient } 'Recovery' { $RecoveryClient } default { $ReunionClient } }
            $FinalHost = switch ($Scenario) { 'Rollback' { $RollbackHost } 'Recovery' { $RecoveryHost } default { $ReunionHost } }
            $SourceTiming = 'COOP-003 coordinator phase=map-ipc map=0 incarnation=1 samples=400 total_ns=14000000000 max_ns=50000000'
            $DestTiming = switch ($Scenario) {
                'Reunion' { 'COOP-003 coordinator phase=map-ipc map=1 incarnation=1 samples=80 total_ns=240000000 max_ns=7000000' }
                'Recovery' { "COOP-003 coordinator phase=map-ipc map=1 incarnation=1 samples=0 total_ns=0 max_ns=0`nCOOP-003 coordinator phase=map-ipc map=1 incarnation=2 samples=80 total_ns=240000000 max_ns=7000000" }
                default { 'COOP-003 coordinator phase=map-ipc map=1 incarnation=1 samples=0 total_ns=0 max_ns=0' }
            }
            $WorkerResources = @{
                'coop-native-coordinator-45-0' = 'COOP-003 map worker resources: map=mp_coop_source pid=101 startup_ms=1473 working_set_bytes=4294967296 peak_working_set_bytes=5368709120'
                'coop-native-coordinator-45-1' = 'COOP-003 map worker resources: map=mp_coop_target pid=102 startup_ms=2711 working_set_bytes=450887680 peak_working_set_bytes=469762048'
                'coop-native-coordinator-45-1-2' = 'COOP-003 map worker resources: map=mp_coop_target pid=103 startup_ms=1817 working_set_bytes=335544320 peak_working_set_bytes=369098752'
            }
            $Journal = New-Item -ItemType Directory -Path (Join-Path $Runtime 'coop-survivors-45') -Force
            Set-Content -LiteralPath (Join-Path $Journal.FullName '1-1.ctj') -Value 'fixture'
            Set-Content -LiteralPath (Join-Path $Journal.FullName '2-1.ctj') -Value 'fixture'
            $null = New-Item -ItemType Directory -Path (Join-Path $Bundle 'logs') -Force
            $Report = [ordered] @{ nativeTwoMap = @{ stage = '' }; runtime = $null }
            $State = @{ phase = 'source'; children = @(); cleaned = $false }
            function Start-W0Process($Name, $Program, $Arguments, $Runtime, $UserSettings, [switch] $Standalone) {
                $Entry = @{ name = $Name; pid = 801 + $State.children.Count; stdout = "logs/$Name"; arguments = $Arguments }
                $Process = @{ HasExited = $false; ExitCode = 0 }
                $Child = [pscustomobject] @{ process = $Process; entry = $Entry; root = $Name }
                $State.children += $Child
                $Report.runtime.processes += $Entry
                return $Child
            }
            function Get-W0EngineLog($Runtime, $Root) { return $Root }
            function Get-W0Log($Path) {
                switch -CaseSensitive ($Path) {
                    'client-a' {
                        if ($State.phase -eq 'split') { return "$FirstLog`n$DestLog" }
                        if ($State.phase -eq 'reunion') { return $FinalTraveller }
                        return $FirstLog
                    }
                    'client-b' {
                        if ($State.phase -eq 'split') { return "$SecondLog`n$(($ReplicaEvents -split '\r?\n')[0..1] -join "`n")" }
                        if ($State.phase -eq 'reunion') { return $Stayer }
                        return $SecondLog
                    }
                    default {
                        if ($Path -cmatch '^coop-native-coordinator-45-([01])(?:-2)?$') {
                            return "COOP-003 map worker ready: map=$($Maps[[int] $Matches[1]]) clients=0`r`n$($WorkerResources[$Path])`r`n"
                        }
                        if ($State.children[0].process.HasExited) { return "$FinalHost`n$DestTiming`n$SourceTiming`nCOOP-003 coordinator phase=stopped" }
                        return $FinalHost
                    }
                }
            }
            function Wait-W0Evidence($Name, $Seconds, $Condition, $Children) {
                switch -Wildcard ($Name) {
                    '*destination assignment' { $State.phase = 'split' }
                    '*recovered source assignment' { $State.phase = 'reunion' }
                    'same-connection*' { $State.phase = 'reunion' }
                    '*operator confirms*' { return }
                    'both clients close' {
                        $State.children[1].process.HasExited = $true
                        $State.children[2].process.HasExited = $true
                    }
                    'coordinator and worker shutdown' {
                        $State.children[0].process.HasExited = $true
                        $State.children[0].process.ExitCode = [int] ($Scenario -ne 'Reunion')
                    }
                }
                Assert-Result ([bool] (& $Condition)) "The scripted fixture did not satisfy $Name."
            }
            function Complete-W0Processes($Children, $Runtime) { $State.cleaned = $Children.Count -eq 3 }
            function Copy-CoopNativeWorkerLogs($Runtime) {
                Set-Content -LiteralPath (Join-Path $Bundle 'logs/coop-native-coordinator-fixture.log') -Value 'worker log fixture'
            }
            $Config = @{ serverTimeoutSeconds = 120; clientTimeoutSeconds = 180 }
            if ($Case -eq 'MissingReplacementSample') {
                $WorkerResources.Remove('coop-native-coordinator-45-1-2')
                $Failure = try {
                    $null = Invoke-CoopRenderedTravelCheckpoint $Runtime $Maps @(2, 3) $Temp $Config -Scenario $Scenario
                }
                catch { $_.Exception.Message }
                Assert-Result ($Failure -clike '*startup and working set*coop-native-coordinator-45-1-2*' -and $State.cleaned -and
                    (Test-Path -LiteralPath (Join-Path $Bundle 'logs/coop-native-coordinator-fixture.log'))) 'Missing replacement data must identify the failed worker and retain the collected logs.'
                continue
            }
            $Actual = Invoke-CoopRenderedTravelCheckpoint $Runtime $Maps @(2, 3) $Temp $Config -Scenario $Scenario
            $Expected = "coop_rendered_$($Scenario.ToLowerInvariant())_passed"
            Assert-Result ($Actual -ceq $Expected -and $State.cleaned -and $Report.runtime.evidence.landmarksObserved) 'The runner must finish the selected path and collect its three owned processes.'
            Assert-Result (Test-Path -LiteralPath (Join-Path $Bundle 'coop-survivors-45/1-1.ctj')) 'The runner must retain the traveller journal in the results bundle.'
            Assert-Result ($Report.runtime.evidence.Contains('workerStartup')) 'The runner must collect native startup and working set for each worker incarnation.'
            $Startup = $Report.runtime.evidence.workerStartup
            Assert-Result ($Startup.Count -eq $Report.runtime.evidence.workers.Count -and $Startup[0].map -eq 0 -and
                $Startup[0].incarnation -eq 1 -and $Startup[0].pid -eq 101 -and $Startup[0].startupMs -eq 1473 -and
                $Startup[0].workingSetBytes -eq 4294967296 -and $Startup[0].peakWorkingSetBytes -eq 5368709120) 'The source record must preserve the identity, duration and 64-bit memory counts.'
            Assert-Result ($Startup[1].map -eq 1 -and $Startup[1].incarnation -eq 1 -and $Startup[1].pid -eq 102 -and
                $Startup[1].startupMs -eq 2711 -and $Startup[1].workingSetBytes -eq 450887680 -and
                $Startup[1].peakWorkingSetBytes -eq 469762048) 'Even a destination that was stopped before serving clients must retain its startup sample.'
            if ($Scenario -eq 'Recovery') {
                Assert-Result ($Startup[2].map -eq 1 -and $Startup[2].incarnation -eq 2 -and $Startup[2].pid -eq 103 -and
                    $Startup[2].startupMs -eq 1817 -and $Startup[2].workingSetBytes -eq 335544320 -and
                    $Startup[2].peakWorkingSetBytes -eq 369098752) 'The replacement must retain its own startup sample.'

                $Replacement = $Report.runtime.evidence.workers[2]
                $Line = $WorkerResources['coop-native-coordinator-45-1-2']
                foreach ($BadLog in @(
                    '',
                    $WorkerResources['coop-native-coordinator-45-1'],
                    $Line.Replace('map=mp_coop_target', 'map=mp_coop_source'),
                    $Line.Replace('startup_ms=1817', 'startup_ms=0'),
                    $Line.Replace('working_set_bytes=335544320', 'working_set_bytes=0'),
                    $Line.Replace('peak_working_set_bytes=369098752', 'peak_working_set_bytes=335544319'),
                    $Line.Replace('peak_working_set_bytes=369098752', 'peak_working_set_bytes=18446744073709551616'),
                    "$Line`r`n$Line",
                    "$Line`r`nCOOP-003 map worker resources: truncated"
                )) {
                    Assert-Result (!(Get-CoopTravelWorkerStartupEvidence $BadLog $Replacement $Maps[1])) 'A startup sample must be complete, unique, in range and for the exact worker.'
                }
            }
            Assert-Result ($Report.runtime.evidence.Contains('mapGameplayIpc')) 'The runner must collect map gameplay IPC timing after coordinator shutdown.'
            $Timing = $Report.runtime.evidence.mapGameplayIpc
            Assert-Result ($Timing.Count -eq $Report.runtime.evidence.workers.Count -and $Timing[0].map -eq 0 -and
                $Timing[0].incarnation -eq 1 -and $Timing[0].pid -eq 101 -and $Timing[0].samples -eq 400 -and
                $Timing[0].totalNs -eq 14000000000 -and $Timing[0].meanNs -eq 35000000 -and $Timing[0].maxNs -eq 50000000) 'The source report must retain the full timing values and exact worker identity.'
            if ($Scenario -ne 'Reunion') {
                Assert-Result ($Timing[1].pid -eq 102 -and $Timing[1].samples -eq 0 -and $null -eq $Timing[1].meanNs) 'An unused destination has no observed IPC latency.'
            }
            if ($Scenario -ne 'Rollback') {
                $DestinationPid = if ($Scenario -eq 'Recovery') { 103 } else { 102 }
                Assert-Result ($Timing[-1].map -eq 1 -and $Timing[-1].pid -eq $DestinationPid -and
                    $Timing[-1].samples -eq 80 -and $Timing[-1].meanNs -eq 3000000) 'The destination timing must select the worker that served the traveller.'
            }
            $FinalEvidenceLog = "$FinalHost`n$DestTiming`n$SourceTiming`nCOOP-003 coordinator phase=stopped"
            foreach ($InvalidTiming in @(
                $FinalEvidenceLog.Replace($SourceTiming, ''),
                $FinalEvidenceLog.Replace($SourceTiming, "$SourceTiming`n$SourceTiming"),
                $FinalEvidenceLog.Replace($SourceTiming, $SourceTiming.Replace('map=0 incarnation=1', 'map=0 incarnation=2')),
                $FinalEvidenceLog.Replace($SourceTiming, $SourceTiming.Replace('samples=400 total_ns=14000000000 max_ns=50000000', 'samples=0 total_ns=0 max_ns=0')),
                $FinalEvidenceLog.Replace($SourceTiming, $SourceTiming.Replace('max_ns=50000000', 'max_ns=34999999')),
                $FinalEvidenceLog.Replace($SourceTiming, $SourceTiming.Replace('total_ns=14000000000', 'total_ns=4')),
                $FinalEvidenceLog.Replace($SourceTiming, $SourceTiming.Replace('total_ns=14000000000', 'total_ns=bogus'))
            )) {
                Assert-Result (!(Get-CoopTravelIpcEvidence $InvalidTiming $Report.runtime.evidence)) 'The timing report must reject missing, duplicate, foreign or inconsistent records.'
            }
            if ($Scenario -ne 'Reunion') {
                $UnexpectedSample = $FinalEvidenceLog.Replace('samples=0 total_ns=0 max_ns=0', 'samples=1 total_ns=5 max_ns=5')
                Assert-Result (!(Get-CoopTravelIpcEvidence $UnexpectedSample $Report.runtime.evidence)) 'The failed worker was never assigned to either client.'
            }
        }
    }
    finally {
        if (Test-Path -LiteralPath $Temp) { Remove-Item -LiteralPath $Temp -Recurse -Force }
    }
}
Write-Host 'COOP-003 two-map LAN travel evidence checks passed'
Write-Host 'COOP-003 rendered LAN checkpoint evidence checks passed'
