#Requires -Version 7.4

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Scripts = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows'
. (Join-Path $Scripts 'W0Evidence.ps1')
. (Join-Path $Scripts 'W0Runtime.ps1')

$Failures = [System.Collections.Generic.List[string]]::new()
function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

$Server = @'
W1 stalker: role=authority event=spawn body=42
W1 stalker: role=authority event=think body=42
'@
$Server += "`n"
$Client = "W1 stalker: role=replica event=spawn body=42`n"
$ServerDeath = "W1 stalker: role=authority event=death body=42`n"
$ClientDeath = "W1 stalker: role=replica event=death body=42`n"
$ServerRespawn = @'
W1 stalker: role=authority event=spawn body=66
W1 stalker: role=authority event=think body=66
'@
$ServerRespawn += "`n"
$ClientRespawn = "W1 stalker: role=replica event=spawn body=66`n"
$CompleteServer = "$Server`n$ServerDeath`n$ServerRespawn"
$CompleteClient = "$Client`n$ClientDeath`n$ClientRespawn"
$Definition = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'W0.json') | ConvertFrom-Json

Assert-Result ((Get-W1GameplayEvidence '' '' '').status -ceq 'pending') 'A missing bot must leave startup pending.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client '').status -ceq 'pending') 'Both independent clients need replica evidence.'
Assert-Result ((Get-W1GameplayEvidence (($Server -split '\r?\n')[0] + "`n") $Client $Client).status -ceq 'pending') 'A spawned bot must actually run its native planner.'
$Startup = Get-W1GameplayEvidence $Server $Client $Client
Assert-Result ($Startup.status -ceq 'ready' -and $Startup.peers.Count -eq 3) 'One thinking server bot and two replica logs establish startup.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client ($Client.Replace('42', '43'))).status -ceq 'failed') 'A different object ID on one client must fail.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client "$Client`nW1 stalker: role=replica event=think body=42`n").status -ceq 'failed') 'A replica must never run the planner.'
Assert-Result ((Get-W1GameplayEvidence "$Server`n$ServerRespawn" $Client $Client).status -ceq 'failed') 'A second live bot is a fixture error.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client $Client -RequireRespawn).status -ceq 'pending') 'Startup evidence is insufficient for the gameplay result.'
Assert-Result ((Get-W1GameplayEvidence $CompleteServer $CompleteClient "$Client`n$ClientDeath" -RequireRespawn).status -ceq 'pending') 'One missing respawn remains pending.'
$Complete = Get-W1GameplayEvidence $CompleteServer $CompleteClient $CompleteClient -RequireRespawn
Assert-Result ($Complete.status -ceq 'ready' -and $Complete.peers.Count -eq 3 -and
    $Complete.peers[0].lives[0].died -and $Complete.peers[0].lives[1].thought -and $Complete.peers[1].lives[1].body -eq 66) 'Keep matched death and new-life evidence for each process.'

Assert-Result ((Get-W1GameplayEvidence $Server ($Client.Replace('replica', 'authority')) $Client).status -ceq 'failed') 'A client claiming authority fails even without a think record.'
Assert-Result ((Get-W1GameplayEvidence "$Server`n$ServerDeath" $Client $Client).status -ceq 'failed') 'An already dead bot cannot establish readiness.'
Assert-Result ((Get-W1GameplayEvidence "$Server`nW1 stalker: role=authority event=death body=55`n" $Client $Client).status -ceq 'failed') 'Death of a different body cannot retire the fixture bot.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client 'W1 stalker: role=replica event=spawn body=').status -ceq 'pending') 'A partially written record cannot establish a replica.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client ($Client.TrimEnd()).Replace('body=42', 'body=4')).status -ceq 'pending') 'A partially written number cannot contradict a complete server record.'
Assert-Result ((Get-W1GameplayEvidence $Server $Client ($Client.Replace('42', '65535'))).status -ceq 'failed') 'The reserved object ID cannot identify a valid body.'
Assert-Result ((Get-W1GameplayEvidence $CompleteServer $CompleteClient ($CompleteClient.Replace('66', '67')) -RequireRespawn).status -ceq 'failed') 'Both clients must observe the same replacement body.'
Assert-Result ((Get-W1GameplayEvidence ($CompleteServer.Replace('66', '42')) ($CompleteClient.Replace('66', '42')) ($CompleteClient.Replace('66', '42')) -RequireRespawn).status -ceq 'ready') 'Spawn-death-spawn is a distinct life even when the object slot is reused.'
Assert-Result ((Get-W1GameplayEvidence $CompleteServer $CompleteClient "$CompleteClient`nW1 stalker: role=replica event=death body=66`n" -RequireRespawn).status -ceq 'failed') 'A dead replacement cannot satisfy the live respawn check.'

# Use real evidence and wait logic with scripted logs and human results.
$Temp = Join-Path ([IO.Path]::GetTempPath()) ('w1-gameplay-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $Temp
try {
    & {
        $Bundle = $Temp
        function Get-W0EngineLog { param($Runtime, $Root) return $Root }
        function Get-W0Log { param($Path) return $Trace[(Split-Path -Leaf $Path)] }
        function Invoke-W0Observation {
            param($Config, $Port, $Children)
            if ($ObservationStatus -ceq 'runtime_observation_passed' -and $ProvideRespawn) {
                $Trace['server'] = $CompleteServer
                $Trace['client-1'] = $CompleteClient
                $Trace['client-2'] = $CompleteClient
                if ($ReplacedTrace) {
                    foreach ($Name in 'server', 'client-1', 'client-2') {
                        $Trace[$Name] = $Trace[$Name].Replace('body=42', 'body=45')
                    }
                }
            }
            $Report.runtime.observation = @{ status = $ObservationStatus }
            return $ObservationStatus
        }
        $Children = @(foreach ($Name in 'server', 'client-1', 'client-2') {
            [pscustomobject] @{ entry = @{ name = $Name; stdout = $Name }; root = $Name; process = @{ HasExited = $false } }
        })
        $Config = @{ startupTimeoutSeconds = 1; respawnTimeoutSeconds = 0; observation = @{ checklist = @('fixture') } }
        $Report = @{ runtime = @{ timedOut = $false; stalkerGameplay = $null; observation = $null } }
        $Trace = @{ server = $Server; 'client-1' = $Client; 'client-2' = $Client }
        $ProvideRespawn = $true
        $ReplacedTrace = $false
        $ObservationStatus = 'runtime_observation_incomplete'
        Assert-Result ((Invoke-W1StalkerGameplay $Temp $Config 45678 $Children) -ceq 'runtime_observation_incomplete') 'Skipping a human step cannot pass the scenario.'
        $ObservationStatus = 'runtime_observation_failed'
        Assert-Result ((Invoke-W1StalkerGameplay $Temp $Config 45678 $Children) -ceq 'runtime_observation_failed') 'A rejected human step must remain a failure.'
        $ObservationStatus = 'runtime_observation_passed'
        $ProvideRespawn = $false
        $Blocked = $false
        try { $null = Invoke-W1StalkerGameplay $Temp $Config 45678 $Children }
        catch { $Blocked = $_.Exception.Message -like '*stalker death and respawn*' }
        Assert-Result ($Blocked -and $Report.runtime.timedOut) 'All human checkmarks cannot replace missing respawn evidence.'
        $Report.runtime.timedOut = $false
        $Config.respawnTimeoutSeconds = 1
        $ProvideRespawn = $true
        Assert-Result ((Invoke-W1StalkerGameplay $Temp $Config 45678 $Children) -ceq 'w1_stalker_gameplay_passed') 'The scenario passes only when native traces and manual observations both pass.'
        $ReportFile = Join-Path $Temp 'report.json'
        Write-W0CheckpointReport $Report $ReportFile
        $Written = Get-Content -LiteralPath $ReportFile -Raw | ConvertFrom-Json
        Assert-Result ($Written.runtime.stalkerGameplay.respawn.status -ceq 'ready' -and
            $Written.runtime.stalkerGameplay.respawn.peers[0].lives[1].thought -and
            $Written.runtime.stalkerGameplay.respawn.peers[2].lives[1].body -eq 66) 'The JSON bundle retains the full per-process lifecycle evidence.'
        $Trace = @{ server = $Server; 'client-1' = $Client; 'client-2' = $Client }
        $ReplacedTrace = $true
        $Blocked = $false
        try { $null = Invoke-W1StalkerGameplay $Temp $Config 45678 $Children }
        catch { $Blocked = $_.Exception.Message -like '*startup stalker body*' }
        Assert-Result $Blocked 'Final evidence must preserve the startup body even if all three replacement logs agree.'
    }

    $Capture = (New-Item -ItemType Directory -Path (Join-Path $Temp 'runtime/a/screenshots') -Force).FullName
    $null = New-Item -ItemType Directory -Path (Join-Path $Temp 'runtime/b/screenshots') -Force
    Set-Content -LiteralPath (Join-Path $Capture 'frame.jpg') -Value 'client A'
    $Paths = @(Copy-W1Screenshots (Join-Path $Temp 'runtime') 'a' 'client-1' $Temp)
    Assert-Result ($Paths.Count -eq 1 -and $Paths[0] -ceq 'screenshots/client-1/frame.jpg' -and
        (Get-Content -LiteralPath (Join-Path $Temp $Paths[0])) -ceq 'client A') 'Screenshots stay with their originating client in the bundle.'
    Assert-Result (@(Copy-W1Screenshots (Join-Path $Temp 'runtime') 'b' 'client-2' $Temp).Count -eq 0) 'Screenshots are optional corroboration.'

    $CheckLaunch = {
        param([string] $Case)

        $Bundle = (New-Item -ItemType Directory -Path (Join-Path $Temp "$Case/bundle/logs") -Force).Parent.FullName
        $RuntimeRoot = (New-Item -ItemType Directory -Path (Join-Path $Temp "$Case/runtime") -Force).FullName
        $Report = @{ runtime = @{ port = $null; readyPeers = @(); processes = @(); stage = $null; timedOut = $false } }
        $Launched = [System.Collections.Generic.List[object]]::new()

        function Start-W0Process {
            param($Name, $Program, $Arguments, $Runtime, $UserSettings)

            $ProcessId = 21 + $Launched.Count
            $Root = "w0-$Name"
            $Stdout = "logs/$Name.stdout.log"
            if ($Name -ceq 'server') {
                Set-Content -LiteralPath (Join-Path $Bundle $Stdout) -Value @(
                    'W1 navigation: status=ready map=w1_stalker',
                    "[SteamNetServer] created on port $($Report.runtime.port)",
                    'DM ready: role=server peer=1 pid=21',
                    'DM ready: role=remote peer=2 pid=22',
                    'DM ready: role=remote peer=3 pid=23'
                )
            }
            $LogRoot = (New-Item -ItemType Directory -Path (Join-Path $Runtime "$Root/logs") -Force).FullName
            Set-Content -LiteralPath (Join-Path $LogRoot 'engine.log') -Value @(
                "FS alias `$app_data_root`$ = $Root\",
                "FS alias `$logs`$ = $Root\logs\",
                "FS alias `$game_saves`$ = $Root\savedgames\",
                "FS alias `$screenshots`$ = $Root\screenshots\",
                "FS alias `$downloads`$ = $Root\"
            )
            $Process = [pscustomobject] @{ Id = $ProcessId; HasExited = $false; ExitCode = 0 }
            $Process | Add-Member ScriptMethod Kill { param($IncludeChildren) $this.HasExited = $true }
            $Process | Add-Member ScriptMethod WaitForExit { param($Timeout) return $this.HasExited }
            $Process | Add-Member ScriptMethod Dispose {}
            $Entry = [ordered] @{ name = $Name; stdout = $Stdout; stoppedByRunner = $false; args = $Arguments }
            $Child = [pscustomobject] @{ entry = $Entry; root = $Root; process = $Process }
            $Launched.Add($Child)
            return $Child
        }

        function Invoke-W1StalkerGameplay {
            param($Runtime, $Config, $Port, $Children)
            Assert-Result ($Config.workItems -ccontains 'MP-005' -and $Port -gt 0 -and $Children.Count -eq 3) 'Gameplay starts after the three isolated processes reach readiness.'
            return 'w1_stalker_gameplay_passed'
        }

        $Result = Invoke-W0Runtime $RuntimeRoot 'w1_stalker' $Definition.BaselineRuntime $Case $Temp
        $GameplayCase = $Case -ceq 'StalkerGameplay'
        $Expected = if ($GameplayCase) { 'w1_stalker_gameplay_passed' } else { 'w1_navigation_passed' }
        Assert-Result ($Result -ceq $Expected -and $Report.runtime.startupPassed -and $Report.runtime.readyPeers.Count -eq 2) 'The runtimes preserve both distinct joins and return the selected result.'
        $ServerOptions = "server(w1_stalker/deathmatch/maxplayers=32/portsv=$($Report.runtime.port)/public=0/bots=1)"
        Assert-Result ($Launched[0].entry.args -ccontains $ServerOptions) 'Both W1 cases enable bots and navigation on the dedicated server.'
        foreach ($Child in $Launched) {
            Assert-Result (($Child.entry.args -ccontains '-w1_stalker_trace') -eq $GameplayCase) 'Only the gameplay case opts in to native traces.'
            Assert-Result ($Child.entry.stoppedByRunner -and (Test-Path -LiteralPath (Join-Path $Bundle $Child.entry.engineLog))) 'The shared runner closes its own processes and retains their logs.'
        }
    }
    & $CheckLaunch 'StalkerGameplay'
    & $CheckLaunch 'StalkerNavigation'
}
finally { Remove-Item -LiteralPath $Temp -Recurse -Force }

$Runner = Get-Command (Join-Path $Scripts 'RunCheckpoint.ps1')
$Cases = ($Runner.Parameters['RuntimeCase'].Attributes | Where-Object { $_ -is [Management.Automation.ValidateSetAttribute] }).ValidValues
$Scenario = $Definition.BaselineRuntime.stalkerGameplay
Assert-Result (($Scenario.observation.checklist.id -join ',') -ceq 'move-and-turn,fire-and-reload,stalker-frag,stalker-damage,stalker-death-and-player-frag,stalker-respawn') 'The versioned checklist covers each required action in order.'
Assert-Result ($Cases -ccontains 'StalkerGameplay') 'The checkpoint entry point must expose a separate stalker gameplay case.'

foreach ($Failure in $Failures) { [Console]::Error.WriteLine($Failure) }
if ($Failures.Count) { exit 1 }
Write-Host 'W1 stalker gameplay checks passed.'

