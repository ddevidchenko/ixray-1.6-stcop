#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Scripts = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows'
. (Join-Path $Scripts 'CoopRenderedLan.ps1')
. (Join-Path $Scripts 'CoopRenderedStalkers.ps1')

function Assert-Result([bool] $Passed, [string] $Message) {
    if (!$Passed) { throw $Message }
}

$Map = 'mp_w1_stalker_duel'
$FirstLog = @"
COOP-003 rendered LAN phase=loaded map=mp_w1_stalker_duel version=1.0 profile=1 epoch=9 body=7 generation=8 lease=1 world=45 world_epoch=1 worker=0 incarnation=1
COOP-003 rendered LAN phase=ready profile=1 epoch=9 body=7 generation=8 baseline=1 barrier=1 tick=20
COOP-003 rendered LAN phase=presenting profile=1
COOP-005a stalker draw owner=1 epoch=9 body=40 generation=4 life=4 tick=22 dead=0 pose=241837fe
COOP-005a stalker draw owner=1 epoch=9 body=40 generation=4 life=4 tick=30 dead=1 pose=86e21a42
COOP-005a stalker draw owner=1 epoch=9 body=40 generation=4 life=4 tick=41 dead=1 pose=63da4f09
"@
$SecondLog = @"
COOP-003 rendered LAN phase=loaded map=mp_w1_stalker_duel version=1.0 profile=2 epoch=10 body=9 generation=10 lease=1 world=45 world_epoch=1 worker=0 incarnation=1
COOP-005a stalker baseline owner=2 epoch=10 body=40 generation=4 life=4 dead=1
COOP-003 rendered LAN phase=ready profile=2 epoch=10 body=9 generation=10 baseline=2 barrier=2 tick=39
COOP-003 rendered LAN phase=presenting profile=2
COOP-005a stalker draw owner=2 epoch=10 body=40 generation=4 life=4 tick=41 dead=1 pose=63da4f09
"@

$First = Get-CoopRenderedReady $FirstLog $Map
$Second = Get-CoopRenderedReady $SecondLog $Map
$Death = Get-CoopStalkerDeath $FirstLog $First
Assert-Result ($Death -and $Death.tick -eq 30 -and $Death.aliveTick -eq 22 -and $Death.body -eq 40) 'The first client must submit a living stalker and later a corpse from the same life to the world renderer.'
$Evidence = Get-CoopStalkerEvidence $FirstLog $SecondLog $First $Second $Death
Assert-Result ($Evidence -and $Evidence.sharedTick -eq 41 -and $Evidence.pose -ceq '63da4f09') 'The late baseline and the matching committed corpse submitted by both renderers must be verified.'

$WithoutAlive = $FirstLog -replace '(?m)^.*tick=22 dead=0.*\r?\n', ''
Assert-Result (!(Get-CoopStalkerDeath $WithoutAlive $First)) 'A corpse alone cannot prove a transition.'
$OtherBirth = $FirstLog.Replace('generation=4 life=4 tick=22', 'generation=3 life=3 tick=22')
Assert-Result (!(Get-CoopStalkerDeath $OtherBirth $First)) 'Slot reuse cannot impersonate the living stalker.'
$OutOfOrder = $FirstLog.Replace('tick=22 dead=0', 'tick=32 dead=0').Replace('tick=41 dead=1', 'tick=31 dead=1')
Assert-Result (!(Get-CoopStalkerDeath $OutOfOrder $First)) 'An older corpse tick cannot prove a death after the living sample.'
$WrongEpoch = $SecondLog.Replace('owner=2 epoch=10 body=40 generation=4 life=4 tick=41', 'owner=2 epoch=9 body=40 generation=4 life=4 tick=41')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $WrongEpoch $First $Second $Death)) 'A prior connection cannot prove the late client rendered the corpse.'
$DifferentPose = $SecondLog.Replace('63da4f09', '63da4f10')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $DifferentPose $First $Second $Death)) 'Both clients must submit the same committed pose at the same tick.'
$DifferentTick = $SecondLog.Replace('tick=41 dead=1', 'tick=42 dead=1')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $DifferentTick $First $Second $Death)) 'Equal poses on different ticks are insufficient.'
$DifferentLife = $SecondLog.Replace('generation=4 life=4 tick=41', 'generation=4 life=5 tick=41')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $DifferentLife $First $Second $Death)) 'A mismatching life ID invalidates a draw.'
$WithoutBaselineCorpse = $SecondLog.Replace('life=4 dead=1', 'life=4 dead=0')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $WithoutBaselineCorpse $First $Second $Death)) 'A live baseline followed by a corpse does not prove a late corpse baseline.'
$DifferentWorkerLog = $SecondLog.Replace('incarnation=1', 'incarnation=2')
$DifferentWorker = Get-CoopRenderedReady $DifferentWorkerLog $Map
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $DifferentWorkerLog $First $DifferentWorker $Death)) 'Evidence cannot cross map-worker incarnations.'
$EarlyJoinLog = $SecondLog.Replace('barrier=2 tick=39', 'barrier=2 tick=28')
$EarlyJoin = Get-CoopRenderedReady $EarlyJoinLog $Map
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $EarlyJoinLog $First $EarlyJoin $Death)) 'The second client must synchronize after the death.'
$NotDrawn = $SecondLog.Replace('stalker draw', 'stalker applied')
Assert-Result (!(Get-CoopStalkerEvidence $FirstLog $NotDrawn $First $Second $Death)) 'Receiving a snapshot alone is insufficient.'
$WorkerReady = 'COOP-003 map worker ready: map=mp_w1_stalker_duel clients=0'
Assert-Result (Test-CoopStalkerWorker $WorkerReady $Map) 'The checkpoint also verifies the native worker started without gameplay peers.'
Assert-Result (!(Test-CoopStalkerWorker ($WorkerReady + [Environment]::NewLine + '[SteamNetServer] created on port 5445') $Map)) 'The native worker may not open a second listener.'

function Test-CheckpointRun {
    param([bool] $FailBeforeDeath)

    $Run = @{ started = @(); deathVerified = $false; cleaned = 0; copied = 0 }
    $Report = @{ runtime = @{} }
    $Bundle = 'fixture-bundle'
    $Config = @{ runSeconds = 900; serverTimeoutSeconds = 5; clientTimeoutSeconds = 5; encounterTimeoutSeconds = 5
        sharedPoseTimeoutSeconds = 5; observationTimeoutSeconds = 5 }

    function Start-W0Process($Name, $Program, $Arguments, $Runtime, $UserSettings, [switch] $Standalone) {
        if ($Name -eq 'client-b') {
            Assert-Result $Run.deathVerified 'The late guest cannot launch before the living-to-dead draw evidence.'
        }
        if ($Name -ne 'coordinator') {
            Assert-Result ($Arguments -contains '-coop_rendered_stalker_probe' -and $UserSettings -contains 'rs_device_active on') 'Both rendered processes use the draw probe and stay active across focus changes.'
        }
        $Run.started += $Name
        [pscustomobject] @{ root = $Name; entry = @{ stdout = 'coordinator-output' } }
    }
    function Get-W0EngineLog($Runtime, $Root) { return $Root }
    function Get-W0Log($Path) {
        if ($Path -like '*coordinator-output') { return 'COOP-003 coordinator phase=ready port=40100 workers=1' }
        if ($Path -eq 'client-a') { return $FirstLog }
        if ($Path -eq 'client-b') { return $SecondLog }
        if ($Path -eq 'worker') { return $WorkerReady }
        throw "Unexpected log path $Path"
    }
    function Wait-W0Evidence($Name, $Seconds, $Condition, $Children) {
        if ($Name -like 'operator*') {
            Assert-Result ($Report.runtime.automated.sharedTick -eq 41) 'Automated evidence must precede the separate human check.'
            return
        }
        if ($Name -like '*living and dead*' -and $FailBeforeDeath) { throw 'Fixture did not die.' }
        Assert-Result ([bool] (& $Condition)) "Missing fixture evidence for $Name."
        if ($Name -like '*living and dead*') { $Run.deathVerified = $true }
    }
    function Complete-W0Processes($Children, $Runtime) { $Run.cleaned = $Children.Count }
    function Copy-CoopNativeWorkerLogs($Runtime) { ++$Run.copied }
    function Get-ChildItem($LiteralPath, [switch] $File, $Filter) { [pscustomobject] @{ FullName = 'worker' } }

    if (!$FailBeforeDeath) {
        $Result = Invoke-CoopRenderedStalkerCheckpoint 'runtime' $Map 'bin' $Config
        Assert-Result ($Result -ceq 'coop_rendered_stalkers_passed' -and $Report.runtime.visualObservation -ceq 'confirmed' -and
            $Report.runtime.automated.clientlessWorker -and $Run.cleaned -eq 3 -and $Run.copied -eq 1) 'The passing runner records distinct visual and automated outcomes and collects every process.'
    }
    else {
        $Failed = $false
        try { $null = Invoke-CoopRenderedStalkerCheckpoint 'runtime' $Map 'bin' $Config }
        catch {
            if ($_.Exception.Message -cne 'Fixture did not die.') { throw }
            $Failed = $true
        }
        Assert-Result ($Failed -and $Run.started.Count -eq 2 -and $Run.cleaned -eq 2 -and $Run.copied -eq 1 -and
            $Report.runtime.visualObservation -ceq 'pending') 'An incomplete encounter preserves native and client logs and never starts the late guest.'
    }
}
Test-CheckpointRun $false
Test-CheckpointRun $true
Write-Host 'Rendered stalker evidence checks passed.'
