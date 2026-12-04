#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Scripts = Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows'
. (Join-Path $Scripts 'W0Evidence.ps1')
. (Join-Path $Scripts 'CoopLan.ps1')

$Failures = [Collections.Generic.List[string]]::new()
function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

$Guest = '192.168.10.22'
$HostAddress = '192.168.10.11'
$Server = 'DM ready: role=server peer=50 pid=100'
$Ready1 = 'DM ready: role=remote peer=41 pid=401'
$Ready2 = 'DM ready: role=remote peer=42 pid=402'
$Peer1 = "DM peer endpoint: peer=41 address=${Guest}:53501"
$Peer2 = "DM peer endpoint: peer=42 address=${Guest}:53502"
$Valid = "$Server`r`n$Peer2`r`n$Ready2`r`n$Peer1`r`n$Ready1"

Assert-Result (@(Get-CoopLanReadyPair $Valid $Guest).Count -eq 2) 'Readiness and endpoints identify two guests regardless of order.'
Assert-Result (@(Get-CoopLanReadyPair "$Valid`n$Ready1`n$Peer2" $Guest).Count -eq 2) 'Repetition of the same evidence is harmless.'
Assert-Result (@(Get-CoopLanReadyPair "$Ready1`n$Ready2`n$Peer1" $Guest).Count -eq 0) 'A ready peer must have a transport endpoint.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace($Peer2, 'DM peer endpoint: peer=42 address=127.0.0.1:53502')) $Guest).Count -eq 0) 'A loopback peer is not a LAN guest.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace($Peer2, 'DM peer endpoint: peer=42 address=192.168.10.23:53502')) $Guest).Count -eq 0) 'A connection from the wrong machine cannot satisfy this probe.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace('53502', '53501')) $Guest).Count -eq 0) 'Two connections must have different observed source endpoints.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace('pid=402', 'pid=401')) $Guest).Count -eq 0) 'One process cannot count as two guests.'
Assert-Result (@(Get-CoopLanReadyPair "$Valid`nDM peer endpoint: peer=42 address=${Guest}:53503" $Guest).Count -eq 0) 'Conflicting endpoints invalidate the peer record.'
Assert-Result (@(Get-CoopLanReadyPair "$Valid`nDM peer left: peer=41" $Guest).Count -eq 0) 'Departed peers do not count as simultaneous joins.'
Assert-Result (@(Get-CoopLanReadyPair "$Valid`nDM ready: role=remote peer=41 pid=419" $Guest).Count -eq 0) 'Conflicting process evidence cannot reuse a peer handle.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace('53502', '65536')) $Guest).Count -eq 0) 'Impossible UDP ports are rejected.'
Assert-Result (@(Get-CoopLanReadyPair ($Valid.Replace('peer=42', 'peer=4294967296')) $Guest).Count -eq 0) 'A handle outside the engine range fails without throwing.'

$Connect = "[SteamNetClient] Connecting to server at ${HostAddress}:5445"
$Configured = 'DM client ready: map=mp_atp'
Assert-Result (Test-CoopLanClientReady "$Connect`n$Configured" $HostAddress 5445 'mp_atp') 'Ready after connecting to the expected host and loading the expected map.'
Assert-Result (!(Test-CoopLanClientReady $Connect $HostAddress 5445 'mp_atp')) 'Transport connect says nothing about gameplay configuration.'
Assert-Result (!(Test-CoopLanClientReady "$Configured`n$Connect" $HostAddress 5445 'mp_atp')) 'A ready line before the transport attempt belongs to an older session.'
Assert-Result (!(Test-CoopLanClientReady "$Connect`n$Configured`n[SteamNetClient] ClosedByPeer" $HostAddress 5445 'mp_atp')) 'A remote close invalidates earlier readiness.'
Assert-Result (!(Test-CoopLanClientReady "$Connect`n$Configured" $HostAddress 5445 'mp_other')) 'A different map cannot pass.'
Assert-Result (!(Test-CoopLanClientReady "$Connect`n$Configured" $HostAddress 5446 'mp_atp')) 'An endpoint on the wrong port cannot pass.'
Assert-Result (!(Test-CoopLanClientReady "$Connect`n$Configured`n[SteamNetClient] Connecting to server at 192.168.10.13:5445" $HostAddress 5445 'mp_atp')) 'A different connection attempt invalidates readiness.'

$Commands = New-CoopLanCommands 'mp_atp' $HostAddress $Guest 5445
Assert-Result ($Commands.host -ccontains 'server(mp_atp/deathmatch/maxplayers=2/portsv=5445/public=0)') 'The host opens a private-listing DM session with two human slots.'
Assert-Result ($Commands.host -ccontains 'client(localhost/port=5445/name=CoopServer)') 'The internal simulation connection remains local.'
Assert-Result ($Commands.guests.Count -eq 2 -and $Commands.guests[0] -ccontains "client(${HostAddress}/port=5445/name=CoopGuest1)" -and
    $Commands.guests[1] -ccontains "client(${HostAddress}/port=5445/name=CoopGuest2)") 'Two independent guest commands target the supplied LAN host without relying on discovery.'
foreach ($Invalid in 'localhost', '127.1', '127.0.0.1', '0.0.0.0', '239.0.0.1', '192.168.1.010', $HostAddress) {
    $Rejected = $false
    try { $null = New-CoopLanCommands 'mp_atp' $HostAddress $Invalid 5445 }
    catch { $Rejected = $true }
    Assert-Result $Rejected "Reject invalid or same-machine guest address $Invalid."
}

& {
    $Definition = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'W0.json') | ConvertFrom-Json
    $Bundle = (Get-Location).Path
    $Config = $Definition.BaselineRuntime
    $Script:ProbeLog = $Valid
    $Calls = [Collections.Generic.List[string]]::new()
    function Wait-CoopLanOperator([string] $Prompt, [int] $Seconds, [object[]] $Children) {
        $Calls.Add('operator')
    }
    function Wait-W0Evidence([string] $Name, [int] $Seconds, [scriptblock] $Condition, [object[]] $Children) {
        if (!(& $Condition)) { throw "Synthetic evidence never reached $Name." }
    }
    function Start-W0Process([string] $Name, [string] $Program, [string[]] $Arguments, [string] $Runtime, [string[]] $Settings) {
        $Calls.Add($Name)
        Assert-Result ($Arguments -ccontains '-coop_lan_probe') 'Every actual launch enables the evidence markers.'
        [pscustomobject] @{ process = @{ Id = 100 }; entry = @{ name = $Name; stdout = "$Name.stdout.log" }; root = "w0-$Name" }
    }
    function Get-W0Log([string] $Path) {
        if ($Path -like '*server.stdout.log') { return $Script:ProbeLog }
        "$Connect`n$Configured"
    }
    function Get-W0EngineLog([string] $Runtime, [string] $Root) { "$Root.engine.log" }
    function Test-W0WritableAliases([string] $Output, [string] $Root) { return $Root -in @('w0-client-1', 'w0-client-2') }
    function Complete-W0Processes([object[]] $Children, [string] $Runtime) { $Calls.Add("cleanup-$($Children.Count)") }
    function Invoke-W0Observation($Observation, [int] $Port, [object[]] $Children) {
        Assert-Result ($Children.Count -eq 2 -and $Observation.checklist.Count -eq 2) 'Guest observations use both independent processes and the versioned checklist.'
        'runtime_observation_passed'
    }

    $Report = @{ runtime = @{} }
    $Outcome = Invoke-CoopLanRuntime 'runtime' 'mp_atp' $Config 'CoopLanHost' 'bin' $HostAddress $Guest 5445
    Assert-Result ($Outcome -ceq 'coop_lan_host_passed' -and $Report.runtime.readyPeers.Count -eq 2 -and $Report.runtime.wanIsolatedByOperator) 'The host records both ready peers and WAN attestation.'
    Assert-Result (($Calls -join ',') -ceq 'operator,server,operator,cleanup-1') 'The host waits for WAN isolation before launch and holds its own server for the guest checklist.'

    $Report = @{ runtime = @{} }
    $Calls.Clear()
    $Outcome = Invoke-CoopLanRuntime 'runtime' 'mp_atp' $Config 'CoopLanGuests' 'bin' $HostAddress $Guest 5445
    Assert-Result ($Outcome -ceq 'runtime_observation_passed' -and $Report.runtime.startupPassed -and $Report.runtime.wanIsolatedByOperator) 'The guest runtime records startup before the DM gameplay observation.'
    Assert-Result (($Calls -join ',') -ceq 'operator,client-1,client-2,cleanup-2') 'The guest waits for the host, launches two clients and cleans up both.'

    $Report = @{ runtime = @{} }
    $Calls.Clear()
    $Script:ProbeLog = "$Server`n$Ready1`n$Peer1"
    $Message = ''
    try { $null = Invoke-CoopLanRuntime 'runtime' 'mp_atp' $Config 'CoopLanHost' 'bin' $HostAddress $Guest 5445 }
    catch { $Message = $_.Exception.Message }
    Assert-Result ($Message -like '*two ready peers*' -and $Calls[-1] -ceq 'cleanup-1') 'A missing second guest fails and still cleans up the owned server.'
}

if ($Failures.Count) { throw ($Failures -join [Environment]::NewLine) }
Write-Host 'COOP-001 LAN evidence checks passed'

