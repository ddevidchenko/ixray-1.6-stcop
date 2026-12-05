#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopRenderedLan.ps1')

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
Write-Host 'COOP-003 rendered LAN checkpoint evidence checks passed'
