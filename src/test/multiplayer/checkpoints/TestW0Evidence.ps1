#Requires -Version 7.4

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/W0Evidence.ps1')
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/W0Runtime.ps1')

$Failures = [System.Collections.Generic.List[string]]::new()
function Assert-Result {
    param([bool] $Condition, [string] $Description)
    if (!$Condition) { $Failures.Add($Description) }
}

$AnomalyRunner = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/RunCheckpoint.ps1'
$InvalidAnomalyMode = $null
try { & $AnomalyRunner -Revision ('0' * 40) -Mode Portable -RuntimeCase MapWorkerAnomalyDamage }
catch { $InvalidAnomalyMode = $_.Exception.Message }
Assert-Result ($InvalidAnomalyMode -ceq '-RuntimeCase MapWorkerAnomalyDamage requires -Mode BaselineRuntime.') 'The anomaly probe runs only as a baseline runtime case.'

$AnomalyPrefix = 'COOP-004 worker anomaly damage: map=mp_w1_anomaly_damage'
$AnomalyAdvanced = "$AnomalyPrefix phase=advanced tick=2 clients=0"
$AnomalyBlowout = "$AnomalyPrefix phase=blowout tick=6 clients=0"
$AnomalyDamaged = "$AnomalyPrefix phase=damage tick=6 clients=0"
$AnomalyEvidence = "$AnomalyAdvanced`r`n$AnomalyBlowout`r`n$AnomalyDamaged"
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome $AnomalyEvidence 'mp_w1_anomaly_damage') -ceq 'ready') 'The collector accepts blowout damage on the same committed tick.'
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome "$AnomalyAdvanced`n$AnomalyDamaged" 'mp_w1_anomaly_damage') -ceq 'invalid') 'Damage without blowout does not prove the encounter.'
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome "$AnomalyAdvanced`n$AnomalyBlowout" 'mp_w1_anomaly_damage') -ceq 'pending') 'A blowout alone leaves damage pending.'
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome "$AnomalyAdvanced`n$AnomalyBlowout`n$AnomalyPrefix phase=missing tick=1202 clients=0" 'mp_w1_anomaly_damage') -ceq 'missing') 'The collector reports a committed deadline after blowout.'
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome ($AnomalyEvidence.Replace('clients=0', 'clients=1')) 'mp_w1_anomaly_damage') -ceq 'invalid') 'The anomaly evidence requires zero admitted clients.'
Assert-Result ((Get-W0WorkerAnomalyDamageOutcome "$AnomalyEvidence`n[SteamNetServer] created on port 50000" 'mp_w1_anomaly_damage') -ceq 'network_started') 'Listener startup invalidates the worker-only anomaly check.'

& {
    $Bundle = $PSScriptRoot
    $Report = @{ runtime = @{} }
    $Settings = @{ serverTimeoutSeconds = 120; stalkerNavigation = [pscustomobject] @{ serverOption = 'bots=1' } }
    function Start-W0Process($Name, $Executable, $Arguments, $Runtime) {
        Assert-Result ($Name -ceq 'server' -and [IO.Path]::GetFileName($Executable) -ceq 'xrServerCLI.exe') 'The anomaly checkpoint starts only the dedicated server.'
        Assert-Result ($Arguments.Count -eq 3 -and $Arguments[0] -ceq '-coop_map_worker_anomaly_damage_probe' -and
            $Arguments[1] -ceq '-start' -and $Arguments[2] -cmatch '^server\(mp_w1_anomaly_damage/deathmatch/.+/bots=1/coop_map_worker=1\)$') 'The anomaly runner enables navigation and worker mode with no client arguments.'
        return @{ entry = @{ stdout = 'fixture.stdout.log' } }
    }
    function Get-W0Log($Path) { return "W1 navigation: status=ready map=mp_w1_anomaly_damage`n$AnomalyEvidence" }
    function Wait-W0Evidence($Description, $Timeout, $Check, $Children) {
        Assert-Result ($Timeout -eq 120 -and (& $Check)) 'The anomaly runner requires navigation readiness and committed damage.'
    }
    function Complete-W0Processes($Children, $Runtime, [switch] $CaptureClientScreenshots) {
        Assert-Result ($Children.Count -eq 1 -and !$CaptureClientScreenshots) 'The anomaly runner cleans up its one worker.'
    }
    $Status = Invoke-W0Runtime $PSScriptRoot 'mp_w1_anomaly_damage' $Settings 'MapWorkerAnomalyDamage' $PSScriptRoot
    Assert-Result ($Status -ceq 'coop_worker_anomaly_damage_passed' -and $Report.runtime.startupPassed -and
        $Report.runtime.workerAnomalyDamage -ceq 'ready') 'The collector records the native anomaly result.'
}

$GrenadeRunner = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/RunCheckpoint.ps1'
$InvalidGrenadeMode = $null
try { & $GrenadeRunner -Revision ('0' * 40) -Mode Portable -RuntimeCase MapWorkerGrenade }
catch { $InvalidGrenadeMode = $_.Exception.Message }
Assert-Result ($InvalidGrenadeMode -ceq '-RuntimeCase MapWorkerGrenade requires -Mode BaselineRuntime.') 'The grenade probe runs only as a baseline runtime case.'

$GrenadePrefix = 'COOP-004 worker grenade: map=mp_w1_grenade'
$GrenadeArmed = "$GrenadePrefix phase=armed tick=12 clients=0"
$GrenadeExploded = "$GrenadePrefix phase=exploded tick=62 clients=0"
$GrenadeDamaged = "$GrenadePrefix phase=damage tick=63 clients=0"
$GrenadeEvidence = "$GrenadeArmed`r`n$GrenadeExploded`r`n$GrenadeDamaged"
Assert-Result ((Get-W0WorkerGrenadeOutcome $GrenadeEvidence 'mp_w1_grenade') -ceq 'ready') 'The exact fuse and delayed native blast prove the checkpoint.'
Assert-Result ((Get-W0WorkerGrenadeOutcome ($GrenadeEvidence.Replace('tick=63 ', 'tick=62 ')) 'mp_w1_grenade') -ceq 'ready') 'Damage can commit with detonation.'
foreach ($Wrong in @('tick=61 ', 'tick=63 ')) {
    Assert-Result ((Get-W0WorkerGrenadeOutcome ($GrenadeEvidence.Replace('tick=62 ', $Wrong)) 'mp_w1_grenade') -ceq 'invalid') 'An off-by-one fuse cannot pass the collector.'
}
Assert-Result ((Get-W0WorkerGrenadeOutcome "$GrenadeArmed`n$GrenadeDamaged" 'mp_w1_grenade') -ceq 'invalid') 'Damage cannot substitute for detonation evidence.'
Assert-Result ((Get-W0WorkerGrenadeOutcome "$GrenadeArmed`n$GrenadeExploded" 'mp_w1_grenade') -ceq 'pending') 'Detonation alone does not establish damage.'
Assert-Result ((Get-W0WorkerGrenadeOutcome "$GrenadeArmed`n$GrenadePrefix phase=missing tick=62 clients=0" 'mp_w1_grenade') -ceq 'missing') 'An armed fuse must detonate on the due tick.'
Assert-Result ((Get-W0WorkerGrenadeOutcome "$GrenadeArmed`n$GrenadeExploded`n$GrenadePrefix phase=missing tick=212 clients=0" 'mp_w1_grenade') -ceq 'missing') 'The blast has its own damage deadline.'
Assert-Result ((Get-W0WorkerGrenadeOutcome "$GrenadeArmed`n$GrenadePrefix phase=missing tick=61 clients=0" 'mp_w1_grenade') -ceq 'invalid') 'The collector rejects premature failure evidence.'
Assert-Result ((Get-W0WorkerGrenadeOutcome ($GrenadeEvidence.Replace('tick=63 ', 'tick=213 ')) 'mp_w1_grenade') -ceq 'invalid') 'The collector rejects damage beyond the blast deadline.'
Assert-Result ((Get-W0WorkerGrenadeOutcome ($GrenadeEvidence.Replace('clients=0', 'clients=1')) 'mp_w1_grenade') -ceq 'invalid') 'The evidence must remain clientless.'

& {
    $Bundle = $PSScriptRoot
    $Report = @{ runtime = @{} }
    $Settings = @{ serverTimeoutSeconds = 120; stalkerNavigation = [pscustomobject] @{ serverOption = 'bots=1' } }
    function Start-W0Process($Name, $Executable, $Arguments, $Runtime) {
        Assert-Result ($Name -ceq 'server' -and [IO.Path]::GetFileName($Executable) -ceq 'xrServerCLI.exe') 'The grenade checkpoint starts only the dedicated server.'
        Assert-Result ($Arguments.Count -eq 3 -and $Arguments[0] -ceq '-coop_map_worker_grenade_probe' -and
            $Arguments[1] -ceq '-start' -and $Arguments[2] -cmatch '^server\(mp_w1_grenade/deathmatch/.+/bots=1/coop_map_worker=1\)$') 'The runner supplies navigation and worker mode with no client arguments.'
        return @{ entry = @{ stdout = 'fixture.stdout.log' } }
    }
    function Get-W0Log($Path) { return "W1 navigation: status=ready map=mp_w1_grenade`n$GrenadeEvidence" }
    function Wait-W0Evidence($Description, $Timeout, $Check, $Children) {
        Assert-Result ($Timeout -eq 120 -and (& $Check)) 'The grenade runner requires navigation and a confirmed blast.'
    }
    function Complete-W0Processes($Children, $Runtime, [switch] $CaptureClientScreenshots) {
        Assert-Result ($Children.Count -eq 1 -and !$CaptureClientScreenshots) 'The grenade runner cleans up its one worker.'
    }
    $Status = Invoke-W0Runtime $PSScriptRoot 'mp_w1_grenade' $Settings 'MapWorkerGrenade' $PSScriptRoot
    Assert-Result ($Status -ceq 'coop_worker_grenade_passed' -and $Report.runtime.startupPassed -and
        $Report.runtime.workerGrenade -ceq 'ready') 'The collector records the native grenade result.'
}

$MutantRunner = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/RunCheckpoint.ps1'
$InvalidMutantMode = $null
try { & $MutantRunner -Revision ('0' * 40) -Mode Portable -RuntimeCase MapWorkerMutantMelee }
catch { $InvalidMutantMode = $_.Exception.Message }
Assert-Result ($InvalidMutantMode -ceq '-RuntimeCase MapWorkerMutantMelee requires -Mode BaselineRuntime.') 'The mutant melee checkpoint runs only as a baseline runtime case.'

$MutantPrefix = 'COOP-004 worker mutant melee: map=mp_w1_mutant_melee'
$MutantSeeded = "$MutantPrefix phase=seeded tick=10 clients=0"
$MutantSteered = "$MutantPrefix phase=steered tick=75 clients=0"
$MutantHit = "$MutantPrefix phase=melee tick=75 clients=0"
$MutantEvidence = "$MutantSeeded`r`n$MutantSteered`r`n$MutantHit"
Assert-Result ((Get-W0WorkerMutantMeleeOutcome $MutantEvidence 'mp_w1_mutant_melee') -ceq 'ready') 'Steering and measurable damage can commit on the same tick.'
Assert-Result ((Get-W0WorkerMutantMeleeOutcome "$MutantSeeded`n$MutantSteered" 'mp_w1_mutant_melee') -ceq 'pending') 'Movement alone does not establish a melee hit.'
Assert-Result ((Get-W0WorkerMutantMeleeOutcome "$MutantSeeded`n$MutantHit" 'mp_w1_mutant_melee') -ceq 'invalid') 'Damage without steering does not establish the encounter.'
Assert-Result ((Get-W0WorkerMutantMeleeOutcome "$MutantSeeded`n$MutantSteered`n$MutantPrefix phase=missing tick=1210 clients=0" 'mp_w1_mutant_melee') -ceq 'missing') 'An incomplete encounter can time out after it has steered.'
Assert-Result ((Get-W0WorkerMutantMeleeOutcome ($MutantEvidence.Replace('clients=0', 'clients=1')) 'mp_w1_mutant_melee') -ceq 'invalid') 'Each observation proves zero admitted clients.'
Assert-Result ((Get-W0WorkerMutantMeleeOutcome "$MutantEvidence`n[SteamNetServer] created on port 50000" 'mp_w1_mutant_melee') -ceq 'network_started') 'Listener startup invalidates the worker-only encounter.'

& {
    $Bundle = $PSScriptRoot
    $Report = @{ runtime = @{} }
    $Settings = @{ serverTimeoutSeconds = 120; stalkerNavigation = [pscustomobject] @{ serverOption = 'bots=1' } }
    function Start-W0Process($Name, $Executable, $Arguments, $Runtime) {
        Assert-Result ($Name -ceq 'server' -and [IO.Path]::GetFileName($Executable) -ceq 'xrServerCLI.exe') 'The checkpoint starts only the dedicated server.'
        Assert-Result ($Arguments.Count -eq 3 -and $Arguments[0] -ceq '-coop_map_worker_mutant_melee_probe' -and
            $Arguments[1] -ceq '-start' -and $Arguments[2] -cmatch '^server\(mp_w1_mutant_melee/deathmatch/.+/bots=1/coop_map_worker=1\)$') 'The checkpoint enables navigation and worker mode with no client arguments.'
        return @{ entry = @{ stdout = 'fixture.stdout.log' } }
    }
    function Get-W0Log($Path) { return "W1 navigation: status=ready map=mp_w1_mutant_melee`n$MutantEvidence" }
    function Wait-W0Evidence($Description, $Timeout, $Check, $Children) {
        Assert-Result ($Timeout -eq 120 -and (& $Check)) 'Native evidence and navigation must both be ready for the checkpoint.'
    }
    function Complete-W0Processes($Children, $Runtime, [switch] $CaptureClientScreenshots) {
        Assert-Result ($Children.Count -eq 1 -and !$CaptureClientScreenshots) 'The runner cleans up its one owned worker.'
    }
    $Status = Invoke-W0Runtime $PSScriptRoot 'mp_w1_mutant_melee' $Settings 'MapWorkerMutantMelee' $PSScriptRoot
    Assert-Result ($Status -ceq 'coop_worker_mutant_melee_passed' -and $Report.runtime.startupPassed -and
        $Report.runtime.workerMutantMelee -ceq 'ready') 'The collector records the native mutant result.'
}

$MapProbe = @'
COOP-003 rendered map probe: map=mp_atp phase=version-rejected
COOP-003 rendered map probe: map=mp_atp phase=cancelled
COOP-003 rendered map probe: map=mp_atp phase=reopened
COOP-003 rendered map probe: map=mp_atp phase=closed
'@
Assert-Result ((Get-W0RenderedMapOutcome $MapProbe 'mp_atp') -ceq 'ready') 'The standalone client proves version rejection, cancellation, reopening, and close.'
Assert-Result ((Get-W0RenderedMapOutcome 'COOP-003 rendered map probe: map=mp_atp phase=missing' 'mp_atp') -ceq 'missing') 'The test-only build records the absent map lifecycle.'
foreach ($Invalid in @(
    $MapProbe.Replace('phase=cancelled', 'phase=reopened'),
    $MapProbe.Replace('phase=version-rejected', 'phase=closed'),
    $MapProbe.Replace('mp_atp', 'wrong_map'),
    ($MapProbe + "`n[SteamNetClient] Connecting to server at 127.0.0.1:5445")
)) {
    Assert-Result ((Get-W0RenderedMapOutcome $Invalid 'mp_atp') -ceq 'failed') 'Missing, duplicated, misrouted or network-dependent evidence fails the standalone map probe.'
}

$ActorProbeLog = @'
COOP-003 actor presentation: map=mp_atp phase=staged first=11 second=12
COOP-003 actor presentation: map=mp_atp phase=bound body=11
COOP-003 actor presentation: map=mp_atp phase=pose-applied body=11
COOP-003 actor presentation: map=mp_atp phase=cleared
'@
Assert-Result ((Get-W0ActorPresentationOutcome $ActorProbeLog 'mp_atp') -ceq 'ready') 'Two rendered replicas precede one gated input binding and pose update.'
Assert-Result ((Get-W0ActorPresentationOutcome 'COOP-003 actor presentation: map=mp_atp phase=missing' 'mp_atp') -ceq 'missing') 'The test-only build identifies the absent presentation path.'
foreach ($InvalidActorLog in @(
    $ActorProbeLog.Replace('body=11', 'body=12'),
    $ActorProbeLog.Replace('second=12', 'second=11'),
    $ActorProbeLog.Replace('phase=pose-applied', 'phase=bound'),
    $ActorProbeLog.Replace('mp_atp', 'wrong_map'),
    ($ActorProbeLog + "`n[SteamNetClient] Connecting to server at 127.0.0.1:5445")
)) {
    Assert-Result ((Get-W0ActorPresentationOutcome $InvalidActorLog 'mp_atp') -ceq 'failed') 'A wrong map, actor, order or legacy connection fails the presentation checkpoint.'
}

& {
    $Bundle = 'bundle'
    $Report = @{ runtime = @{} }
    $ProbeFlag = '-coop_rendered_map_probe'
    $ProbeLog = $MapProbe
    function Start-W0Process {
        param($Name, $Executable, $Arguments, $Runtime, $UserSettings)
        Assert-Result ($Name -ceq 'rendered-map' -and $Executable -ceq (Join-Path 'bin' 'xrEngine.exe') -and $Runtime -ceq 'runtime' -and
            ($Arguments -join '|') -ceq "-r2|$ProbeFlag|-start|client(mp_atp)" -and
            ($UserSettings -join '|') -ceq 'rs_fullscreen 0') 'The standalone checkpoint opens the rendered client through the engine command line.'
        $Process = [pscustomobject] @{}
        Add-Member -InputObject $Process -MemberType ScriptMethod -Name WaitForExit -Value { param($Timeout) $Timeout -eq 90000 }
        return [pscustomobject] @{ process = $Process; entry = @{} }
    }
    function Complete-W0Processes {
        param($Children, $Runtime)
        Assert-Result ($Children.Count -eq 1 -and $Runtime -ceq 'runtime') 'Only the standalone client is owned by this checkpoint.'
        $Children[0].entry.engineLog = 'logs/rendered-map.engine.log'
        $Children[0].entry.exitCode = 0
    }
    function Get-W0Log {
        param($Path)
        Assert-Result ($Path -ceq (Join-Path 'bundle' 'logs/rendered-map.engine.log')) 'The runner reads the staged engine log after the client exits.'
        return $ProbeLog
    }
    $Result = Invoke-W0Runtime 'runtime' 'mp_atp' @{ clientTimeoutSeconds = 90 } 'RenderedMapLifecycle' 'bin'
    Assert-Result ($Result -ceq 'coop_rendered_map_lifecycle_passed' -and $Report.runtime.renderedMapLifecycle -ceq 'ready') 'The W0 runtime dispatches and records the rendered lifecycle check.'
    $ProbeFlag = '-coop_actor_presentation_probe'
    $ProbeLog = $ActorProbeLog
    $Result = Invoke-W0Runtime 'runtime' 'mp_atp' @{ clientTimeoutSeconds = 90 } 'ActorPresentation' 'bin'
    Assert-Result ($Result -ceq 'coop_actor_presentation_passed' -and $Report.runtime.actorPresentation -ceq 'ready') 'The shared launcher selects and records the independent actor test.'
}

$BindFailure = '[SteamNetServer] Failed to listen on port 5446'
$StartupFailure = 'Failed to start server.'
Assert-Result ((Get-W0ListenerOutcome $BindFailure 5446) -ceq 'pending') 'A low-level bind error needs a propagated startup failure.'
Assert-Result ((Get-W0ListenerOutcome "$BindFailure`n$StartupFailure" 5446) -ceq 'failed') 'An ordered bind and startup failure is the intended regression outcome.'
Assert-Result ((Get-W0ListenerOutcome "$StartupFailure`n$BindFailure" 5446) -ceq 'pending') 'A prior startup failure does not explain a later bind failure.'
Assert-Result ((Get-W0ListenerOutcome "${BindFailure}0`n$StartupFailure" 5446) -ceq 'pending') 'A port prefix is insufficient.'
Assert-Result ((Get-W0ListenerOutcome "$BindFailure`n$StartupFailure`nDM ready: role=server peer=1 pid=21" 5446) -ceq 'ready') 'A ready server contradicts the failed startup.'
$InternalJoin = '[SteamNetClient] Connecting to server at 127.0.0.1:5446'
Assert-Result ((Get-W0ListenerOutcome "$BindFailure`n$InternalJoin" 5446) -ceq 'continued') 'An internal client attempt after the bind error demonstrates continued startup.'
Assert-Result ((Get-W0ListenerOutcome "$InternalJoin`n$BindFailure" 5446) -ceq 'pending') 'Only an internal client attempt after the failed bind is evidence of continued startup.'

$MapTick1 = 'COOP-003 map tick: map=mp_atp tick=1 clients=0 admission=closed'
$MapTick2 = $MapTick1.Replace('tick=1', 'tick=2')
$MapTick3 = $MapTick1.Replace('tick=1', 'tick=3')
$MapTicks = "$MapTick1`n$MapTick2`n$MapTick3"
$MapListener = '[SteamNetServer] created on port 5446'
Assert-Result ((Get-W0MapAuthorityOutcome $MapTick1 'mp_atp' 5446 3) -ceq 'pending') 'Partial standalone ticks may still be in progress.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapTicks`r`n$MapListener`r`n$InternalJoin" 'mp_atp' 5446 3) -ceq 'ready') 'Three consecutive standalone ticks precede the matching listener and the internal client.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapListener`n$MapTicks" 'mp_atp' 5446 3) -ceq 'invalid') 'Starting the listener before all standalone ticks fails.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapTicks`n$InternalJoin`n$MapListener" 'mp_atp' 5446 3) -ceq 'invalid') 'The internal client cannot attach before the listener.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapTick1`n$MapTick3`n$MapListener" 'mp_atp' 5446 3) -ceq 'invalid') 'A missing or out-of-order tick cannot pass.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapTicks`n$MapTick3`n$MapListener" 'mp_atp' 5446 3) -ceq 'invalid') 'Repeating a tick cannot pass.'
Assert-Result ((Get-W0MapAuthorityOutcome (($MapTicks -replace 'clients=0', 'clients=1') + "`n$MapListener") 'mp_atp' 5446 3) -ceq 'invalid') 'The first authority ticks must have zero admitted clients.'
Assert-Result ((Get-W0MapAuthorityOutcome "$MapTicks`n${MapListener}0" 'mp_atp' 5446 3) -ceq 'invalid') 'Only the expected port proves admission opened.'
Assert-Result ((Get-W0MapAuthorityOutcome ($MapTicks.Replace('mp_atp', 'different_map') + "`n$MapListener") 'mp_atp' 5446 3) -ceq 'invalid') 'Ticks from a different map do not establish readiness.'


$PhysicsBefore = 'COOP-003 map physics: map=mp_atp phase=before_admission status=ready'
$PhysicsMissing = $PhysicsBefore.Replace('status=ready', 'status=missing')
$PhysicsReused = 'COOP-003 map physics: map=mp_atp phase=internal_client status=reused'
$PhysicsCreated = $PhysicsReused.Replace('status=reused', 'status=created')
$DmReady = 'DM ready: role=server peer=1 pid=21'
$PhysicsTrace = "$PhysicsBefore`n$MapTicks`n$MapListener`n$InternalJoin`n$PhysicsReused`n$DmReady"
Assert-Result ((Get-W0MapPhysicsOutcome '' 'mp_atp' 5446) -ceq 'pending') 'An empty log has no physics evidence.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsBefore`n$MapTick1" 'mp_atp' 5446) -ceq 'pending') 'Pre-admission physics alone cannot establish client reuse.'
Assert-Result ((Get-W0MapPhysicsOutcome $PhysicsTrace 'mp_atp' 5446) -ceq 'ready') 'The requested map must have physics before its first tick and reuse it during client startup.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsMissing`n$MapTicks`n$MapListener`n$InternalJoin`n$PhysicsCreated`n$DmReady" 'mp_atp' 5446) -ceq 'late') 'Creating physics in the internal client is the baseline regression.'
Assert-Result ((Get-W0MapPhysicsOutcome "$MapTick1`n$PhysicsBefore`n$MapListener`n$PhysicsReused" 'mp_atp' 5446) -ceq 'invalid') 'Physics must be present before the first map tick.'
Assert-Result ((Get-W0MapPhysicsOutcome "$MapListener`n$PhysicsBefore`n$PhysicsReused" 'mp_atp' 5446) -ceq 'invalid') 'Late pre-admission evidence cannot pass.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsBefore`n$PhysicsReused`n$MapListener" 'mp_atp' 5446) -ceq 'invalid') 'Client reuse must follow the listener.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsBefore`n$MapListener`n$PhysicsReused`n$DmReady" 'mp_atp' 5446) -ceq 'invalid') 'Client physics evidence needs a preceding internal connection attempt.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsBefore`n$InternalJoin`n$MapListener`n$PhysicsReused" 'mp_atp' 5446) -ceq 'invalid') 'An early connection attempt invalidates pre-admission evidence.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsBefore`n$MapListener`n$DmReady" 'mp_atp' 5446) -ceq 'invalid') 'Legacy DM readiness alone cannot prove client reuse.'
Assert-Result ((Get-W0MapPhysicsOutcome $PhysicsTrace.Replace('phase=internal_client status=reused', 'phase=internal_client status=created') 'mp_atp' 5446) -ceq 'invalid') 'Creating a second world contradicts pre-admission ownership.'
Assert-Result ((Get-W0MapPhysicsOutcome $PhysicsTrace.Replace('before_admission status=ready', 'before_admission status=missing') 'mp_atp' 5446) -ceq 'invalid') 'A missing world cannot be reused.'
Assert-Result ((Get-W0MapPhysicsOutcome $PhysicsTrace 'mp_other' 5446) -ceq 'invalid') 'Physics for another map cannot pass.'
Assert-Result ((Get-W0MapPhysicsOutcome $PhysicsTrace 'mp_atp' 5447) -ceq 'invalid') 'Physics evidence must belong to the requested dedicated listener.'
Assert-Result ((Get-W0MapPhysicsOutcome "$PhysicsTrace`n$PhysicsReused" 'mp_atp' 5446) -ceq 'invalid') 'Duplicate reuse evidence cannot pass.'

$ObjectsPrefix = 'COOP-003 map objects: map=mp_atp'
$ObjectsReady = "$ObjectsPrefix status=ready clients=0 admission=closed"
$ObjectsMissing = "$ObjectsPrefix status=missing clients=0 admission=closed"
$ObjectsFixtureError = "$ObjectsPrefix status=fixture_error clients=0 admission=closed"
Assert-Result ((Get-W0MapObjectsOutcome '' 'mp_atp') -ceq 'pending') 'Wait for object lifecycle evidence.'
Assert-Result ((Get-W0MapObjectsOutcome "$ObjectsReady`r`n$MapTicks`r`n$MapListener`r`n$InternalJoin" 'mp_atp') -ceq 'ready') 'The zero-client object lifecycle must precede the first standalone tick and listener.'
Assert-Result ((Get-W0MapObjectsOutcome "$ObjectsMissing`n$MapTicks`n$MapListener" 'mp_atp') -ceq 'missing') 'The valid fixture with no live objects before admission is the baseline regression.'
Assert-Result ((Get-W0MapObjectsOutcome "$ObjectsFixtureError`n$MapTicks`n$MapListener" 'mp_atp') -ceq 'fixture_error') 'Fixture failure must stay distinct from the regression.'
Assert-Result ((Get-W0MapObjectsOutcome "$MapTick1`n$ObjectsReady`n$MapListener" 'mp_atp') -ceq 'invalid') 'Late object operations cannot pass.'
Assert-Result ((Get-W0MapObjectsOutcome "$InternalJoin`n$ObjectsReady" 'mp_atp') -ceq 'invalid') 'A prior connection attempt invalidates object evidence.'
Assert-Result ((Get-W0MapObjectsOutcome "$ObjectsReady`n$ObjectsMissing`n$MapListener" 'mp_atp') -ceq 'invalid') 'Conflicting records cannot pass.'
Assert-Result ((Get-W0MapObjectsOutcome $ObjectsReady.Replace("clients=0", "clients=1") 'mp_atp') -ceq 'invalid') 'A connected client invalidates object evidence.'
Assert-Result ((Get-W0MapObjectsOutcome $ObjectsReady 'mp_other') -ceq 'invalid') 'Object evidence must name the requested map.'
Assert-Result ((Get-W0MapObjectsOutcome "$ObjectsReady`n$ObjectsReady" 'mp_atp') -ceq 'invalid') 'Duplicate success evidence cannot hide two runs of the probe.'
Assert-Result ((Get-W0MapObjectsOutcome $ObjectsReady.Replace("status=ready", "status=failed") 'mp_atp') -ceq 'failed') 'A failed lifecycle operation is distinct from a missing fixture.'
Assert-Result ((Get-W0MapObjectsOutcome "$MapTicks`n$MapListener" 'mp_atp') -ceq 'invalid') 'Startup without any object record does not exercise the lifecycle.'

$WorkerAttached = 'COOP-003 native worker: map=mp_atp phase=attached tick=1 steps=0 clients=0'
$WorkerRemoved = 'COOP-003 native worker: map=mp_atp phase=removed tick=5 steps=2 clients=0'
$WorkerRunning = 'COOP-003 native worker: map=mp_atp phase=running tick=6 steps=2 clients=0'
$WorkerTrace = "$WorkerAttached`n$WorkerRemoved`n$WorkerRunning"
Assert-Result ((Get-W0NativeWorkerOutcome '' 'mp_atp') -ceq 'pending') 'Wait for the native worker to produce evidence.'
Assert-Result ((Get-W0NativeWorkerOutcome "$WorkerAttached`n$WorkerRemoved" 'mp_atp') -ceq 'pending') 'The worker must still be ticking after removal.'
Assert-Result ((Get-W0NativeWorkerOutcome $WorkerTrace 'mp_atp') -ceq 'ready') 'Registry attachment and removal with an advancing physics world prove standalone ticks.'
Assert-Result ((Get-W0NativeWorkerOutcome "$MapListener`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'Starting the listener or internal client reproduces the legacy regression.'
Assert-Result ((Get-W0NativeWorkerOutcome "$WorkerTrace`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'Late client startup invalidates successful simulation evidence.'
Assert-Result ((Get-W0NativeWorkerOutcome "$WorkerRemoved`n$WorkerAttached`n$WorkerRunning" 'mp_atp') -ceq 'invalid') 'Out-of-order worker phases cannot pass.'
Assert-Result ((Get-W0NativeWorkerOutcome ($WorkerTrace.Replace('tick=5', 'tick=1')) 'mp_atp') -ceq 'invalid') 'Removal must be observed on a different tick.'
Assert-Result ((Get-W0NativeWorkerOutcome ($WorkerTrace.Replace('steps=2', 'steps=0')) 'mp_atp') -ceq 'invalid') 'Physics must advance between attachment and removal.'
Assert-Result ((Get-W0NativeWorkerOutcome $WorkerTrace 'mp_other') -ceq 'invalid') 'The worker must simulate the requested map.'
Assert-Result ((Get-W0NativeWorkerOutcome ($WorkerTrace.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'Every phase must have zero admitted clients.'
Assert-Result ((Get-W0NativeWorkerOutcome ($WorkerTrace.Replace('tick=5', 'tick=18446744073709551616')) 'mp_atp') -ceq 'invalid') 'Out-of-range counters cannot prove a tick.'
Assert-Result ((Get-W0NativeWorkerOutcome "$WorkerTrace`nCOOP-003 native worker: map=mp_atp phase=failed" 'mp_atp') -ceq 'failed') 'A later failure overrides readiness.'
Assert-Result ((Get-W0NativeWorkerOutcome "$WorkerTrace`n$WorkerRunning" 'mp_atp') -ceq 'invalid') 'Duplicate readiness cannot pass.'
Assert-Result ((Get-W0NativeWorkerOutcome 'COOP-003 native worker: map=mp_atp phase=failed' 'mp_atp') -ceq 'failed') 'A worker error is distinct from legacy startup.'

$EventPrefix = 'COOP-003 local events: map=mp_atp'
$EventQueued = "$EventPrefix phase=queued tick=1 clients=0"
$EventSpawned = "$EventPrefix phase=spawned tick=2 clients=0"
$EventDropped = "$EventPrefix phase=dropped tick=3 clients=0"
$EventTaken = "$EventPrefix phase=taken tick=4 clients=0"
$EventDestroyed = "$EventPrefix phase=destroyed tick=5 clients=0"
$EventTrace = "$EventQueued`r`n$EventSpawned`r`n$EventDropped`r`n$EventTaken`r`n$EventDestroyed"
Assert-Result ((Get-W0WorkerLocalEventsOutcome $EventQueued 'mp_atp') -ceq 'pending') 'Submission alone does not prove authoritative event delivery.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome $EventTrace 'mp_atp') -ceq 'ready') 'The worker applies spawn, drop, take and destroy on successive zero-client ticks.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome "$EventQueued`n$EventPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'missing') 'An otherwise live worker that loses the queued spawn reproduces the regression.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome "$EventPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'invalid') 'Missing application requires confirmed submission.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome "$EventTrace`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No client connection may participate in this checkpoint.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome ($EventTrace.Replace('tick=2', 'tick=1')) 'mp_atp') -ceq 'invalid') 'An event must wait for the next authoritative tick.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome "$EventQueued`n$EventSpawned`n$EventTaken`n$EventDropped`n$EventDestroyed" 'mp_atp') -ceq 'invalid') 'Out-of-order lifecycle evidence cannot pass.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome $EventTrace 'mp_other') -ceq 'invalid') 'The requested map must own the applied events.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome ($EventTrace.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'Every event must be applied with zero admitted clients.'
Assert-Result ((Get-W0WorkerLocalEventsOutcome "$EventTrace`n$EventDestroyed" 'mp_atp') -ceq 'invalid') 'Duplicate success evidence cannot pass.'

$CombatPrefix = 'COOP-003 worker combat: map=mp_atp'
$CombatQueued = "$CombatPrefix phase=queued tick=1 clients=0"
$CombatHit = "$CombatPrefix phase=hit tick=2 clients=0"
$CombatDeath = "$CombatPrefix phase=death tick=3 clients=0"
$CombatStable = "$CombatPrefix phase=stable tick=4 clients=0"
$CombatTrace = "$CombatQueued`r`n$CombatHit`r`n$CombatDeath`r`n$CombatStable"
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatQueued`n$CombatHit`n$CombatDeath" 'mp_atp') -ceq 'pending') 'A first death does not prove duplicate suppression.'
Assert-Result ((Get-W0WorkerCombatOutcome $CombatTrace 'mp_atp') -ceq 'ready') 'The worker applies a nonlethal hit, scores a death and retains that score on the next tick.'
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatQueued`n$CombatPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'missing') 'An otherwise live worker that loses the queued hit reproduces the regression.'
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'invalid') 'Missing application requires confirmed submission.'
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatTrace`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No client connection may participate in combat.'
Assert-Result ((Get-W0WorkerCombatOutcome ($CombatTrace.Replace('tick=3', 'tick=2')) 'mp_atp') -ceq 'invalid') 'Each checkpoint phase requires its own tick.'
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatQueued`n$CombatDeath`n$CombatHit`n$CombatStable" 'mp_atp') -ceq 'invalid') 'Scoring may only follow a proven hit and death.'
Assert-Result ((Get-W0WorkerCombatOutcome $CombatTrace 'mp_other') -ceq 'invalid') 'The requested map must own the applied hits.'
Assert-Result ((Get-W0WorkerCombatOutcome ($CombatTrace.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'Every phase must have zero admitted clients.'
Assert-Result ((Get-W0WorkerCombatOutcome "$CombatTrace`n$CombatStable" 'mp_atp') -ceq 'invalid') 'Duplicate success evidence cannot pass.'

$StalkerPrefix = 'COOP-003 worker stalkers: map=mp_atp'
$StalkerArmed = "$StalkerPrefix phase=armed tick=40 clients=0"
$StalkerHit = "$StalkerPrefix phase=hit tick=450 clients=0"
$StalkerDeath = "$StalkerPrefix phase=death tick=600 clients=0"
$StalkerCombat = "$StalkerArmed`r`n$StalkerHit`r`n$StalkerDeath"
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerArmed`n$StalkerHit" 'mp_atp') -ceq 'pending') 'Damage alone does not prove a scored death.'
Assert-Result ((Get-W0WorkerStalkerOutcome $StalkerCombat 'mp_atp') -ceq 'ready') 'Real combat may span many ticks between arming, weapon damage and a scored death.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerArmed`n$StalkerPrefix phase=missing tick=550 clients=0" 'mp_atp') -ceq 'missing') 'A stuck weapon transition is evidence only after a hostile armed pair is alive.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerPrefix phase=missing tick=550 clients=0" 'mp_atp') -ceq 'invalid') 'An unarmed or missing fixture cannot reproduce a lost weapon transition.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerCombat`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No client connection may participate in stalker combat.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerArmed`n$StalkerDeath`n$StalkerHit" 'mp_atp') -ceq 'invalid') 'A death must follow weapon damage.'
Assert-Result ((Get-W0WorkerStalkerOutcome ($StalkerCombat.Replace('tick=600', 'tick=450')) 'mp_atp') -ceq 'ready') 'A scored death can commit on the same tick as the hit.'
$StalkerSameTick = $StalkerCombat.Replace('tick=600', 'tick=450').Replace('tick=40 ', 'tick=450 ')
Assert-Result ((Get-W0WorkerStalkerOutcome $StalkerSameTick 'mp_atp') -ceq 'ready') 'The worker can enter Weapons armed and commit a lethal shot on the same tick.'
Assert-Result ((Get-W0WorkerStalkerOutcome ($StalkerCombat.Replace('tick=600', 'tick=449')) 'mp_atp') -ceq 'invalid') 'A death cannot predate the hit.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerArmed`n$StalkerArmed`n$StalkerHit`n$StalkerDeath" 'mp_atp') -ceq 'invalid') 'Repeated evidence cannot advance the checkpoint.'
Assert-Result ((Get-W0WorkerStalkerOutcome ($StalkerCombat.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'Each observation requires zero admitted clients.'
Assert-Result ((Get-W0WorkerStalkerOutcome $StalkerCombat 'mp_other') -ceq 'invalid') 'Evidence must come from the requested map.'
Assert-Result ((Get-W0WorkerStalkerOutcome "$StalkerCombat`nCOOP-003 native worker: map=mp_atp phase=failed" 'mp_atp') -ceq 'failed') 'A worker failure cannot be hidden behind completed evidence.'

$ActorPrefix = 'COOP-003 worker actors: map=mp_atp'
$ActorRegistered = "$ActorPrefix phase=registered tick=1 clients=0"
$Actors = @($ActorRegistered, "$ActorPrefix phase=spawned tick=2 clients=0", "$ActorPrefix phase=ticked tick=50 clients=0",
    "$ActorPrefix phase=firsthit tick=51 clients=0", "$ActorPrefix phase=secondhit tick=52 clients=0",
    "$ActorPrefix phase=removed tick=53 clients=0", "$ActorPrefix phase=continued tick=100 clients=0",
    "$ActorPrefix phase=cleared tick=101 clients=0")
$ActorLog = $Actors -join "`r`n"
Assert-Result ((Get-W0WorkerActorOutcome $ActorLog 'mp_atp') -ceq 'ready') 'Both actors must spawn, tick, receive isolated hits and be removed.'
Assert-Result ((Get-W0WorkerActorOutcome ($Actors[0..6] -join "`n") 'mp_atp') -ceq 'pending') 'Removing one actor does not complete the checkpoint.'
Assert-Result ((Get-W0WorkerActorOutcome "$ActorRegistered`n$ActorPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'missing') 'Registered records that never spawn reproduce the actor regression.'
Assert-Result ((Get-W0WorkerActorOutcome "$ActorPrefix phase=missing tick=2 clients=0" 'mp_atp') -ceq 'invalid') 'Missing projection requires proven registration.'
Assert-Result ((Get-W0WorkerActorOutcome ($ActorLog.Replace('phase=ticked', 'phase=firsthit')) 'mp_atp') -ceq 'invalid') 'Both actors must tick before their hits.'
Assert-Result ((Get-W0WorkerActorOutcome ($ActorLog.Replace('tick=101', 'tick=100')) 'mp_atp') -ceq 'invalid') 'Final removal is observed on a later tick.'
Assert-Result ((Get-W0WorkerActorOutcome ($ActorLog.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'A tick with admitted clients cannot prove server-owned actors.'
Assert-Result ((Get-W0WorkerActorOutcome "$ActorLog`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No internal client may participate in this checkpoint.'
Assert-Result ((Get-W0WorkerActorOutcome $ActorLog 'mp_other') -ceq 'invalid') 'The requested map must own both actors.'
$ActorRunner = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/RunCheckpoint.ps1'
$InvalidActorMode = $null
try { & $ActorRunner -Revision ('0' * 40) -Mode Portable -RuntimeCase MapWorkerActors }
catch { $InvalidActorMode = $_.Exception.Message }
Assert-Result ($InvalidActorMode -ceq '-RuntimeCase MapWorkerActors requires -Mode BaselineRuntime.') 'Actor runtime arguments reach the mode check with the optional native map list omitted.'

$EncounterPrefix = 'COOP-004 worker encounter: map=mp_atp'
$EncounterPhases = @('seeded tick=1', 'steered tick=40', 'melee tick=300', 'stalker tick=700', 'armed tick=702',
    'exploded tick=752', 'grenade tick=753', 'anomaly tick=900')
$Encounter = @($EncounterPhases | ForEach-Object { "$EncounterPrefix phase=$_ clients=0" })
$EncounterLog = $Encounter -join "`r`n"
$EncounterMissing = "$EncounterPrefix phase=missing tick=1200 clients=0"
Assert-Result ((Get-W0WorkerEncounterOutcome $EncounterLog 'mp_atp') -ceq 'ready') 'A mutant, a stalker, a grenade and an anomaly each act on worker ticks.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($Encounter[0..6] -join "`n") 'mp_atp') -ceq 'pending') 'The anomaly stage is still required.'
Assert-Result ((Get-W0WorkerEncounterReached ($Encounter[0..6] -join "`n") 'mp_atp') -ceq 'grenade') 'The report names the last completed stage.'
Assert-Result ((Get-W0WorkerEncounterOutcome (($Encounter[0..2] + $EncounterMissing) -join "`n") 'mp_atp') -ceq 'missing') 'A stage that misses its deadline after seeding is missing evidence.'
Assert-Result ((Get-W0WorkerEncounterReached (($Encounter[0..2] + $EncounterMissing) -join "`n") 'mp_atp') -ceq 'melee') 'A missing stage reports the stage before it.'
Assert-Result ((Get-W0WorkerEncounterOutcome $EncounterMissing 'mp_atp') -ceq 'invalid') 'An encounter that never seeded cannot reproduce missing behaviour.'
Assert-Result ($null -eq (Get-W0WorkerEncounterReached '' 'mp_atp')) 'No stage is reported before seeding.'
Assert-Result ((Get-W0WorkerEncounterOutcome "$EncounterLog`n$EncounterMissing" 'mp_atp') -ceq 'invalid') 'Nothing may follow completed evidence.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('tick=752', 'tick=751')) 'mp_atp') -ceq 'invalid') 'A 1000 ms fuse may not detonate before its fiftieth tick.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('tick=752', 'tick=753').Replace('grenade tick=753', 'grenade tick=754')) 'mp_atp') -ceq 'invalid') 'A 1000 ms fuse may not detonate after its fiftieth tick.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($Encounter[0..4] -join "`n") 'mp_atp') -ceq 'pending') 'An armed fuse waits for its detonation.'
Assert-Result ((Get-W0WorkerEncounterOutcome (($Encounter[0..3] + $Encounter[5]) -join "`n") 'mp_atp') -ceq 'invalid') 'A detonation needs a recorded arming.'
Assert-Result ((Get-W0WorkerEncounterOutcome (($Encounter[0..5] + $Encounter[7] + $Encounter[6]) -join "`n") 'mp_atp') -ceq 'invalid') 'Stages run in order.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('tick=753', 'tick=752')) 'mp_atp') -ceq 'ready') 'The explosion and its blast can commit on the same tick.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('tick=300', 'tick=40')) 'mp_atp') -ceq 'ready') 'Steering and melee can commit on the same tick.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('tick=700', 'tick=300')) 'mp_atp') -ceq 'invalid') 'The stalker fixture starts at a later boundary than mutant damage.'
Assert-Result ((Get-W0WorkerEncounterOutcome ($EncounterLog.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'Each observation requires zero admitted clients.'
Assert-Result ((Get-W0WorkerEncounterOutcome "$EncounterLog`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No client may take part in the encounter.'
Assert-Result ((Get-W0WorkerEncounterOutcome $EncounterLog 'mp_other') -ceq 'invalid') 'Evidence must come from the requested map.'
Assert-Result ((Get-W0WorkerEncounterOutcome "$EncounterLog`nCOOP-003 native worker: map=mp_atp phase=failed" 'mp_atp') -ceq 'failed') 'A worker failure cannot be hidden behind completed evidence.'
$InvalidEncounterMode = $null
try { & $ActorRunner -Revision ('0' * 40) -Mode Portable -RuntimeCase MapWorkerEncounter }
catch { $InvalidEncounterMode = $_.Exception.Message }
Assert-Result ($InvalidEncounterMode -ceq '-RuntimeCase MapWorkerEncounter requires -Mode BaselineRuntime.') 'The encounter runs only as a baseline runtime case.'

& {
    $Bundle = $PSScriptRoot
    $Report = @{ runtime = @{} }
    $Settings = @{ serverTimeoutSeconds = 120; stalkerNavigation = [pscustomobject] @{ serverOption = 'bots=1' } }
    function Start-W0Process($Name, $Executable, $Arguments, $Runtime) {
        Assert-Result ($Name -ceq 'server' -and [IO.Path]::GetFileName($Executable) -ceq 'xrServerCLI.exe') 'The encounter starts one dedicated server.'
        Assert-Result ($Arguments.Count -eq 3 -and $Arguments[0] -ceq '-coop_map_worker_encounter_probe' -and
            $Arguments[1] -ceq '-start' -and $Arguments[2] -cmatch '^server\(mp_atp/deathmatch/.+/bots=1/coop_map_worker=1\)$') 'The encounter starts clientless with navigation.'
        return @{ entry = @{ stdout = 'fixture.stdout.log' } }
    }
    function Get-W0Log($Path) { return "W1 navigation: status=ready map=mp_atp`n$EncounterLog" }
    function Wait-W0Evidence($Description, $Timeout, $Check, $Children) {
        Assert-Result ($Timeout -eq 120 -and (& $Check)) 'The collector requires navigation and complete encounter evidence.'
    }
    function Complete-W0Processes($Children, $Runtime, [switch] $CaptureClientScreenshots) {
        Assert-Result ($Children.Count -eq 1 -and !$CaptureClientScreenshots) 'The runner cleans up its one encounter worker.'
    }
    $Status = Invoke-W0Runtime $PSScriptRoot 'mp_atp' $Settings 'MapWorkerEncounter' $PSScriptRoot
    Assert-Result ($Status -ceq 'coop_worker_encounter_passed' -and $Report.runtime.startupPassed -and
        $Report.runtime.workerEncounter -ceq 'ready' -and $Report.runtime.workerEncounterReached -ceq 'anomaly') 'The runner reports the last completed encounter stage.'
}

$SnapshotPrefix = 'COOP-003 survivor snapshot: map=mp_atp'
$SnapshotReady = "$SnapshotPrefix phase=ready tick=3 clients=0"
$SnapshotCaptured = "$SnapshotPrefix phase=captured tick=4 clients=0"
$SnapshotRestored = "$SnapshotPrefix phase=restored tick=5 clients=0"
$SnapshotChecked = "$SnapshotPrefix phase=checked tick=7 clients=0"
$SnapshotLog = "$SnapshotReady`r`n$SnapshotCaptured`r`n$SnapshotRestored`r`n$SnapshotChecked"
Assert-Result ((Get-W0SurvivorSnapshotOutcome $SnapshotLog 'mp_atp') -ceq 'ready') 'Capture and restore must be followed by verified native state.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome "$SnapshotReady`n$SnapshotCaptured`n$SnapshotRestored" 'mp_atp') -ceq 'pending') 'A restore reply does not prove that native inventory survived the tick.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome "$SnapshotReady`n$SnapshotPrefix phase=missing tick=4 clients=0" 'mp_atp') -ceq 'missing') 'An otherwise ready survivor with no capture API reproduces the regression.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome "$SnapshotPrefix phase=missing tick=4 clients=0" 'mp_atp') -ceq 'invalid') 'A missing fixture cannot establish an absent capture.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome "$SnapshotReady`n$SnapshotRestored`n$SnapshotCaptured`n$SnapshotChecked" 'mp_atp') -ceq 'invalid') 'The snapshot must be captured before restoration.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome ($SnapshotLog.Replace('clients=0', 'clients=1')) 'mp_atp') -ceq 'invalid') 'A snapshot must complete with zero clients.'
Assert-Result ((Get-W0SurvivorSnapshotOutcome "$SnapshotLog`n$InternalJoin" 'mp_atp') -ceq 'network_started') 'No internal client may participate in native restoration.'

$NavigationReady = 'W1 navigation: status=ready map=mp_atp'
$NavigationFailed = 'W1 navigation: status=failed map=mp_atp reason=missing level.ai'
Assert-Result ((Get-W1NavigationOutcome '' 'mp_atp') -ceq 'pending') 'An empty log must wait for a W1 navigation record.'
Assert-Result ((Get-W1NavigationOutcome "prefix $NavigationReady" 'mp_atp') -ceq 'pending') 'Only an entire W1 navigation line is evidence.'
Assert-Result ((Get-W1NavigationOutcome $NavigationReady 'mp_other') -ceq 'pending') 'Readiness for a different map cannot pass.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationReady`r`n$NavigationReady" 'mp_atp') -ceq 'ready') 'Repeated readiness for the same map is allowed.'
Assert-Result ((Get-W1NavigationOutcome $NavigationFailed 'mp_atp') -ceq 'failed') 'Explicit same-map fixture failure is terminal.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationReady`n$NavigationFailed" 'mp_atp') -ceq 'failed') 'A failure overrides earlier readiness.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationFailed`n$NavigationReady" 'mp_atp') -ceq 'failed') 'A contradictory ready record cannot hide a failure.'

Assert-Result ((Get-W1NavigationOutcome '' 'mp_atp' $true) -ceq 'not_loaded') 'DM readiness without prior navigation is a behavioral failure.'
Assert-Result ((Get-W1NavigationOutcome $NavigationReady 'mp_atp' $true) -ceq 'ready') 'Navigation stays ready when DM becomes ready.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationReady extra" 'mp_atp' $true) -ceq 'not_loaded') 'A malformed readiness record cannot pass.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationFailed`nW1 navigation: status=ready map=mp_other" 'mp_other') -ceq 'ready') 'Failures for other maps do not override matched evidence.'

$ListenerReady = '[SteamNetServer] created on port 5446'
$MissingGrid = 'Arena navigation: map=mp_atp file=level.ai reason=missing or invalid native grid'
$BadPackage = 'Arena navigation: map=mp_atp version=1.0 file=level.navlinks reason=traversal size or SHA-256 mismatch'
$MissingPackage = 'Arena navigation: map=mp_atp version=1.0 file=level.navlinks reason=navigation package missing'
$RejectedGrid = "$MissingGrid`n$NavigationFailed`n$StartupFailure"
$RejectedPackage = "$BadPackage`n$NavigationFailed`n$StartupFailure"
Assert-Result ((Get-W1NavigationOutcome "$ListenerReady`n$NavigationReady" 'mp_atp' $true $true) -ceq 'late') 'Readiness after opening the listener fails the dedicated bootstrap check.'
Assert-Result ((Get-W1NavigationOutcome "$NavigationReady`n$ListenerReady" 'mp_atp' $true $true) -ceq 'ready') 'Validated navigation precedes the listener.'
Assert-Result ((Get-W1NavigationOutcome $NavigationReady 'mp_atp' $true $true) -ceq 'not_listening') 'Dedicated readiness also requires evidence of the listener opening after validation.'
Assert-Result ((Get-W1RejectionOutcome $RejectedGrid 'mp_atp' 'MissingGrid') -ceq 'rejected') 'Missing grid rejection has matching map, input, and terminal startup failure.'
Assert-Result ((Get-W1RejectionOutcome $RejectedPackage 'mp_atp' 'CorruptPackage') -ceq 'rejected') 'Corrupt payload rejection identifies the actual package error.'
Assert-Result ((Get-W1RejectionOutcome "$MissingPackage`n$NavigationFailed`n$StartupFailure" 'mp_atp' 'MissingPackage') -ceq 'rejected') 'A missing package produces its own rejection reason.'
Assert-Result ((Get-W1RejectionOutcome $RejectedPackage 'mp_atp' 'MissingPackage') -ceq 'pending') 'A different navigation failure cannot pass an injected fault.'
Assert-Result ((Get-W1RejectionOutcome "$ListenerReady`n$RejectedGrid" 'mp_atp' 'MissingGrid') -ceq 'continued') 'The listener must never have opened on a bad navmesh.'
Assert-Result ((Get-W1RejectionOutcome "$RejectedGrid`n[SteamNetServer] Failed to open listener on port 5446 (1)" 'mp_atp' 'MissingGrid') -ceq 'continued') 'An attempted listener bind contradicts navigation rejection.'
Assert-Result ((Get-W1RejectionOutcome "$RejectedGrid`n$InternalJoin" 'mp_atp' 'MissingGrid') -ceq 'continued') 'An internal connect attempt contradicts rejection.'
Assert-Result ((Get-W1RejectionOutcome "$NavigationFailed`n$StartupFailure" 'mp_atp' 'MissingGrid') -ceq 'pending') 'Generic failure without matching asset evidence cannot pass.'
Assert-Result ((Get-W1RejectionOutcome "$StartupFailure`n$MissingGrid`n$NavigationFailed" 'mp_atp' 'MissingGrid') -ceq 'pending') 'A prior startup failure cannot explain later output.'

$FaultRoot = Join-Path ([IO.Path]::GetTempPath()) ('w1-fault-' + [guid]::NewGuid().ToString('N'))
try {
    $MapDir = (New-Item -ItemType Directory -Path (Join-Path $FaultRoot 'gamedata/levels/mp_atp') -Force).FullName
    $PackagePath = Join-Path $MapDir 'level.navlinks'
    $GridPath = Join-Path $MapDir 'level.ai'
    [IO.File]::WriteAllBytes($GridPath, [byte[]] (9, 8))
    [IO.File]::WriteAllBytes($PackagePath, [byte[]] (1, 2, 3))
    Set-W1FixtureFault $FaultRoot 'mp_atp' 'CorruptPackage'
    Assert-Result ((([IO.File]::ReadAllBytes($PackagePath)) -join ',') -ceq '1,2,2') 'Corruption changes payload bytes while preserving the package size.'
    Set-W1FixtureFault $FaultRoot 'mp_atp' 'MissingPackage'
    Assert-Result (!(Test-Path -LiteralPath $PackagePath) -and (Test-Path -LiteralPath $GridPath)) 'Missing-package injection leaves the grid intact.'
    Set-W1FixtureFault $FaultRoot 'mp_atp' 'MissingGrid'
    Assert-Result (!(Test-Path -LiteralPath $GridPath)) 'Missing-grid injection removes the staged grid.'
} finally {
    Remove-Item -LiteralPath $FaultRoot -Force -Recurse
}

$TransportOnly = "[SteamNetClient] Connected to server`n[SteamNetServer] server client connected"
Assert-Result (@(Get-W0ReadyPeers $TransportOnly).Count -eq 0) 'Transport connections do not establish DM readiness.'
$Peers = @(Get-W0ReadyPeers "DM ready: role=server peer=1 pid=21`r`nDM ready: role=remote peer=2 pid=22`nDM ready: role=remote peer=2 pid=22`nname: DM ready: role=remote peer=3 pid=23")
Assert-Result ($Peers.Count -eq 2 -and $Peers[0].role -ceq 'server' -and $Peers[1].peer -eq 2 -and $Peers[1].pid -eq 22) 'Ready evidence has exact line boundaries, role, identity, and duplicate suppression.'
Assert-Result (@(Get-W0ReadyPeers "DM ready: role=remote peer=4294967296 pid=23`nDM ready: role=remote peer=1 pid=0").Count -eq 0) 'Malformed numeric readiness records are ignored.'
Assert-Result (!(Test-W0RemotePair @() @(22, 23))) 'No readiness can be evaluated while both process logs are still empty.'
Assert-Result (!(Test-W0RemotePair $Peers @(22, 23))) 'The dedicated process does not count as an external client.'
$SecondPeer = [pscustomobject] @{ role = 'remote'; peer = 3; pid = 23 }
Assert-Result (Test-W0RemotePair ($Peers + $SecondPeer) @(22, 23)) 'Two distinct external processes and peer IDs satisfy the join check.'
$SecondPeer.peer = 2
Assert-Result (!(Test-W0RemotePair ($Peers + $SecondPeer) @(22, 23))) 'Two PIDs cannot share one ready peer identity.'

$Root = 'w0-client-1'
$Aliases = @'
FS alias $app_data_root$ = w0-client-1\
FS alias $logs$ = w0-client-1\logs\
FS alias $game_saves$ = w0-client-1\savedgames\
FS alias $screenshots$ = w0-client-1\screenshots\
FS alias $downloads$ = w0-client-1\
'@
Assert-Result (Test-W0WritableAliases $Aliases $Root) 'All five runtime aliases resolve into the requested root.'
Assert-Result (Test-W0WritableAliases ($Aliases.Replace('w0-client-1', 'w0-client-2')) 'w0-client-2') 'The same alias evidence check covers an independent client root.'
Assert-Result (!(Test-W0WritableAliases (($Aliases -split '\r?\n')[0..3] -join "`n") $Root)) 'Four aliases cannot satisfy the isolation check.'
Assert-Result (!(Test-W0WritableAliases ($Aliases.Replace('w0-client-1\savedgames', 'w0-client-10\savedgames')) $Root)) 'An alias must stay inside its own root, including when another path shares the prefix.'
Assert-Result (!(Test-W0WritableAliases ($Aliases + "`n" + 'FS alias $downloads$ = _appdata_ixray_\') $Root)) 'Conflicting alias definitions invalidate the evidence.'

$Report = @{ runtime = @{} }
$Child = [pscustomobject] @{ entry = @{ name = 'first' }; process = [pscustomobject] @{ HasExited = $false } }
$Other = [pscustomobject] @{ entry = @{ name = 'other' }; process = [pscustomobject] @{ HasExited = $false } }
Wait-W0Evidence 'first child evidence' 1 { $Child.entry.name -ceq 'first' } @($Child, $Other)
$Other.process.HasExited = $true
$Other.process | Add-Member -NotePropertyName ExitCode -NotePropertyValue 2
try {
    Wait-W0Evidence 'unreached stage' 1 { $true } @($Child, $Other)
    Assert-Result $false 'A child exit must fail the stage.'
}
catch {
    Assert-Result ($_.Exception.Message -ceq 'other exited with code 2 before unreached stage.') 'A child exit identifies its role and code.'
}

# Supply keyboard decisions and skip real polling sleeps in these fixtures.
function Start-Sleep { param([int] $Milliseconds) }

function Invoke-ObservationFixture {
    param([object[]] $Keys, [int] $DurationSeconds, [object[]] $Children)

    $Report = @{ runtime = @{ timedOut = $false; observation = $null } }
    $Config = @{
        durationSeconds = $DurationSeconds
        checklist = @(
            @{ id = 'fire'; instruction = 'Confirm a shot.' }
            @{ id = 'reconnect'; instruction = 'Reconnect to port {port}.' }
        )
    }
    $Queue = [System.Collections.Generic.Queue[string]]::new([string[]] $Keys)
    $Status = $null
    $ErrorText = $null
    try {
        $Status = Invoke-W0Observation $Config 45678 $Children { $Queue.Dequeue() }
    }
    catch { $ErrorText = $_.Exception.Message }
    [pscustomobject] @{ status = $Status; error = $ErrorText; result = $Report.runtime.observation; timedOut = $Report.runtime.timedOut }
}

$Complete = Invoke-ObservationFixture @('', 'X', 'Y', 'Y') 30 @($Child)
Assert-Result ($Complete.status -ceq 'runtime_observation_passed') 'Every confirmed checklist item is needed for an observation pass.'
Assert-Result ($null -ne $Complete.result -and $Complete.result.finishReason -ceq 'completed' -and
    ($Complete.result.checklist.status -join ',') -ceq 'observed,observed' -and
    $Complete.result.checklist[0].recordedUtc -and $Complete.result.finishedUtc -and
    $Complete.result.checklist[1].instruction -ceq 'Reconnect to port 45678.') 'The report retains the decisions and the tested port.'

$Failed = Invoke-ObservationFixture @('N', 'Y') 30 @($Child)
Assert-Result ($Failed.status -ceq 'runtime_observation_failed' -and $Failed.result.checklist[0].status -ceq 'failed') 'A failed gameplay action stays failed after later success.'
$StoppedAfterFailure = Invoke-ObservationFixture @('N', 'Q') 30 @($Child)
Assert-Result ($StoppedAfterFailure.status -ceq 'runtime_observation_failed' -and $StoppedAfterFailure.result.finishReason -ceq 'operator_stopped') 'Ending after a failure preserves the failure and stop reason.'
$Skipped = Invoke-ObservationFixture @('Y', 'S') 30 @($Child)
Assert-Result ($Skipped.status -ceq 'runtime_observation_incomplete' -and $Skipped.result.checklist[1].status -ceq 'skipped') 'A skipped action leaves the observation incomplete.'
$Stopped = Invoke-ObservationFixture @('Y', 'Q') 30 @($Child)
Assert-Result ($Stopped.status -ceq 'runtime_observation_incomplete' -and $Stopped.result.finishReason -ceq 'operator_stopped' -and
    ($Stopped.result.checklist.status -join ',') -ceq 'observed,unobserved') 'Ending early retains partial results.'
$Expired = Invoke-ObservationFixture @() 0 @($Child)
Assert-Result ($Expired.status -ceq 'runtime_observation_incomplete' -and $Expired.result.finishReason -ceq 'deadline' -and
    $Expired.timedOut -and ($Expired.result.checklist.status -join ',') -ceq 'unobserved,unobserved') 'The deadline leaves a distinct incomplete result without requiring a key.'
$Exited = Invoke-ObservationFixture @('Y', 'Y') 30 @($Child, $Other)
Assert-Result ($Exited.error -ceq 'other exited with code 2 before gameplay observation.' -and $Exited.result.finishReason -ceq 'interrupted') 'A child exit interrupts the checklist as a runtime failure.'

foreach ($Failure in $Failures) { [Console]::Error.WriteLine($Failure) }
if ($Failures.Count) { exit 1 }
Write-Host 'W0 evidence checks passed.'
