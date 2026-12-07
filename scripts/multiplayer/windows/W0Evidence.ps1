function Write-W0CheckpointReport {
    param($Report, [string] $Path)

    $Report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $Path -Encoding utf8
}

function Get-W0ListenerOutcome {
    param([string] $Output, [int] $Port)

    if (@(Get-W0ReadyPeers $Output).Count -ne 0) { return 'ready' }

    $BindFailed = $false
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line -ceq "[SteamNetServer] Failed to listen on port $Port") {
            $BindFailed = $true
        }
        if ($BindFailed -and $Line -ceq 'Failed to start server.') { return 'failed' }
        if ($BindFailed -and $Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal)) {
            return 'continued'
        }
    }
    return 'pending'
}

function Get-W0RenderedMapOutcome {
    param([string] $Log, [string] $Map)
    $Trace = [regex]::Matches($Log, '(?m)^COOP-003 rendered map probe: map=([a-z0-9_-]+) phase=([a-z-]+)\r?$')
    if ($Log -cmatch '\[SteamNet(Server|Client)\] (Connecting|created on port)' -or
        @($Trace | Where-Object { $_.Groups[1].Value -cne $Map }).Count) {
        return 'failed'
    }
    $Phases = @($Trace | ForEach-Object { $_.Groups[2].Value }) -join '|'
    if ($Phases -ceq 'missing') { return 'missing' }
    if ($Phases -ceq 'version-rejected|cancelled|reopened|closed') { return 'ready' }
    return 'failed'
}

function Get-W0ActorPresentationOutcome {
    param([string] $Log, [string] $Map)
    $Trace = [regex]::Matches($Log, '(?m)^COOP-003 actor presentation: map=([a-z0-9_-]+) phase=([a-z-]+)([^\r\n]*)\r?$')
    if ($Log -cmatch '\[SteamNet(Server|Client)\] (Connecting|created on port)' -or
        @($Trace | Where-Object { $_.Groups[1].Value -cne $Map }).Count) {
        return 'failed'
    }
    $Phases = @($Trace | ForEach-Object { $_.Groups[2].Value }) -join '|'
    if ($Phases -ceq 'missing') { return 'missing' }
    if ($Phases -cne 'staged|bound|pose-applied|cleared') { return 'failed' }
    $Bodies = [regex]::Match($Trace[0].Groups[3].Value, '^ first=([1-9]\d*) second=([1-9]\d*)$')
    if (!$Bodies.Success -or $Bodies.Groups[1].Value -ceq $Bodies.Groups[2].Value) { return 'failed' }
    $First = ' body=' + $Bodies.Groups[1].Value
    if ($Trace[1].Groups[3].Value -cne $First -or $Trace[2].Groups[3].Value -cne $First -or $Trace[3].Groups[3].Value) {
        return 'failed'
    }
    return 'ready'
}

function Get-W0MapAuthorityOutcome {
    param([string] $Output, [string] $Map, [int] $Port, [int] $Ticks)

    $Next = 1
    $Listening = $false
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith('COOP-003 map tick: ', [StringComparison]::Ordinal)) {
            if ($Listening -or $Next -gt $Ticks -or $Line -cne "COOP-003 map tick: map=$Map tick=$Next clients=0 admission=closed") {
                return 'invalid'
            }
            ++$Next
        }
        elseif ($Line.StartsWith('[SteamNetServer] created on port ', [StringComparison]::Ordinal)) {
            if ($Listening -or $Next -ne $Ticks + 1 -or $Line -cne "[SteamNetServer] created on port $Port") { return 'invalid' }
            $Listening = $true
        }
        elseif (!$Listening -and ($Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal) -or
            $Line.StartsWith('DM ready: ', [StringComparison]::Ordinal))) {
            return 'invalid'
        }
    }
    if ($Listening) { return 'ready' }
    return 'pending'
}

function Get-W0MapPhysicsOutcome {
    param([string] $Output, [string] $Map, [int] $Port)

    $Prefix = 'COOP-003 map physics: '
    $Before = "${Prefix}map=$Map phase=before_admission status="
    $Client = "${Prefix}map=$Map phase=internal_client status="
    $Startup = ''
    $Attachment = ''
    $Listening = $false
    $Joining = $false
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith($Prefix, [StringComparison]::Ordinal)) {
            if (!$Startup -and !$Listening -and $Line -cin @("${Before}ready", "${Before}missing")) {
                $Startup = $Line.Substring($Before.Length)
            }
            elseif ($Joining -and !$Attachment -and $Line -cin @("${Client}reused", "${Client}created")) {
                $Attachment = $Line.Substring($Client.Length)
            }
            else { return 'invalid' }
        }
        elseif (!$Startup -and $Line.StartsWith('COOP-003 map tick: ', [StringComparison]::Ordinal)) {
            return 'invalid'
        }
        elseif ($Line.StartsWith('[SteamNetServer] created on port ', [StringComparison]::Ordinal)) {
            if (!$Startup -or $Listening -or $Line -cne "[SteamNetServer] created on port $Port") { return 'invalid' }
            $Listening = $true
        }
        elseif ($Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal)) {
            if (!$Listening) { return 'invalid' }
            $Joining = $true
        }
        elseif (!$Attachment -and $Line.StartsWith('DM ready: role=server ', [StringComparison]::Ordinal)) {
            return 'invalid'
        }
    }

    if (!$Attachment) { return 'pending' }
    if ($Startup -ceq 'ready' -and $Attachment -ceq 'reused') { return 'ready' }
    if ($Startup -ceq 'missing' -and $Attachment -ceq 'created') { return 'late' }
    return 'invalid'
}

function Get-W0WorkerCombatOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-003 worker combat: ' @('queued', 'hit', 'death', 'stable')
}

function Get-W0WorkerAnomalyDamageOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-004 worker anomaly damage: ' @('advanced', 'blowout', 'damage') `
        -AllowGaps -AllowSharedTick -MissingAfterAnyPhase
}

function Get-W0WorkerGrenadeOutcome {
    param([string] $Output, [string] $Map)
    $Prefix = 'COOP-004 worker grenade: '
    $Outcome = Get-W0WorkerPhasesOutcome $Output $Map $Prefix @('armed', 'exploded', 'damage') `
        -AllowGaps -AllowSharedTick -MissingAfterAnyPhase
    if ($Outcome -cnotin @('pending', 'missing', 'ready')) { return $Outcome }

    $Pattern = '(?m)^' + [regex]::Escape("${Prefix}map=$Map phase=") + '(?:armed|exploded|damage|missing) tick=([0-9]+) clients=0\r?$'
    $Records = [regex]::Matches($Output, $Pattern)
    # One second to detonate, then up to three seconds for the native blast wave.
    if ($Records.Count -ge 2 -and [uint64] $Records[1].Groups[1].Value - [uint64] $Records[0].Groups[1].Value -ne 50) {
        return 'invalid'
    }
    if ($Records.Count -eq 3) {
        $BlastAge = [uint64] $Records[2].Groups[1].Value - [uint64] $Records[1].Groups[1].Value
        if ($BlastAge -gt 150 -or ($Outcome -ceq 'missing' -and $BlastAge -ne 150)) { return 'invalid' }
    }
    return $Outcome
}

function Get-W0WorkerMutantMeleeOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-004 worker mutant melee: ' @('seeded', 'steered', 'melee') `
        -AllowGaps -AllowSharedTick -MissingAfterAnyPhase
}

function Get-W0WorkerStalkerOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-003 worker stalkers: ' @('armed', 'hit', 'death') -AllowGaps -AllowSharedTick
}

function Get-W0WorkerActorOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-003 worker actors: ' @(
        'registered', 'spawned', 'ticked', 'firsthit', 'secondhit', 'removed', 'continued', 'cleared') -AllowGaps
}

$W0EncounterPrefix = 'COOP-004 worker encounter: '
$W0EncounterPhases = @('seeded', 'steered', 'melee', 'stalker', 'armed', 'exploded', 'grenade', 'anomaly')
# The probe arms a 1000 ms fuse, which detonates on the fiftieth 20 ms tick.
$W0EncounterFuseTicks = 50

function Get-W0WorkerEncounterOutcome {
    param([string] $Output, [string] $Map)
    $Outcome = Get-W0WorkerPhasesOutcome $Output $Map $W0EncounterPrefix $W0EncounterPhases `
        -AllowGaps -AllowSharedTick -MissingAfterAnyPhase
    if ($Outcome -cnotin @('ready', 'pending', 'missing')) { return $Outcome }
    $Pattern = '(?m)^' + [regex]::Escape("${W0EncounterPrefix}map=$Map phase=") + '([a-z]+) tick=([0-9]+) clients=0\r?$'
    $Records = [regex]::Matches($Output, $Pattern)
    for ($Index = 1; $Index -lt $Records.Count; ++$Index) {
        $Previous = $Records[$Index - 1]
        $Current = $Records[$Index]
        if ([uint64] $Previous.Groups[2].Value -eq [uint64] $Current.Groups[2].Value) {
            $Pair = "$($Previous.Groups[1].Value) $($Current.Groups[1].Value)"
            if ($Pair -cnotin @('steered melee', 'exploded grenade')) { return 'invalid' }
        }
    }
    $Fuse = @($Records | Where-Object { $_.Groups[1].Value -cin @('armed', 'exploded') })
    if ($Fuse.Count -eq 2 -and [uint64] $Fuse[1].Groups[2].Value - [uint64] $Fuse[0].Groups[2].Value -ne $W0EncounterFuseTicks) {
        return 'invalid'
    }
    return $Outcome
}

function Get-W0WorkerEncounterReached {
    param([string] $Output, [string] $Map)
    $Pattern = '(?m)^' + [regex]::Escape("${W0EncounterPrefix}map=$Map phase=") + '([a-z]+) tick='
    $Reached = @([regex]::Matches($Output, $Pattern) | ForEach-Object { $_.Groups[1].Value } | Where-Object { $_ -cne 'missing' })
    if ($Reached.Count) { return $Reached[-1] }
    return $null
}

function Get-W0SurvivorSnapshotOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-003 survivor snapshot: ' @(
        'ready', 'captured', 'restored', 'checked') -AllowGaps
}

function Get-W0WorkerLocalEventsOutcome {
    param([string] $Output, [string] $Map)
    return Get-W0WorkerPhasesOutcome $Output $Map 'COOP-003 local events: ' @('queued', 'spawned', 'dropped', 'taken', 'destroyed')
}

function Get-W0WorkerPhasesOutcome {
    param([string] $Output, [string] $Map, [string] $Prefix, [string[]] $Phases, [switch] $AllowGaps, [switch] $MissingAfterAnyPhase, [switch] $AllowSharedTick)

    $Pattern = '^' + [regex]::Escape("${Prefix}map=$Map phase=") + '([a-z]+) tick=([0-9]+) clients=0$'
    $Next = 0
    $PreviousTick = [uint64] 0
    $Missing = $false
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith('[SteamNetServer] created on port ', [StringComparison]::Ordinal) -or
            $Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal)) {
            return 'network_started'
        }
        if ($Line -ceq "COOP-003 native worker: map=$Map phase=failed") { return 'failed' }
        if (!$Line.StartsWith($Prefix, [StringComparison]::Ordinal)) { continue }
        if ($Missing -or $Next -ge $Phases.Count -or $Line -cnotmatch $Pattern) { return 'invalid' }
        $Tick = [uint64] 0
        if (![uint64]::TryParse($Matches[2], [ref] $Tick) -or !$Tick -or $Tick -lt $PreviousTick -or
            ($Tick -eq $PreviousTick -and (!$AllowSharedTick -or $Matches[1] -ceq 'missing')) -or
            ($Next -and !$AllowGaps -and $Tick -ne ($PreviousTick + 1))) {
            return 'invalid'
        }
        if (($Next -eq 1 -or ($MissingAfterAnyPhase -and $Next -gt 1)) -and $Matches[1] -ceq 'missing') { $Missing = $true }
        elseif ($Matches[1] -cne $Phases[$Next]) { return 'invalid' }
        $PreviousTick = $Tick
        ++$Next
    }
    if ($Missing) { return 'missing' }
    if ($Next -eq $Phases.Count) { return 'ready' }
    return 'pending'
}

function Get-W0NativeWorkerOutcome {
    param([string] $Output, [string] $Map)

    $Prefix = 'COOP-003 native worker: '
    $Pattern = '^' + [regex]::Escape("${Prefix}map=$Map phase=") + '([a-z]+) tick=([0-9]+) steps=([0-9]+) clients=0$'
    $Phases = @('attached', 'removed', 'running')
    $Next = 0
    $PreviousTick = [uint64] 0
    $PreviousSteps = [uint64] 0
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith('[SteamNetServer] created on port ', [StringComparison]::Ordinal) -or
            $Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal)) {
            return 'network_started'
        }
        if (!$Line.StartsWith($Prefix, [StringComparison]::Ordinal)) { continue }
        if ($Line -ceq "${Prefix}map=$Map phase=failed") { return 'failed' }
        if ($Next -ge $Phases.Count -or $Line -cnotmatch $Pattern -or $Matches[1] -cne $Phases[$Next]) { return 'invalid' }
        $Tick = [uint64] 0
        $Steps = [uint64] 0
        if (![uint64]::TryParse($Matches[2], [ref] $Tick) -or ![uint64]::TryParse($Matches[3], [ref] $Steps) -or
            $Tick -le $PreviousTick -or $Steps -lt $PreviousSteps -or ($Next -eq 1 -and $Steps -eq $PreviousSteps)) {
            return 'invalid'
        }
        $PreviousTick = $Tick
        $PreviousSteps = $Steps
        ++$Next
    }
    if ($Next -eq $Phases.Count) { return 'ready' }
    return 'pending'
}

function Get-W0MapObjectsOutcome {
    param([string] $Output, [string] $Map)

    $Prefix = 'COOP-003 map objects: '
    $Outcome = 'pending'
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith($Prefix, [StringComparison]::Ordinal)) {
            if ($Outcome -cne 'pending') { return 'invalid' }
            $Expected = "${Prefix}map=$Map status="
            $Suffix = ' clients=0 admission=closed'
            if (!$Line.StartsWith($Expected, [StringComparison]::Ordinal) -or
                !$Line.EndsWith($Suffix, [StringComparison]::Ordinal)) { return 'invalid' }
            $Outcome = $Line.Substring($Expected.Length, $Line.Length - $Expected.Length - $Suffix.Length)
            if ($Outcome -cnotin @('ready', 'missing', 'fixture_error', 'failed')) { return 'invalid' }
        }
        elseif ($Outcome -ceq 'pending' -and (
            $Line.StartsWith('COOP-003 map tick: ', [StringComparison]::Ordinal) -or
            $Line.StartsWith('[SteamNetServer] created on port ', [StringComparison]::Ordinal) -or
            $Line.StartsWith('[SteamNetClient] Connecting to server at ', [StringComparison]::Ordinal))) { return 'invalid' }
    }
    return $Outcome
}

function Get-W1NavigationOutcome {
    param([string] $Output, [string] $Map, [bool] $ServerReady, [bool] $RequireBeforeListener)

    $Ready = $false
    $Opened = $false
    $Late = $false
    $FailurePrefix = "W1 navigation: status=failed map=$Map reason="
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line.StartsWith($FailurePrefix, [StringComparison]::Ordinal) -and $Line.Length -gt $FailurePrefix.Length) {
            return 'failed'
        }
        if ($Line -ceq "W1 navigation: status=ready map=$Map") { $Ready = $true }
        if ($RequireBeforeListener -and $Line -cmatch '^\[SteamNetServer\] created on port [0-9]+$') {
            $Opened = $true
            $Late = $Late -or !$Ready
        }
    }
    if ($Late) { return 'late' }
    if ($Ready) {
        if ($RequireBeforeListener -and $ServerReady -and !$Opened) { return 'not_listening' }
        return 'ready'
    }
    if ($ServerReady) { return 'not_loaded' }
    return 'pending'
}

function Get-W1RejectionOutcome {
    param([string] $Output, [string] $Map, [string] $Fault)

    if ($Output -cmatch '(?m)^\[SteamNetServer\] (created on port |Failed to (open listener|listen) on port )' -or
        $Output -cmatch '(?m)^\[SteamNetClient\] Connecting to server at ' -or
        @(Get-W0ReadyPeers $Output).Count -ne 0) {
        return 'continued'
    }

    $Expected = switch ($Fault) {
        'MissingGrid' { 'file=level.ai reason=missing or invalid native grid' }
        'MissingPackage' { 'file=level.navlinks reason=navigation package missing' }
        'CorruptPackage' { 'file=level.navlinks reason=traversal size or SHA-256 mismatch' }
        default { throw "Unknown navigation fault $Fault." }
    }
    $Diagnostic = '^Arena navigation: map=' + [regex]::Escape($Map) + '( version=[^ ]+)? ' + [regex]::Escape($Expected) + '$'
    $FailurePrefix = "W1 navigation: status=failed map=$Map reason="
    $SawAsset = $false
    $SawRejection = $false
    $Failed = $false
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line -ceq "W1 navigation: status=ready map=$Map") { return 'continued' }
        if ($Line -cmatch $Diagnostic) { $SawAsset = $true }
        if ($SawAsset -and $Line.StartsWith($FailurePrefix, [StringComparison]::Ordinal) -and
            $Line.Length -gt $FailurePrefix.Length) { $SawRejection = $true }
        if ($SawRejection -and $Line -ceq 'Failed to start server.') { $Failed = $true }
    }
    if ($Failed) { return 'rejected' }
    return 'pending'
}

function Get-W0ReadyPeers {
    param([string] $Output)

    $Seen = [System.Collections.Generic.HashSet[string]]::new()
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line -cmatch '^DM ready: role=(server|remote) peer=([1-9][0-9]{0,9}) pid=([1-9][0-9]{0,9})$') {
            $Peer = [uint32] 0
            $ProcessId = [uint32] 0
            if ([uint32]::TryParse($Matches[2], [ref] $Peer) -and [uint32]::TryParse($Matches[3], [ref] $ProcessId) -and $Seen.Add($Line)) {
                [pscustomobject] @{ role = $Matches[1]; peer = $Peer; pid = $ProcessId }
            }
        }
    }
}

function Test-W0WritableAliases {
    param([string] $Output, [string] $Root)

    $Expected = @{
        '$app_data_root$' = "$Root\"
        '$logs$' = "$Root\logs\"
        '$game_saves$' = "$Root\savedgames\"
        '$screenshots$' = "$Root\screenshots\"
        '$downloads$' = "$Root\"
    }
    $RequiredAliases = @($Expected.Keys)
    foreach ($Line in ($Output -split '\r?\n')) {
        if ($Line -cmatch '^FS alias (\$[a-z_]+\$) = (.+)$' -and $Matches[1] -in $RequiredAliases) {
            if (!$Expected.ContainsKey($Matches[1]) -or $Expected[$Matches[1]] -ine $Matches[2]) { return $false }
            $Expected.Remove($Matches[1])
        }
    }
    return $Expected.Count -eq 0
}

function Test-W0RemotePair {
    param([object[]] $Peers, [uint32[]] $ProcessIds)

    $Remote = @($Peers | Where-Object { $_.role -ceq 'remote' -and $_.pid -in $ProcessIds })
    return $Remote.Count -eq 2 -and $Remote[0].pid -ne $Remote[1].pid -and $Remote[0].peer -ne $Remote[1].peer
}

function Get-W1StalkerTrace {
    param([string] $Output, [string] $Process, [string] $Role)

    $Lives = [System.Collections.Generic.List[object]]::new()
    $Trace = [ordered] @{ process = $Process; role = $Role; lives = $Lives; error = $null }
    $LastNewline = $Output.LastIndexOf("`n", [StringComparison]::Ordinal)
    if ($LastNewline -lt 0) { return $Trace }
    foreach ($Line in ($Output.Substring(0, $LastNewline + 1) -split '\r?\n')) {
        if ($Line -cnotmatch '^W1 stalker: role=(authority|replica|inactive) event=(spawn|think|death) body=([0-9]{1,5})$') { continue }
        $Event = $Matches[2]
        $Body = [int] $Matches[3]
        if ($Matches[1] -cne $Role -or $Body -ge 65535) {
            $Trace.error = "$Process reported an invalid body or role: $Line"
            break
        }
        $Current = if ($Lives.Count) { $Lives[$Lives.Count - 1] }
        if ($Event -ceq 'spawn') {
            if ($Current -and !$Current.died) {
                $Trace.error = "$Process reported a second live stalker. Use a fixture with one bot."
                break
            }
            $Lives.Add([ordered] @{ body = $Body; thought = $false; died = $false })
        }
        elseif (!$Current -or $Current.body -ne $Body -or $Current.died) {
            $Trace.error = "$Process reported $Event outside the active stalker life: $Line"
            break
        }
        elseif ($Event -ceq 'death') { $Current.died = $true }
        elseif ($Role -ceq 'authority') { $Current.thought = $true }
        else {
            $Trace.error = "$Process ran the stalker planner on a replica."
            break
        }
    }
    return $Trace
}

function Get-W1GameplayEvidence {
    param([string] $ServerOutput, [string] $FirstClientOutput, [string] $SecondClientOutput, [switch] $RequireRespawn, [int] $StartupBody = -1)

    $Peers = @(
        Get-W1StalkerTrace $ServerOutput 'server' 'authority'
        Get-W1StalkerTrace $FirstClientOutput 'client-1' 'replica'
        Get-W1StalkerTrace $SecondClientOutput 'client-2' 'replica'
    )
    $Result = [ordered] @{ status = 'pending'; reason = $null; peers = $Peers }
    $RequiredLives = if ($RequireRespawn) { 2 } else { 1 }
    $Authority = $Peers[0].lives
    if ($StartupBody -ge 0 -and $Authority.Count -gt 0 -and $Authority[0].body -ne $StartupBody) {
        $Result.status = 'failed'
        $Result.reason = "Final logs do not contain the startup stalker body $StartupBody as their first life."
        return $Result
    }
    foreach ($Peer in $Peers) {
        if ($Peer.error) {
            $Result.status = 'failed'
            $Result.reason = $Peer.error
            return $Result
        }
        $PeerLives = $Peer.lives
        if ($PeerLives.Count -gt $RequiredLives -or ($PeerLives.Count -eq $RequiredLives -and $PeerLives[$RequiredLives - 1].died)) {
            $Result.status = 'failed'
            $Result.reason = "$($Peer.process) reported an unexpected stalker lifecycle."
            return $Result
        }
        $ComparableLives = [Math]::Min($Authority.Count, $PeerLives.Count)
        for ($Index = 0; $Index -lt $ComparableLives; ++$Index) {
            if ($Authority[$Index].body -ne $PeerLives[$Index].body) {
                $Result.status = 'failed'
                $Result.reason = "$($Peer.process) disagreed with the server on the stalker body for life $($Index + 1)."
                return $Result
            }
        }
    }
    if (!@($Peers | Where-Object { $_.lives.Count -lt $RequiredLives }).Count -and
        !@($Authority | Where-Object { !$_.thought }).Count) {
        $Result.status = 'ready'
    }
    return $Result
}
