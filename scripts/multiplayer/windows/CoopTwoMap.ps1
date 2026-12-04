function New-CoopTwoMapArguments {
    param($Import)

    '--maps'
    foreach ($Map in 'l01_escape', 'k00_marsh') {
        $Target = @($Import.evidence.maps | Where-Object map -CEQ $Map)
        $Source = @($Import.evidence.maps | Where-Object map -CNE $Map)
        if ($Target.Count -ne 1 -or $Target[0].status -cne 'compatible' -or $Source.Count -ne 1 -or $Source[0].status -cne 'compatible') {
            throw 'The worker probe needs a compatible preflight for both Cordon and the Great Swamps.'
        }
        $Arrival = $Source[0].arrivals | Where-Object destination -CEQ $Map | Select-Object -First 1
        if (!$Arrival -or $Arrival.levelNode -ge $Target[0].aiNodes) { throw "Missing preflight arrival node for $Map." }
        Join-Path $Import.payloadDirectory "levels/$Map"
        [string] $Arrival.levelNode
    }
}

function Get-CoopTwoMapEvidence {
    param([string] $Log, [string] $WorkerLog, $Import)

    $Evidence = [ordered] @{ status = 'failed'; error = $null; split = $null; faults = @(); workers = @() }
    try {
        $Split = [regex]::Matches($Log, '(?m)^COOP-003 split source_pid=([1-9]\d*) target_pid=([1-9]\d*)\r?$')
        $Reunion = [regex]::Matches($Log, '(?m)^COOP-003 reunion passed\r?$')
        $Verdict = [regex]::Matches($Log, '(?m)^COOP-003 two-map IPC checks passed\r?$')
        if ($Split.Count -ne 1 -or $Reunion.Count -ne 1 -or $Verdict.Count -ne 1 -or
            $Split[0].Index -ge $Reunion[0].Index -or $Split[0].Groups[1].Value -ceq $Split[0].Groups[2].Value) {
            throw 'Missing or invalid split, reunion or verdict record.'
        }
        $Evidence.split = [ordered] @{ sourcePid = [uint64] $Split[0].Groups[1].Value; targetPid = [uint64] $Split[0].Groups[2].Value }
        $PreviousIndex = $Reunion[0].Index
        foreach ($Fault in @(@{ name = 'before-commit'; map = 0 }, @{ name = 'after-commit'; map = 1 })) {
            $Matches = [regex]::Matches($Log, "(?m)^COOP-003 fault $($Fault.name) stopped_pid=([1-9]\d*) exit=(-?\d+) recovery_pid=([1-9]\d*) recovery_map=$($Fault.map)\r?$")
            if ($Matches.Count -ne 1 -or $Matches[0].Index -le $PreviousIndex -or $Matches[0].Index -ge $Verdict[0].Index) {
                throw "Missing or out-of-order $($Fault.name) recovery for map $($Fault.map)."
            }
            $PreviousIndex = $Matches[0].Index
            $Stopped = [uint64] $Matches[0].Groups[1].Value
            $Exit = [int] $Matches[0].Groups[2].Value
            $Replacement = [uint64] $Matches[0].Groups[3].Value
            if ($Exit -eq 0 -or $Stopped -eq $Replacement) { throw "The $($Fault.name) fault did not stop a distinct worker process." }
            $Evidence.faults += [ordered] @{ point = $Fault.name; stoppedPid = $Stopped; exitCode = $Exit; recoveryPid = $Replacement; map = $Fault.map }
        }

        $Names = @('l01_escape', 'k00_marsh')
        $Seen = @{}
        foreach ($Record in [regex]::Matches($WorkerLog, '(?m)^COOP-003 worker map=(\d+) incarnation=([1-9]\d*) grid_nodes=([1-9]\d*) collision_faces=([1-9]\d*)\r?$')) {
            $MapId = [int] $Record.Groups[1].Value
            $Incarnation = [uint64] $Record.Groups[2].Value
            if ($MapId -ge $Names.Count) { throw "Worker opened an unexpected map ID $MapId." }
            $Map = $Names[$MapId]
            $Nodes = [uint32] $Record.Groups[3].Value
            $Faces = [uint32] $Record.Groups[4].Value
            $Expected = @($Import.evidence.maps | Where-Object map -CEQ $Map)
            if ($Expected.Count -ne 1 -or $Nodes -ne $Expected[0].aiNodes) { throw "Worker grid disagrees with preflight for $Map." }
            $Key = "$MapId/$Incarnation"
            if ($Seen.ContainsKey($Key) -and $Seen[$Key].collisionFaces -ne $Faces) { throw "Worker collision counts disagree for $Map." }
            $Seen[$Key] = [ordered] @{ map = $Map; incarnation = $Incarnation; gridNodes = $Nodes; collisionFaces = $Faces }
        }
        foreach ($Key in '0/1', '1/1', '1/2') {
            if (!$Seen.ContainsKey($Key)) { throw "Missing loaded worker evidence for map/incarnation $Key." }
            $Evidence.workers += $Seen[$Key]
        }
        $Evidence.status = 'passed'
    }
    catch { $Evidence.error = $_.Exception.Message }
    return $Evidence
}

function Invoke-CoopTwoMapProbe {
    param([string] $Program, [string] $Workspace, [int] $Timeout)

    $Report.import.stage = 'two-map worker IPC'
    $Arguments = @(New-CoopTwoMapArguments $Report.import)
    $ProcessError = $null
    try { $null = Invoke-CheckpointStep 'coop-two-map' $Program $Arguments $Workspace $Timeout }
    catch { $ProcessError = $_.Exception.Message }
    $Logs = @(foreach ($Name in 'stdout', 'stderr') {
        $Path = Join-Path $Bundle "logs/coop-two-map.$Name.log"
        if (Test-Path -LiteralPath $Path -PathType Leaf) { [IO.File]::ReadAllText($Path) } else { '' }
    })
    $Evidence = Get-CoopTwoMapEvidence $Logs[0] $Logs[1] $Report.import
    $Report.import.twoMap = $Evidence
    if ($ProcessError) {
        $Evidence.status = 'failed'
        $Evidence.processError = $ProcessError
    }
    if ($Evidence.status -cne 'passed') { throw 'The two-map worker IPC check failed. See import.twoMap and both coop-two-map logs.' }
    $Report.import.stage = 'two-map worker IPC complete'
    return 'coop_two_map_ipc_passed'
}

