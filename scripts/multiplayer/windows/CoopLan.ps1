function Get-CoopLanReadyPair {
    param([string] $Output, [string] $GuestAddress)

    $Endpoints = @{}
    $Departed = [Collections.Generic.HashSet[uint32]]::new()
    foreach ($Line in $Output -split '\r?\n') {
        $Peer = [uint32] 0
        $Port = [uint16] 0
        if ($Line -cmatch '^DM peer endpoint: peer=([1-9][0-9]{0,9}) address=([0-9.]+):([1-9][0-9]{0,4})$' -and
            [uint32]::TryParse($Matches[1], [ref] $Peer) -and [uint16]::TryParse($Matches[3], [ref] $Port)) {
            $Endpoint = @{ address = $Matches[2]; port = $Port }
            if (!$Endpoints.ContainsKey($Peer)) {
                $Endpoints[$Peer] = $Endpoint
            }
            elseif ($Endpoints[$Peer].address -cne $Endpoint.address -or $Endpoints[$Peer].port -ne $Port) {
                return
            }
        }
        elseif ($Line -cmatch '^DM peer left: peer=([1-9][0-9]{0,9})$' -and [uint32]::TryParse($Matches[1], [ref] $Peer)) {
            $null = $Departed.Add($Peer)
        }
    }

    $Remote = @(Get-W0ReadyPeers $Output | Where-Object { $_.role -ceq 'remote' -and !$Departed.Contains($_.peer) })
    if ($Remote.Count -ne 2 -or $Remote[0].peer -eq $Remote[1].peer -or $Remote[0].pid -eq $Remote[1].pid) { return }
    $First = $Endpoints[$Remote[0].peer]
    $Second = $Endpoints[$Remote[1].peer]
    if (!$First -or !$Second -or $First.address -cne $GuestAddress -or $Second.address -cne $GuestAddress -or
        $First.port -eq $Second.port) { return }
    foreach ($Ready in $Remote) {
        [ordered] @{ peer = $Ready.peer; pid = $Ready.pid; address = $GuestAddress; port = $Endpoints[$Ready.peer].port }
    }
}

function Test-CoopLanClientReady {
    param([string] $Output, [string] $HostAddress, [int] $Port, [string] $Map)

    $Connecting = $false
    $Ready = $false
    foreach ($Line in $Output -split '\r?\n') {
        if ($Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal)) {
            $Connecting = $Line -ceq "[SteamNetClient] Connecting to server at ${HostAddress}:$Port"
            $Ready = $false
        }
        elseif ($Line -cin @('[SteamNetClient] ClosedByPeer', '[SteamNetClient] ProblemDetectedLocally', '- [SteamNetClient] destroy connection')) {
            $Connecting = $false
            $Ready = $false
        }
        elseif ($Connecting -and $Line.StartsWith('DM client ready: map=', [StringComparison]::Ordinal)) {
            $Ready = $Line -ceq "DM client ready: map=$Map"
        }
    }
    return $Ready
}

function New-CoopLanCommands {
    param([string] $Map, [string] $HostAddress, [string] $GuestAddress, [int] $Port)

    foreach ($Address in $HostAddress, $GuestAddress) {
        $Parsed = $null
        if (![Net.IPAddress]::TryParse($Address, [ref] $Parsed) -or
            $Parsed.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork -or $Parsed.ToString() -cne $Address -or
            $Parsed.GetAddressBytes()[0] -in @(0, 127) -or $Parsed.GetAddressBytes()[0] -ge 224) {
            throw "Use a canonical unicast IPv4 address on the LAN. Received '$Address'."
        }
    }
    if ($HostAddress -ceq $GuestAddress) { throw 'Use an independent Windows guest machine.' }
    if ($Map -cnotmatch '^[a-z0-9_-]{1,63}$' -or $Port -lt 1 -or $Port -gt 65535) { throw 'Invalid LAN map or UDP port.' }

    @{
        host = @('-coop_lan_probe', '-start', "server($Map/deathmatch/maxplayers=2/portsv=$Port/public=0)", "client(localhost/port=$Port/name=CoopServer)")
        guests = @(
            ,@('-coop_lan_probe', '-r2', '-start', "client($HostAddress/port=$Port/name=CoopGuest1)")
            ,@('-coop_lan_probe', '-r2', '-start', "client($HostAddress/port=$Port/name=CoopGuest2)")
        )
    }
}

function Confirm-CoopLanInterfaces {
    param([string] $LocalAddress, [string] $OtherAddress)

    $Addresses = @([Net.NetworkInformation.NetworkInterface]::GetAllNetworkInterfaces() |
        Where-Object OperationalStatus -EQ Up |
        ForEach-Object { $_.GetIPProperties().UnicastAddresses.Address.IPAddressToString })
    if ($LocalAddress -cnotin $Addresses -or $OtherAddress -cin $Addresses) {
        throw "Expected $LocalAddress on an active interface of this PC and $OtherAddress on the other PC."
    }
}

function Wait-CoopLanOperator {
    param([string] $Prompt, [int] $Seconds, [object[]] $Children)

    Write-Host "$Prompt Press Enter to continue or Q to stop."
    Wait-W0Evidence 'LAN operator confirmation' $Seconds {
        if (![Console]::KeyAvailable) { return $false }
        $Key = [Console]::ReadKey($true).Key
        if ($Key -eq 'Q') { throw 'LAN checkpoint stopped by the operator.' }
        return $Key -eq 'Enter'
    } $Children
}

function Invoke-CoopLanRuntime {
    param([string] $Runtime, [string] $Map, $Config, [string] $Case, [string] $BinaryDirectory,
        [string] $HostAddress, [string] $GuestAddress, [int] $Port)

    $Commands = New-CoopLanCommands $Map $HostAddress $GuestAddress $Port
    $Report.runtime.port = $Port
    $Report.runtime.lanHost = $HostAddress
    $Report.runtime.lanGuest = $GuestAddress
    $Report.runtime.wanIsolatedByOperator = $false
    $Children = @()
    try {
        if ($Case -ceq 'CoopLanHost') {
            Wait-CoopLanOperator 'Build and staging finished. Disconnect the WAN while leaving both PCs on the LAN.' $Config.coopLan.rendezvousSeconds @()
            $Report.runtime.wanIsolatedByOperator = $true
            $Server = Start-W0Process 'server' (Join-Path $BinaryDirectory 'xrServerCLI.exe') $Commands.host $Runtime
            $Children += $Server
            $Output = Join-Path $Bundle $Server.entry.stdout
            Wait-W0Evidence 'dedicated LAN server readiness' $Config.serverTimeoutSeconds {
                $Log = Get-W0Log $Output
                if ($Log -cmatch '(?m)^Failed to start server\.\r?$') { throw 'The server reported startup failure. See server.stdout.log.' }
                @(Get-W0ReadyPeers $Log | Where-Object { $_.role -ceq 'server' -and $_.pid -eq $Server.process.Id }).Count -eq 1
            } $Children
            Write-Host "LAN host ready at ${HostAddress}:$Port. Start the guest launch on $GuestAddress."
            Wait-W0Evidence 'two ready peers from the LAN guest PC' $Config.coopLan.rendezvousSeconds {
                $Report.runtime.readyPeers = @(Get-CoopLanReadyPair (Get-W0Log $Output) $GuestAddress)
                return $Report.runtime.readyPeers.Count -eq 2
            } $Children
            $Report.runtime.startupPassed = $true
            Wait-CoopLanOperator 'Keep this server open until the guest gameplay checklist finishes.' $Config.coopLan.rendezvousSeconds $Children
            return 'coop_lan_host_passed'
        }

        Wait-CoopLanOperator "Wait for the other PC to report LAN host ready at ${HostAddress}:$Port and confirm this PC is isolated from the WAN." $Config.coopLan.rendezvousSeconds @()
        $Report.runtime.wanIsolatedByOperator = $true
        $ClientExecutable = Join-Path $BinaryDirectory 'xrEngine.exe'
        foreach ($Index in 0..1) {
            $Children += Start-W0Process "client-$($Index + 1)" $ClientExecutable $Commands.guests[$Index] $Runtime @('rs_fullscreen 0')
        }
        foreach ($Child in $Children) {
            Wait-W0Evidence "map readiness and isolated writable paths for $($Child.entry.name)" $Config.clientTimeoutSeconds {
                $Log = Get-W0EngineLog $Runtime $Child.root
                if (!$Log) { return $false }
                $Output = Get-W0Log $Log
                (Test-CoopLanClientReady $Output $HostAddress $Port $Map) -and (Test-W0WritableAliases $Output $Child.root)
            } $Children
        }
        $Report.runtime.startupPassed = $true
        return Invoke-W0Observation $Config.coopLan.observation $Port $Children
    }
    finally { Complete-W0Processes $Children $Runtime }
}

