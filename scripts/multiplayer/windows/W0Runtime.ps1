function Copy-W0RuntimeAssets {
    param([string] $Install, [string] $Runtime, $Config)

    $Robocopy = (Get-Command robocopy -CommandType Application | Select-Object -First 1).Source
    $CopyFlags = @('/XJ', '/R:0', '/W:0', '/NFL', '/NDL', '/NP')
    foreach ($Directory in $Config.assetDirectories) {
        $InputPath = Join-Path $Install $Directory
        if (!(Test-Path -LiteralPath $InputPath -PathType Container)) { continue }
        if ((Get-Item -LiteralPath $InputPath).Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Use a physical asset directory for $InputPath."
        }
        $OutputPath = Join-Path $Runtime $Directory
        $null = Invoke-CheckpointStep "stage-$Directory" $Robocopy (@($InputPath, $OutputPath, '/E') + $CopyFlags) $Bundle $Config.assetCopyTimeoutSeconds (0..7)
    }
    $null = Invoke-CheckpointStep 'stage-root-archives' $Robocopy (@($Install, $Runtime, '*.db*', '*.xdb*') + $CopyFlags) $Bundle $Config.assetCopyTimeoutSeconds (0..7)
    Copy-Item -LiteralPath (Join-Path $Source 'fsgame.ltx'), (Join-Path $Source '.xrignore') -Destination $Runtime
}

function Get-W0CoopDamageProbe {
    param([string] $Case)
    switch ($Case) {
        'MapWorkerMutantMelee' {
            return @{ name = 'mutant melee'; argument = '-coop_map_worker_mutant_melee_probe'
                readOutcome = 'Get-W0WorkerMutantMeleeOutcome'; field = 'workerMutantMelee'; success = 'coop_worker_mutant_melee_passed' }
        }
        'MapWorkerGrenade' {
            return @{ name = 'grenade'; argument = '-coop_map_worker_grenade_probe'
                readOutcome = 'Get-W0WorkerGrenadeOutcome'; field = 'workerGrenade'; success = 'coop_worker_grenade_passed' }
        }
        'MapWorkerAnomalyDamage' {
            return @{ name = 'anomaly damage'; argument = '-coop_map_worker_anomaly_damage_probe'
                readOutcome = 'Get-W0WorkerAnomalyDamageOutcome'; field = 'workerAnomalyDamage'; success = 'coop_worker_anomaly_damage_passed' }
        }
        'MapWorkerEncounter' {
            return @{ name = 'combined encounter'; argument = '-coop_map_worker_encounter_probe'
                readOutcome = 'Get-W0WorkerEncounterOutcome'; field = 'workerEncounter'; success = 'coop_worker_encounter_passed'
                readProgress = 'Get-W0WorkerEncounterReached' }
        }
    }
}

function Initialize-W0Runtime {
    param([string] $GameDataRoot, [string] $Map, $Config, [string] $Workspace, [string] $StalkerProfiles)

    if (!$IsWindows -or ![Environment]::UserInteractive) { throw 'W0 runtime requires an interactive Windows desktop.' }
    $StalkerGameplay = $RuntimeCase -eq 'StalkerGameplay'
    $RenderedStalkers = $RuntimeCase -eq 'CoopRenderedStalkers'
    $DamageProbe = Get-W0CoopDamageProbe $RuntimeCase
    $StalkerFixture = $RenderedStalkers -or $DamageProbe -or $RuntimeCase -in @('StalkerGameplay', 'MapWorkerCombat', 'MapWorkerStalkerCombat')
    $ActorFixture = $RuntimeCase -in @('MapWorkerActors', 'MapWorkerSnapshot')
    if (($RuntimeCase -eq 'Observe' -or $StalkerGameplay) -and [Console]::IsInputRedirected) {
        throw "Run $RuntimeCase from a PowerShell terminal with keyboard input."
    }
    if (!$GameDataRoot -or !$Map) { throw 'Specify -GameDataRoot and -Map for W0 runtime.' }
    $InstallItem = Get-Item -LiteralPath $GameDataRoot
    if (!$InstallItem.PSIsContainer -or ($InstallItem.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Use a physical game-data directory for -GameDataRoot.'
    }
    $Install = $InstallItem.FullName
    $InstallPrefix = [IO.Path]::TrimEndingDirectorySeparator($Install) + [IO.Path]::DirectorySeparatorChar
    if ($Bundle.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Use a results root outside the game-data installation.'
    }
    if ($Workspace.StartsWith($InstallPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Use a workspace root outside the game-data installation.'
    }
    $Report.runtime = [ordered] @{ case = $RuntimeCase; map = $Map; inputFiles = @(); port = $null; processes = @(); readyPeers = @(); startupPassed = $false; stage = 'asset preflight'; timedOut = $false }

    if ($ActorFixture -or $RuntimeCase -in @('MapAuthority', 'MapObjects', 'MapWorker', 'MapWorkerEvents', 'MapWorkerCombat', 'MapWorkerStalkerCombat')) { $Report.workItems = $Config.mapAuthority.workItems }
    if ($DamageProbe) { $Report.workItems = @('COOP-004') }

    if ($StalkerFixture) {
        if ($StalkerGameplay) { $Report.workItems = $Config.stalkerGameplay.workItems }
        $Report.runtime.fixtureStatus = 'pending'
    }
    $MapDirectory = Join-Path $Install "gamedata/levels/$Map"
    $MapFiles = @('level', 'level.ltx', 'level.geom', 'level.cform') | ForEach-Object { Join-Path $MapDirectory $_ }
    if (@($MapFiles | Where-Object { !(Test-Path -LiteralPath $_ -PathType Leaf) }).Count -ne 0) {
        $MapFiles = @(Get-ChildItem -LiteralPath (Join-Path $Install 'mp') -File -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -like "$Map.db*" -or $_.Name -like "$Map.xdb*" } | ForEach-Object FullName)
        if (!$MapFiles.Count) {
            if ($StalkerFixture) { $Report.runtime.fixtureStatus = 'missing' }
            throw "Missing fixture for $Map. Supply a loose level or a map-named archive in mp/."
        }
    }

    if ($StalkerFixture -or $ActorFixture -or $RuntimeCase -eq 'StalkerNavigation') {
        if ($RuntimeCase -eq 'StalkerNavigation') { $Report.workItems = $Config.stalkerNavigation.workItems }
        $Report.runtime.navigationStatus = 'pending'
        if (Test-Path -LiteralPath (Join-Path $MapDirectory 'alife.spawn')) {
            if ($StalkerFixture) { $Report.runtime.fixtureStatus = 'invalid' }
            throw 'Use the W1 staging script to prepare a map with level.ai and no alife.spawn.'
        }
        $RequiredFiles = @($Config.stalkerNavigation.files)
        if ($StalkerFixture) { $RequiredFiles += $Config.stalkerGameplay.files }
        foreach ($Name in $RequiredFiles) {
            $Path = Join-Path $MapDirectory $Name
            $Asset = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
            if (!$Asset -or $Asset.PSIsContainer -or ($Asset.Attributes -band [IO.FileAttributes]::ReparsePoint) -or !$Asset.Length) {
                if ($StalkerFixture) { $Report.runtime.fixtureStatus = 'missing' }
                throw "W1 $RuntimeCase fixture requires a nonempty loose file at $Path."
            }
            $MapFiles += $Asset.FullName
        }
        if ($Config.stalkerNavigation.files -contains 'level.navlinks') {
            $MapFiles += @(Get-ChildItem -LiteralPath $MapDirectory -File | Where-Object {
                $_.Name -in @('level.spawn', 'w1-fixture.json') -or $_.Name -match '^level_\d+\.cform$'
            } | ForEach-Object FullName)
            $Materials = Join-Path $Install 'gamedata/gamemtl.xr'
            if (Test-Path -LiteralPath $Materials -PathType Leaf) {
                $MapFiles += $Materials
            }
        }
    }

    if ($RuntimeCase -ceq 'ActorPresentation') {
        $WalkGrid = Join-Path $MapDirectory 'level.ai'
        if (!(Test-Path -LiteralPath $WalkGrid -PathType Leaf) -or
            (Test-Path -LiteralPath (Join-Path $MapDirectory 'alife.spawn'))) {
            throw 'The actor presentation checkpoint needs a loose W1 walk grid and no alife.spawn.'
        }
        $MapFiles += $WalkGrid
    }

    if ($RenderedStalkers) {
        $ProfileAsset = Get-Item -LiteralPath $StalkerProfiles -ErrorAction SilentlyContinue
        $SystemSettings = Get-Item -LiteralPath (Join-Path $Install 'gamedata/configs/system.ltx') -ErrorAction SilentlyContinue
        if ($ProfileAsset -isnot [IO.FileInfo] -or !$ProfileAsset.Length -or $SystemSettings -isnot [IO.FileInfo] -or !$SystemSettings.Length) {
            $Report.runtime.fixtureStatus = 'missing'
            throw 'The rendered stalker checkpoint needs a local profile LTX and loose gamedata/configs/system.ltx in the game-data copy.'
        }
        $ProfileText = Get-Content -LiteralPath $ProfileAsset.FullName -Raw
        if ($ProfileText -cnotmatch '(?m)^[ \t]*\[coop_stalker_native_profiles\][ \t]*(?:;[^\r\n]*)?\r?$' -or
            $ProfileText -cnotmatch '(?m)^[ \t]*\[coop_stalker_bodies\][ \t]*(?:;[^\r\n]*)?\r?$') {
            $Report.runtime.fixtureStatus = 'invalid'
            throw 'The checkpoint profile LTX must contain coop_stalker_bodies and coop_stalker_native_profiles.'
        }
        $MapFiles += $SystemSettings.FullName
        if ([Console]::IsInputRedirected) {
            throw 'Run CoopRenderedStalkers from a PowerShell terminal with keyboard input.'
        }
    }

    $Runtime = (New-Item -ItemType Directory -Path (Join-Path $Workspace 'runtime')).FullName
    Copy-W0RuntimeAssets $Install $Runtime $Config
    if ($RenderedStalkers) {
        $StagedProfile = 'gamedata/configs/coop_stalker_checkpoint.ltx'
        $Target = Join-Path $Runtime $StagedProfile
        if (Test-Path -LiteralPath $Target) { throw 'The game-data copy already contains coop_stalker_checkpoint.ltx.' }
        Copy-Item -LiteralPath $ProfileAsset.FullName -Destination $Target
        Add-Content -LiteralPath (Join-Path $Runtime 'gamedata/configs/system.ltx') -Value @('', '#include "coop_stalker_checkpoint.ltx"') -Encoding ascii
    }

    $Report.runtime.inputFiles = @($MapFiles | Select-Object -Unique | ForEach-Object {
        $RelativePath = [IO.Path]::GetRelativePath($Install, $_)
        $Hash = (Get-FileHash -LiteralPath (Join-Path $Runtime $RelativePath) -Algorithm SHA256).Hash
        [ordered] @{ path = $RelativePath; sha256 = $Hash }
    })
    if ($RenderedStalkers) {
        $Report.runtime.inputFiles += [ordered] @{ path = $StagedProfile; sha256 = (Get-FileHash -LiteralPath $Target -Algorithm SHA256).Hash }
        Copy-Item -LiteralPath $Target -Destination $Bundle
    }
    if ($StalkerFixture) {
        $Report.runtime.fixtureStatus = 'staged'
        $Report.runtime.fixtureManifest = 'w1-fixture.json'
        Copy-Item -LiteralPath (Join-Path $Runtime "gamedata/levels/$Map/w1-fixture.json") -Destination $Bundle
    }
    return $Runtime
}

function Get-W0Log {
    param([string] $Path)

    try {
        $File = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        try {
            $Reader = [IO.StreamReader]::new($File)
            try { return $Reader.ReadToEnd() }
            finally { $Reader.Dispose() }
        }
        finally { $File.Dispose() }
    }
    catch [IO.IOException] { return '' }
}

function Get-W0EngineLog {
    param([string] $Runtime, [string] $Root)

    $Files = @(Get-ChildItem -LiteralPath (Join-Path $Runtime "$Root/logs") -File -Filter '*.log' -ErrorAction SilentlyContinue)
    if ($Files.Count -eq 1) { return $Files[0].FullName }
}

function Start-W0Process {
    param([string] $Name, [string] $Program, [string[]] $Arguments, [string] $Runtime, [string[]] $UserSettings, [switch] $Standalone)

    $Root = "w0-$Name"
    $Stdout = "logs/$Name.stdout.log"
    $Stderr = "logs/$Name.stderr.log"
    $Command = if ($Standalone) { $Arguments } else { @('-overlaypath', $Root, '-nosound') + $Arguments }
    $null = New-Item -ItemType Directory -Path (Join-Path $Runtime $Root)
    if ($UserSettings) {
        Set-Content -LiteralPath (Join-Path $Runtime "$Root/user.ltx") -Value $UserSettings -Encoding ascii
    }
    $InputFile = Join-Path $Runtime "$Root/stdin.txt"
    $null = New-Item -ItemType File -Path $InputFile
    $Launch = @{
        FilePath = $Program
        WorkingDirectory = $Runtime
        ArgumentList = $Command
        NoNewWindow = $true
        PassThru = $true
        RedirectStandardInput = $InputFile
        RedirectStandardOutput = Join-Path $Bundle $Stdout
        RedirectStandardError = Join-Path $Bundle $Stderr
    }
    $Process = Start-Process @Launch
    $Entry = [ordered] @{ name = $Name; pid = $Process.Id; arguments = $Command; stdout = $Stdout; stderr = $Stderr; engineLog = $null; exitCode = $null; stoppedByRunner = $false }
    $Report.runtime.processes += $Entry
    return [pscustomobject] @{ process = $Process; entry = $Entry; root = $Root }
}

function Wait-W0Evidence {
    param([string] $Name, [int] $Seconds, [scriptblock] $Condition, [object[]] $Children)

    $Report.runtime.stage = $Name
    $Elapsed = [Diagnostics.Stopwatch]::StartNew()
    while ($Elapsed.Elapsed.TotalSeconds -lt $Seconds) {
        foreach ($OwnedChild in $Children) {
            if ($OwnedChild.process.HasExited) { throw "$($OwnedChild.entry.name) exited with code $($OwnedChild.process.ExitCode) before $Name." }
        }
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 200
    }
    $Report.runtime.timedOut = $true
    throw "Timed out waiting for $Name after $Seconds seconds."
}

function Invoke-W0Observation {
    param(
        $Config,
        [int] $Port,
        [object[]] $Children,
        [scriptblock] $ReadKey = { if ([Console]::KeyAvailable) { [Console]::ReadKey($true).Key } }
    )

    $Checklist = @($Config.checklist | ForEach-Object {
        [ordered] @{
            id = $_.id
            instruction = $_.instruction.Replace('{port}', [string] $Port)
            status = 'unobserved'
            recordedUtc = $null
        }
    })
    if (!$Checklist.Count) { throw 'W0 Observe requires a gameplay checklist.' }

    $Observation = [ordered] @{
        durationSeconds = $Config.durationSeconds
        startedUtc = [DateTimeOffset]::UtcNow.ToString('o')
        finishedUtc = $null
        finishReason = 'interrupted'
        checklist = $Checklist
    }
    $Report.runtime.observation = $Observation
    Write-Host "W0 gameplay observation has $($Config.durationSeconds) seconds. Return to this terminal after each step."
    Write-Host 'Press Y for observed, N for failed, S to skip, or Q to finish early.'
    Write-Host $Checklist[0].instruction

    try {
        Wait-W0Evidence 'gameplay observation' $Config.durationSeconds {
            $Key = & $ReadKey
            if ($Key -eq 'Q') {
                $Observation.finishReason = 'operator_stopped'
                return $true
            }
            $Decision = switch ($Key) {
                'Y' { 'observed' }
                'N' { 'failed' }
                'S' { 'skipped' }
            }
            if (!$Decision) { return $false }

            $Unobserved = @($Checklist | Where-Object { $_.status -eq 'unobserved' })
            $Unobserved[0].status = $Decision
            $Unobserved[0].recordedUtc = [DateTimeOffset]::UtcNow.ToString('o')
            if ($Unobserved.Count -eq 1) {
                $Observation.finishReason = 'completed'
                return $true
            }
            Write-Host $Unobserved[1].instruction
            return $false
        } $Children
    }
    catch {
        if (!$Report.runtime.timedOut) { throw }
        $Observation.finishReason = 'deadline'
        Write-Host 'W0 gameplay observation reached its deadline. The report includes the decisions recorded so far.'
    }
    finally {
        $Observation.finishedUtc = [DateTimeOffset]::UtcNow.ToString('o')
    }

    if ($Checklist.status -contains 'failed') { return 'runtime_observation_failed' }
    if (@($Checklist | Where-Object { $_.status -ne 'observed' }).Count) { return 'runtime_observation_incomplete' }
    return 'runtime_observation_passed'
}

function Set-W1FixtureFault {
    param([string] $Runtime, [string] $Map, [string] $Fault)

    $MapDirectory = Join-Path $Runtime "gamedata/levels/$Map"
    $Package = Join-Path $MapDirectory 'level.navlinks'
    switch ($Fault) {
        'MissingGrid' { Remove-Item -LiteralPath (Join-Path $MapDirectory 'level.ai') }
        'MissingPackage' { Remove-Item -LiteralPath $Package }
        'CorruptPackage' {
            $Bytes = [IO.File]::ReadAllBytes($Package)
            $Bytes[$Bytes.Length - 1] = $Bytes[$Bytes.Length - 1] -bxor 1
            [IO.File]::WriteAllBytes($Package, $Bytes)
        }
        default { throw "Unknown navigation fault $Fault." }
    }
}

function Complete-W0Processes {
    param([object[]] $Children, [string] $Runtime, [switch] $CaptureClientScreenshots)

    foreach ($Child in $Children) {
        try {
            if (!$Child.process.HasExited) {
                try { $Child.process.Kill($true); $Child.entry.stoppedByRunner = $true }
                catch [InvalidOperationException] { if (!$Child.process.HasExited) { throw } }
            }
            if (!$Child.process.WaitForExit(5000)) { throw "Timed out stopping $($Child.entry.name)." }
            $Child.entry.exitCode = $Child.process.ExitCode
            if ($CaptureClientScreenshots -and $Child.entry.name -ne 'server') {
                $Child.entry.screenshots = @(Copy-W1Screenshots $Runtime $Child.root $Child.entry.name $Bundle)
            }
            $EngineLog = Get-W0EngineLog $Runtime $Child.root
            if ($EngineLog) {
                $Child.entry.engineLog = "logs/$($Child.entry.name).engine.log"
                Copy-Item -LiteralPath $EngineLog -Destination (Join-Path $Bundle $Child.entry.engineLog)
            }
        }
        catch { $Child.entry.cleanupError = $_.Exception.Message }
        finally { $Child.process.Dispose() }
    }
    if (@($Children | Where-Object { $_.entry.Contains('cleanupError') }).Count) { throw 'Process cleanup or engine log collection failed. See the process records.' }
}

function Invoke-W0StandaloneClientProbe {
    param([string] $Executable, [string] $Runtime, [string] $Map, [int] $Timeout, [string] $Case)
    $Report.workItems = @('COOP-003')
    if ($Case -ceq 'ActorPresentation') {
        $Report.runtime.stage = 'standalone actor presentation'
        $Probe = '-coop_actor_presentation_probe'
        $OutcomeField = 'actorPresentation'
        $ReadOutcome = ${function:Get-W0ActorPresentationOutcome}
        $Success = 'coop_actor_presentation_passed'
    }
    else {
        $Report.runtime.stage = 'standalone rendered map lifecycle'
        $Probe = '-coop_rendered_map_probe'
        $OutcomeField = 'renderedMapLifecycle'
        $ReadOutcome = ${function:Get-W0RenderedMapOutcome}
        $Success = 'coop_rendered_map_lifecycle_passed'
    }
    $Child = Start-W0Process 'rendered-map' $Executable @('-r2', $Probe, '-start', "client($Map)") $Runtime @('rs_fullscreen 0')
    try {
        $Report.runtime.timedOut = !$Child.process.WaitForExit($Timeout * 1000)
    }
    finally { Complete-W0Processes @($Child) $Runtime }

    $Log = if ($Child.entry.engineLog) { Get-W0Log (Join-Path $Bundle $Child.entry.engineLog) } else { '' }
    $Result = & $ReadOutcome $Log $Map
    $Report.runtime[$OutcomeField] = $Result
    if ($Report.runtime.timedOut -or $Child.entry.exitCode -ne 0 -or $Result -cne 'ready') {
        throw "$Case did not pass. See runtime.$OutcomeField and the engine log."
    }
    $Report.runtime.startupPassed = $true
    return $Success
}

function Invoke-W0Runtime {
    param([string] $Runtime, [string] $Map, $Config, [string] $Case, [string] $BinaryDirectory, [string] $NavigationFault = 'None')

    $ServerExecutable = Join-Path $BinaryDirectory 'xrServerCLI.exe'
    $ClientExecutable = Join-Path $BinaryDirectory 'xrEngine.exe'
    if ($Case -in @('RenderedMapLifecycle', 'ActorPresentation')) {
        return Invoke-W0StandaloneClientProbe $ClientExecutable $Runtime $Map $Config.clientTimeoutSeconds $Case
    }
    $Children = @()
    $DamageProbe = Get-W0CoopDamageProbe $Case
    $UsesStalkerNavigation = $DamageProbe -or $Case -in @('StalkerNavigation', 'StalkerGameplay', 'MapWorkerCombat', 'MapWorkerStalkerCombat', 'MapWorkerActors', 'MapWorkerSnapshot')
    $TraceArguments = @(if ($DamageProbe) { $DamageProbe.argument }
        elseif ($Case -eq 'StalkerGameplay') { '-w1_stalker_trace' }
        elseif ($Case -eq 'MapObjects') { '-coop_live_objects_probe' }
        elseif ($Case -eq 'MapWorker') { '-coop_map_worker_probe' }
        elseif ($Case -eq 'MapWorkerEvents') { '-coop_map_worker_event_probe' }
        elseif ($Case -eq 'MapWorkerCombat') { '-coop_map_worker_combat_probe' }
        elseif ($Case -eq 'MapWorkerStalkerCombat') { '-coop_map_worker_stalker_probe'; '-w1_stalker_trace' }
        elseif ($Case -eq 'MapWorkerActors') { '-coop_map_worker_actor_probe' }
        elseif ($Case -eq 'MapWorkerSnapshot') { '-coop_map_worker_snapshot_probe' })
    $PreListenerCheck = $UsesStalkerNavigation -and $Config.stalkerNavigation.PSObject.Properties['preListener'] -and
        $Config.stalkerNavigation.preListener
    if ($NavigationFault -ne 'None') {
        if (!$PreListenerCheck) { throw 'This candidate does not support the dedicated navigation rejection check.' }
        $Report.runtime.navigationFault = $NavigationFault
        Set-W1FixtureFault $Runtime $Map $NavigationFault
    }
    $Reservation = [Net.Sockets.Socket]::new([Net.Sockets.AddressFamily]::InterNetworkV6, [Net.Sockets.SocketType]::Dgram, [Net.Sockets.ProtocolType]::Udp)
    try {
        $Reservation.DualMode = $true
        $Reservation.ExclusiveAddressUse = $true
        $Reservation.Bind([Net.IPEndPoint]::new([Net.IPAddress]::IPv6Any, 0))
        $Port = $Reservation.LocalEndPoint.Port
        $Report.runtime.port = $Port
        if ($Case -ne 'ListenerFailure') { $Reservation.Dispose() }

        $ServerOptions = "$Map/deathmatch/maxplayers=32/portsv=$Port/public=0"
        if ($UsesStalkerNavigation) {
            $ServerOptions += '/' + $Config.stalkerNavigation.serverOption
        }
        if ($Case -in @('MapAuthority', 'MapObjects')) { $ServerOptions += '/' + $Config.mapAuthority.serverOption }
        if ($DamageProbe -or $Case -in @('MapWorker', 'MapWorkerEvents', 'MapWorkerCombat', 'MapWorkerStalkerCombat', 'MapWorkerActors', 'MapWorkerSnapshot')) { $ServerOptions += '/coop_map_worker=1' }
        $ServerArguments = $TraceArguments + @('-start', "server($ServerOptions)")
        if (!$DamageProbe -and $Case -notin @('MapWorkerStalkerCombat', 'MapWorkerActors', 'MapWorkerSnapshot')) { $ServerArguments += "client(localhost/port=$Port/name=W0Server)" }
        $Server = Start-W0Process 'server' $ServerExecutable $ServerArguments $Runtime
        $Children += $Server
        $ServerOutput = Join-Path $Bundle $Server.entry.stdout

        if ($Case -eq 'MapWorkerSnapshot') {
            Wait-W0Evidence 'survivor inventory and vitals restored on a fresh native actor' $Config.serverTimeoutSeconds {
                $Output = Get-W0Log $ServerOutput
                $Report.runtime.navigationStatus = Get-W1NavigationOutcome $Output $Map
                $Outcome = Get-W0SurvivorSnapshotOutcome $Output $Map
                $Report.runtime.survivorSnapshot = $Outcome
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Native survivor snapshot evidence was $Outcome." }
                return $Outcome -ceq 'ready' -and $Report.runtime.navigationStatus -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_worker_snapshot_passed'
        }

        if ($Case -eq 'MapWorkerActors') {
            Wait-W0Evidence 'two server-owned actors through spawn, damage and removal' $Config.serverTimeoutSeconds {
                $Output = Get-W0Log $ServerOutput
                $Report.runtime.navigationStatus = Get-W1NavigationOutcome $Output $Map
                $Outcome = Get-W0WorkerActorOutcome $Output $Map
                $Report.runtime.workerActors = $Outcome
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Native worker actor evidence was $Outcome." }
                return $Outcome -ceq 'ready' -and $Report.runtime.navigationStatus -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_worker_actors_passed'
        }

        if ($DamageProbe) {
            Wait-W0Evidence "native $($DamageProbe.name) on committed worker ticks" $Config.serverTimeoutSeconds {
                $Output = Get-W0Log $ServerOutput
                $Report.runtime.navigationStatus = Get-W1NavigationOutcome $Output $Map
                $Outcome = & $DamageProbe.readOutcome $Output $Map
                $Report.runtime[$DamageProbe.field] = $Outcome
                if ($DamageProbe.ContainsKey('readProgress') -and $Outcome -cin @('ready', 'pending', 'missing')) {
                    $Report.runtime.workerEncounterReached = & $DamageProbe.readProgress $Output $Map
                }
                if ($Report.runtime.navigationStatus -ceq 'failed') { throw "Native $($DamageProbe.name) navigation failed." }
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Native $($DamageProbe.name) evidence was $Outcome." }
                return $Outcome -ceq 'ready' -and $Report.runtime.navigationStatus -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return $DamageProbe.success
        }

        if ($Case -eq 'MapWorkerStalkerCombat') {
            Wait-W0Evidence 'autonomous stalker gunfire and a scored native worker death' $Config.serverTimeoutSeconds {
                $Output = Get-W0Log $ServerOutput
                $Report.runtime.navigationStatus = Get-W1NavigationOutcome $Output $Map
                $Outcome = Get-W0WorkerStalkerOutcome $Output $Map
                $Report.runtime.workerStalker = $Outcome
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Autonomous native worker combat evidence was $Outcome." }
                return $Outcome -ceq 'ready' -and $Report.runtime.navigationStatus -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_worker_stalker_combat_passed'
        }

        if ($Case -eq 'MapWorkerCombat') {
            Wait-W0Evidence 'combat and scoring on native worker ticks' $Config.serverTimeoutSeconds {
                $Output = Get-W0Log $ServerOutput
                $Report.runtime.navigationStatus = Get-W1NavigationOutcome $Output $Map
                $Outcome = Get-W0WorkerCombatOutcome $Output $Map
                $Report.runtime.workerCombat = $Outcome
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Native worker combat evidence was $Outcome." }
                return $Outcome -ceq 'ready' -and $Report.runtime.navigationStatus -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_worker_combat_passed'
        }

        if ($Case -eq 'MapWorkerEvents') {
            Wait-W0Evidence 'local events on successive native worker ticks' $Config.serverTimeoutSeconds {
                $Outcome = Get-W0WorkerLocalEventsOutcome (Get-W0Log $ServerOutput) $Map
                $Report.runtime.workerLocalEvents = $Outcome
                if ($Outcome -cin @('missing', 'network_started', 'invalid', 'failed')) { throw "Local worker event evidence was $Outcome." }
                return $Outcome -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_worker_local_events_passed'
        }

        if ($Case -eq 'MapWorker') {
            Wait-W0Evidence 'unconnected native map worker ticks' $Config.serverTimeoutSeconds {
                $Outcome = Get-W0NativeWorkerOutcome (Get-W0Log $ServerOutput) $Map
                $Report.runtime.nativeWorker = $Outcome
                if ($Outcome -cin @('network_started', 'invalid', 'failed')) { throw "Native map worker evidence was $Outcome." }
                return $Outcome -ceq 'ready'
            } $Children
            $Report.runtime.startupPassed = $true
            return 'coop_native_worker_passed'
        }

        if ($Case -eq 'ListenerFailure') {
            Wait-W0Evidence 'propagated listener failure on redirected stdout' $Config.serverTimeoutSeconds {
                $Outcome = Get-W0ListenerOutcome (Get-W0Log $ServerOutput) $Port
                if ($Outcome -eq 'continued') { throw 'The internal client attempted to connect after the listener failed.' }
                if ($Outcome -eq 'ready') { throw 'The server reached DM readiness while the fixture held its port.' }
                $Outcome -eq 'failed'
            } $Children
            return 'listener_failure_observed'
        }

        if ($NavigationFault -ne 'None') {
            Wait-W0Evidence 'navigation rejection before the listener' $Config.serverTimeoutSeconds {
                $Outcome = Get-W1RejectionOutcome (Get-W0Log $ServerOutput) $Map $NavigationFault
                if ($Outcome -ceq 'continued') { throw 'The server started its listener or attempted a connection with invalid navigation.' }
                $Outcome -ceq 'rejected'
            } $Children
            $Report.runtime.navigationStatus = 'failed'
            return 'w1_navigation_rejected'
        }

        Wait-W0Evidence 'dedicated DM server readiness' $Config.serverTimeoutSeconds {
            $Output = Get-W0Log $ServerOutput
            $ServerReady = @(Get-W0ReadyPeers $Output | Where-Object { $_.role -ceq 'server' -and $_.pid -eq $Server.process.Id }).Count -eq 1
            if ($UsesStalkerNavigation) {
                $Navigation = Get-W1NavigationOutcome $Output $Map $ServerReady $PreListenerCheck
                $Report.runtime.navigationStatus = $Navigation
                if ($Navigation -ceq 'failed') { throw 'The dedicated server rejected the W1 navigation fixture. See server.stdout.log.' }
                if ($Navigation -cin @('not_loaded', 'late', 'not_listening')) {
                    throw 'The dedicated server did not prove navigation was ready before the listener. See server.stdout.log.'
                }
            }
            if ($Case -in @('MapAuthority', 'MapObjects')) {
                $Outcome = Get-W0MapAuthorityOutcome $Output $Map $Port $Config.mapAuthority.ticks
                $Report.runtime.mapAuthority = $Outcome
                if ($Outcome -ceq 'invalid' -or ($ServerReady -and $Outcome -cne 'ready')) {
                    throw 'Dedicated startup did not prove standalone map ticks before client admission.'
                }
                $Physics = Get-W0MapPhysicsOutcome $Output $Map $Port
                $Report.runtime.mapPhysics = $Physics
                if ($ServerReady -and $Physics -cne 'ready') {
                    throw 'Dedicated startup did not prove pre-admission physics and internal client reuse.'
                }
            }
            if ($Case -eq 'MapObjects') {
                $Objects = Get-W0MapObjectsOutcome $Output $Map
                $Report.runtime.mapObjects = $Objects
                if ($ServerReady -and $Objects -cne 'ready') {
                    throw 'Dedicated startup did not prove the live object lifecycle before client admission.'
                }
            }
            if ($Output -cmatch '(?m)^Failed to start server\.\r?$') { throw 'The server reported startup failure. See server.stdout.log.' }
            return $ServerReady
        } $Children

        foreach ($Index in 1..2) {
            $Arguments = $TraceArguments + @('-r2', '-start', "client(127.0.0.1/port=$Port/name=W0Client$Index)")
            $Children += Start-W0Process "client-$Index" $ClientExecutable $Arguments $Runtime @('rs_fullscreen 0')
        }
        $Clients = $Children[1..2]
        Wait-W0Evidence 'two distinct remote DM peers' $Config.clientTimeoutSeconds {
            $Ready = @(Get-W0ReadyPeers (Get-W0Log $ServerOutput) | Where-Object { $_.role -ceq 'remote' -and $_.pid -in $Clients.process.Id })
            $Report.runtime.readyPeers = $Ready
            Test-W0RemotePair $Ready $Clients.process.Id
        } $Children

        foreach ($Child in $Children) {
            Wait-W0Evidence "isolated aliases for $($Child.entry.name)" $Config.logTimeoutSeconds {
                $EngineLog = Get-W0EngineLog $Runtime $Child.root
                $EngineLog -and (Test-W0WritableAliases (Get-W0Log $EngineLog) $Child.root)
            } $Children
        }
        $Report.runtime.startupPassed = $true
        if ($Case -eq 'MapAuthority') { return 'coop_map_authority_passed' }
        if ($Case -eq 'MapObjects') { return 'coop_map_objects_passed' }
        if ($Case -eq 'StalkerNavigation') { return 'w1_navigation_passed' }
        if ($Case -eq 'StalkerGameplay') { return Invoke-W1StalkerGameplay $Runtime $Config.stalkerGameplay $Port $Children }
        if ($Case -eq 'Observe') {
            $Report.runtime.observationNotes = 'observation-notes.txt'
            $NotesPath = Join-Path $Bundle $Report.runtime.observationNotes
            Set-Content -LiteralPath $NotesPath -Encoding utf8 -Value @(
                'Optional notes for the W0 gameplay observation',
                'Record which action failed or was skipped, what each client saw, and any visible startup or service messages.'
            )
            Write-Host "W0 notes $NotesPath"
            return Invoke-W0Observation $Config.observation $Port $Children
        }
        return 'runtime_smoke_passed'
    }
    finally {
        $Reservation.Dispose()
        Complete-W0Processes $Children $Runtime -CaptureClientScreenshots:($Case -eq 'StalkerGameplay')
    }
}

function Copy-W1Screenshots {
    param([string] $Runtime, [string] $Root, [string] $Client, [string] $Bundle)

    $SourcePath = Join-Path $Runtime "$Root/screenshots"
    if (!(Test-Path -LiteralPath $SourcePath -PathType Container)) { return }
    $Files = @(Get-ChildItem -LiteralPath $SourcePath -File)
    if (!$Files.Count) { return }
    $RelativePath = "screenshots/$Client"
    $Destination = (New-Item -ItemType Directory -Path (Join-Path $Bundle $RelativePath) -Force).FullName
    foreach ($File in $Files) {
        Copy-Item -LiteralPath $File.FullName -Destination $Destination
        "$RelativePath/$($File.Name)"
    }
}

function Read-W1GameplayEvidence {
    param([string] $Runtime, [object[]] $Children, [switch] $RequireRespawn, [int] $StartupBody = -1)

    $Server = Get-W0Log (Join-Path $Bundle $Children[0].entry.stdout)
    $ClientLogs = @(foreach ($Client in $Children[1..2]) {
        $Path = Get-W0EngineLog $Runtime $Client.root
        if ($Path) { Get-W0Log $Path } else { '' }
    })
    return Get-W1GameplayEvidence $Server $ClientLogs[0] $ClientLogs[1] -RequireRespawn:$RequireRespawn -StartupBody $StartupBody
}

function Invoke-W1StalkerGameplay {
    param([string] $Runtime, $Config, [int] $Port, [object[]] $Children)

    $Gameplay = [ordered] @{ startup = $null; respawn = $null }
    $Report.runtime.stalkerGameplay = $Gameplay
    Wait-W0Evidence 'live stalker authority and both replicas' $Config.startupTimeoutSeconds {
        $Gameplay.startup = Read-W1GameplayEvidence $Runtime $Children
        if ($Gameplay.startup.status -ceq 'failed') { throw $Gameplay.startup.reason }
        return $Gameplay.startup.status -ceq 'ready'
    } $Children

    $Report.runtime.observationNotes = 'observation-notes.txt'
    $NotesPath = Join-Path $Bundle $Report.runtime.observationNotes
    Set-Content -LiteralPath $NotesPath -Encoding utf8 -Value @(
        'Record the stalker profile, selected loadout, and default or modified DM rules.',
        'Describe failed/skipped steps, missing animations, frag and respawn behavior, and what each client saw.'
    )
    $StartupBody = $Gameplay.startup.peers[0].lives[0].body
    Write-Host "W1 stalker object ID $StartupBody. Capture either client's view with F12."
    Write-Host "W1 notes $NotesPath"
    $Status = Invoke-W0Observation $Config.observation $Port $Children
    $Gameplay.respawn = Read-W1GameplayEvidence $Runtime $Children -RequireRespawn -StartupBody $StartupBody
    if ($Status -cne 'runtime_observation_passed') { return $Status }

    Wait-W0Evidence 'stalker death and respawn on server and clients' $Config.respawnTimeoutSeconds {
        $Gameplay.respawn = Read-W1GameplayEvidence $Runtime $Children -RequireRespawn -StartupBody $StartupBody
        if ($Gameplay.respawn.status -ceq 'failed') { throw $Gameplay.respawn.reason }
        return $Gameplay.respawn.status -ceq 'ready'
    } $Children
    return 'w1_stalker_gameplay_passed'
}

