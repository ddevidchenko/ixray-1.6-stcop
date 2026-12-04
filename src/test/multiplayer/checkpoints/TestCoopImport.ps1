#Requires -Version 7.4
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../../../scripts/multiplayer/windows/CoopImport.ps1')

$Failures = [Collections.Generic.List[string]]::new()
$Root = Join-Path ([IO.Path]::GetTempPath()) ('coop-import-' + [guid]::NewGuid().ToString('N'))
$Names = @('l01_escape', 'k00_marsh')
$CordonId = [byte[]] (1..16)
$MarshId = [byte[]] (17..32)
$GraphId = [byte[]] (33..48)
$SpawnId = [byte[]] (49..64)
$Routes = @(
    @{ source = 'l01_escape'; destination = 'k00_marsh'; changer = 'esc_level_changer_to_marsh_1'; restrictor = 'esc_space_restrictor_to_marsh_1' }
    @{ source = 'k00_marsh'; destination = 'l01_escape'; changer = 'mar_level_changer_to_escape_1'; restrictor = 'mar_space_restrictor_to_escape_1' }
)

function Assert-Result([bool] $Condition, [string] $Description) {
    if (!$Condition) { $Failures.Add($Description) }
}

function New-Bytes([scriptblock] $Write) {
    $Stream = [IO.MemoryStream]::new()
    $Writer = [IO.BinaryWriter]::new($Stream)
    try {
        & $Write $Writer
        return ,$Stream.ToArray()
    }
    finally { $Writer.Dispose() }
}

function Write-Chunk([IO.BinaryWriter] $Writer, [uint32] $Id, [byte[]] $Bytes) {
    $Writer.Write($Id)
    $Writer.Write([uint32] $Bytes.Length)
    $Writer.Write($Bytes)
}

function Write-FixtureLevel([string] $Name, [byte[]] $Guid) {
    $Directory = [IO.Directory]::CreateDirectory((Join-Path $Root "levels/$Name")).FullName
    $Geometry = New-Bytes { param($Writer) Write-Chunk $Writer 1 ([byte[]] (14, 0, 0, 0)) }
    foreach ($File in 'level', 'level.geom', 'level.geomx') {
        [IO.File]::WriteAllBytes((Join-Path $Directory $File), $Geometry)
    }
    [IO.File]::WriteAllText((Join-Path $Directory 'level.ltx'), '[map_usage]')
    $Collision = New-Bytes {
        param($Writer)
        $Writer.Write([uint32] 4)
        $Writer.Write([uint32] 3)
        $Writer.Write([uint32] 1)
        $Writer.Write([byte[]]::new(76))
    }
    [IO.File]::WriteAllBytes((Join-Path $Directory 'level.cform'), $Collision)
    $Grid = New-Bytes {
        param($Writer)
        $Writer.Write([uint32] 10)
        $Writer.Write([uint32] 1)
        $Writer.Write([byte[]]::new(32))
        $Writer.Write($Guid)
        # Four 23-bit no-link values followed by light, cover, plane and packed position.
        $Writer.Write([byte[]] ((@(255) * 11) + 15 + (@(0) * 11)))
    }
    [IO.File]::WriteAllBytes((Join-Path $Directory 'level.ai'), $Grid)
}

function Write-Z([IO.BinaryWriter] $Writer, [string] $Value) {
    $Writer.Write([Text.Encoding]::ASCII.GetBytes($Value + [char] 0))
}

function New-GraphRecords([object[]] $Records, [switch] $WideIds, [byte[]] $Edges = @()) {
    New-Bytes {
        param($Writer)
        Write-Chunk $Writer 0 ([BitConverter]::GetBytes([uint32] $Records.Count))
        $Entries = New-Bytes {
            param($EntriesWriter)
            for ($Index = 0; $Index -lt $Records.Count; ++$Index) {
                $Entry = New-Bytes {
                    param($EntryWriter)
                    $Id = if ($WideIds) { [BitConverter]::GetBytes([uint32] $Index) } else { [BitConverter]::GetBytes([uint16] $Index) }
                    Write-Chunk $EntryWriter 0 $Id
                    Write-Chunk $EntryWriter 1 $Records[$Index]
                }
                Write-Chunk $EntriesWriter $Index $Entry
            }
        }
        Write-Chunk $Writer 1 $Entries
        Write-Chunk $Writer 2 $Edges
    }
}

function New-PatrolPoint([string] $Name, [uint32] $Node, [uint16] $Game) {
    New-Bytes {
        param($Writer)
        Write-Z $Writer $Name
        $Writer.Write([byte[]]::new(16))
        $Writer.Write($Node)
        $Writer.Write($Game)
    }
}

function New-Patrol([string] $Name, [byte[]] $Point, [switch] $BadEdge) {
    New-Bytes {
        param($Writer)
        Write-Chunk $Writer 0 ([Text.Encoding]::ASCII.GetBytes($Name + [char] 0))
        [byte[]] $Edges = @()
        if ($BadEdge) {
            $Edges = New-Bytes {
                param($EdgeWriter)
                $EdgeWriter.Write([uint32] 0)
                $EdgeWriter.Write([uint32] 1)
                $EdgeWriter.Write([uint32] 1)
                $EdgeWriter.Write([single] 1)
            }
        }
        Write-Chunk $Writer 1 (New-GraphRecords @(,$Point) -WideIds -Edges $Edges)
    }
}

function New-SpawnObject([string] $Section, [string] $Name, [uint16] $SourceGame, [uint16] $DestGame,
    [uint32] $DestNode, [string] $DestLevel, [single] $DestX = 0) {
    $State = New-Bytes {
        param($Writer)
        $Writer.Write($SourceGame)
        $Writer.Write([byte[]]::new(16))
        Write-Z $Writer ''
        $Writer.Write([byte[]]::new(8))
        $Writer.Write([byte] 1)
        $Writer.Write([byte] 1)
        $Writer.Write([byte[]]::new(48))
        $Writer.Write([byte] 3)
        if ($Section -eq 'level_changer') {
            $Writer.Write($DestGame)
            $Writer.Write($DestNode)
            $Writer.Write($DestX)
            $Writer.Write([byte[]]::new(20))
            Write-Z $Writer $DestLevel
            Write-Z $Writer 'compiled_arrival_label'
            $Writer.Write([byte] 1)
            # Native Anomaly changers can append additional UI fields.
            $Writer.Write([byte] 1)
            Write-Z $Writer 'level_changer_invitation'
            $Writer.Write([uint16] 26)
        }
    }
    $Packet = New-Bytes {
        param($Writer)
        $Writer.Write([uint16] 1)
        Write-Z $Writer $Section
        Write-Z $Writer $Name
        $Writer.Write([byte[]]::new(34))
        $Writer.Write([uint16] 32)
        $Writer.Write([uint16] 128)
        $Writer.Write([byte[]]::new(4))
        $Writer.Write([uint16] 3)
        $Writer.Write([byte[]] (1, 2, 3))
        $Writer.Write([uint16] 0)
        $Writer.Write([uint16] ($State.Length + 2))
        $Writer.Write($State)
    }
    New-Bytes {
        param($Writer)
        $Spawn = New-Bytes { param($PacketWriter) $PacketWriter.Write([uint16] $Packet.Length); $PacketWriter.Write($Packet) }
        Write-Chunk $Writer 0 $Spawn
        Write-Chunk $Writer 1 ([byte[]] (2, 0, 0, 0))
    }
}

function Write-FixtureRoutes([string] $BadPath = '') {
    $null = [IO.Directory]::CreateDirectory((Join-Path $Root 'configs'))
    $Lines = foreach ($Route in $Routes) {
        "[$($Route.restrictor)]"
        $DropPath = if ($BadPath) { $BadPath } else { $Route.restrictor + '_drop' }
        "path = $DropPath ; Inline comments are allowed"
        "reject_path = $($Route.restrictor)_reject"
    }
    $Lines | Set-Content -LiteralPath (Join-Path $Root 'configs/sr_teleport_sections.ltx')
}

function Write-FixtureSpawn([byte[]] $SpawnGraphId, [byte[]] $MarshTableId, [switch] $Truncate, [uint32] $SpawnLevelCount = 2, [string] $Fault = '') {
    $Graph = New-Bytes {
        param($Writer)
        $Writer.Write([byte] 10)
        $Writer.Write([uint16] 2)
        $Writer.Write([uint32] 2)
        $Writer.Write([uint32] 0)
        $Writer.Write($GraphId)
        $Writer.Write([byte] 2)
        # Header order deliberately differs from the cross-table order by numeric level ID.
        foreach ($Level in @(@{ Name = 'k00_marsh'; Id = 9; Guid = $MarshId }, @{ Name = 'l01_escape'; Id = 2; Guid = $CordonId })) {
            $Writer.Write([Text.Encoding]::ASCII.GetBytes($Level.Name + [char] 0))
            $Writer.Write([byte[]]::new(12))
            $Writer.Write([byte] $Level.Id)
            $Writer.Write([byte] 0)
            $Writer.Write($Level.Guid)
        }
        $Game = 0
        foreach ($Id in 2, 9) {
            $Writer.Write([byte[]]::new(24))
            $Anchor = if ($Id -eq 2 -and $Fault -eq 'anchor') { 1 } else { 0 }
            $Writer.Write([uint32] ($Id -bor ($Anchor -shl 8)))
            $Writer.Write([uint32] 0) # location types
            $EdgeOffset = if ($Game -eq 0 -and $Fault -eq 'graph-edge-offset') { 85 } else { 84 + 6 * $Game }
            $Writer.Write([uint32] $EdgeOffset)
            $Writer.Write([uint32] 0) # death point offset
            $Writer.Write([byte] 1)
            $Writer.Write([byte] 0)
            ++$Game
        }
        $Writer.Write([uint16] $(if ($Fault -eq 'graph-edge-target') { 2 } else { 1 }))
        $Writer.Write([single] 1)
        $Writer.Write([uint16] 0)
        $Writer.Write([single] 1)
        $GraphIndex = 0
        foreach ($Guid in $CordonId, $MarshTableId) {
            $Writer.Write([uint32] 54)
            $Writer.Write([uint32] 10)
            $Writer.Write([uint32] 1)
            $Writer.Write([uint32] 2)
            $Writer.Write($Guid)
            $Writer.Write($GraphId)
            $Mapped = if ($GraphIndex -eq 0 -and $Fault -eq 'cross') { 1 } else { $GraphIndex }
            $Writer.Write([uint16] $Mapped)
            $Writer.Write([single] 0)
            ++$GraphIndex
        }
    }
    $Patrols = [Collections.Generic.List[byte[]]]::new()
    $Entities = [Collections.Generic.List[byte[]]]::new()
    for ($Index = 0; $Index -lt $Routes.Count; ++$Index) {
        $Route = $Routes[$Index]
        $FaultHere = $Index -eq 0
        $PatrolNode = if ($FaultHere -and $Fault -eq 'patrol-node') { 1 } elseif ($FaultHere -and $Fault -eq 'patrol-unmapped') { [uint32]::MaxValue } else { 0 }
        $PatrolOwner = if ($FaultHere -and $Fault -eq 'patrol-owner') { 1 } else { $Index }
        $Patrols.Add((New-Patrol ($Route.restrictor + '_drop') (New-PatrolPoint 'wp00' $PatrolNode $PatrolOwner) -BadEdge:($FaultHere -and $Fault -eq 'patrol-edge')))
        $Patrols.Add((New-Patrol ($Route.restrictor + '_reject') (New-PatrolPoint 'wp01' 0 $Index)))
        $DestGame = if ($FaultHere -and $Fault -eq 'arrival-owner') { 0 } else { 1 - $Index }
        $DestLevel = if ($FaultHere -and $Fault -eq 'arrival-level-name') { $Route.source } else { $Route.destination }
        $DestNode = if ($FaultHere -and $Fault -eq 'arrival-node') { 1 } else { 0 }
        $DestX = if ($FaultHere -and $Fault -eq 'arrival-position') { [single]::NaN } else { 0 }
        $Entities.Add((New-SpawnObject 'level_changer' $Route.changer $Index $DestGame $DestNode $DestLevel $DestX))
        $Entities.Add((New-SpawnObject 'space_restrictor' $Route.restrictor $Index 0 0 ''))
    }
    $Patrols.Add((New-Patrol 'cinematic_look' (New-PatrolPoint 'look' ([uint32]::MaxValue) ([uint16]::MaxValue))))
    $PatrolChunk = New-Bytes {
        param($Writer)
        Write-Chunk $Writer 0 ([BitConverter]::GetBytes([uint32] $Patrols.Count))
        $Entries = New-Bytes {
            param($EntryWriter)
            for ($Index = 0; $Index -lt $Patrols.Count; ++$Index) {
                Write-Chunk $EntryWriter $Index $Patrols[$Index]
            }
        }
        Write-Chunk $Writer 1 $Entries
    }
    $Header = New-Bytes {
        param($Writer)
        $Writer.Write([uint32] 10)
        $Writer.Write($SpawnId)
        $Writer.Write($SpawnGraphId)
        $Writer.Write([uint32] $Entities.Count)
        $Writer.Write($SpawnLevelCount)
    }
    $Spawn = New-Bytes {
        param($Writer)
        Write-Chunk $Writer 0 $Header
        Write-Chunk $Writer 1 (New-GraphRecords $Entities.ToArray())
        Write-Chunk $Writer 2 ([byte[]] (0, 0, 0, 0))
        Write-Chunk $Writer 3 $PatrolChunk
        Write-Chunk $Writer 4 $Graph
    }
    if ($Truncate) { $Spawn = $Spawn[0..($Spawn.Length - 2)] }
    [IO.File]::WriteAllBytes((Join-Path $Root 'spawns/all.spawn'), $Spawn)
}

function Assert-Import([scriptblock] $Check, [string] $Description) {
    try {
        $Report = Get-CoopAnomalyImportEvidence $Root $Names $Routes
        Assert-Result (& $Check $Report) $Description
    }
    catch { $Failures.Add("$Description Received: $($_.Exception.Message)") }
}

try {
    $null = [IO.Directory]::CreateDirectory((Join-Path $Root 'spawns'))
    $null = [IO.Directory]::CreateDirectory((Join-Path $Root 'db/maps'))
    $null = [IO.Directory]::CreateDirectory((Join-Path $Root 'db/mods'))
    foreach ($File in 'db/configs.db0', 'db/maps/levels.db0', 'db/mods/override.db0', 'db/README.txt') {
        [IO.File]::WriteAllBytes((Join-Path $Root $File), [byte[]] (1))
    }
    $Archives = @(Get-CoopAnomalyArchives $Root)
    Assert-Result ($Archives.Count -eq 2 -and $Archives[0].Name -ceq 'configs.db0' -and $Archives[1].Name -ceq 'levels.db0') 'Discover stock archives deterministically and skip the mod directory and non-archives.'
    [IO.File]::WriteAllBytes((Join-Path $Root 'gamemtl.xr'), [byte[]] (1, 2, 3))
    Write-FixtureLevel $Names[0] $CordonId
    Write-FixtureLevel $Names[1] $MarshId
    Write-FixtureRoutes
    Write-FixtureSpawn $GraphId $MarshId
    Assert-Import { param($R) $R.maps.Count -eq 2 -and $R.maps[0].levelId -eq 2 -and $R.maps[1].levelId -eq 9 -and $R.maps[1].status -ceq 'compatible' } 'Both maps should match their own graph records and cross tables.'
    Assert-Import { param($R) $R.files.Count -eq 3 -and $R.maps[0].files.Count -eq 6 -and $R.maps[0].files[0].sha256 -cmatch '^[0-9A-F]{64}$' } 'The manifest hashes the input files used by preflight.'
    Write-FixtureSpawn $GraphId $MarshId -SpawnLevelCount 3
    Assert-Import { param($R) @($R.maps | Where-Object status -CEQ 'compatible').Count -eq 2 } 'Spawn header metadata does not override the graph level table used by the engine.'

    Write-FixtureSpawn $GraphId $CordonId
    Assert-Import { param($R) $R.maps[0].status -ceq 'compatible' -and $R.maps[1].error -like '*cross-table*GUID*' } 'An otherwise valid map must match the cross-table GUID for its numeric level ID.'
    Write-FixtureSpawn $GraphId $MarshId

    $Broken = Join-Path $Root 'levels/l01_escape/level.ai'
    $Grid = [IO.File]::ReadAllBytes($Broken)
    [IO.File]::WriteAllBytes($Broken, $Grid[0..($Grid.Length - 2)])
    Assert-Import { param($R) $R.maps[0].error -like '*level.ai*size*' -and $R.maps[1].status -ceq 'compatible' } 'A truncated grid fails its own map only.'
    [IO.File]::WriteAllBytes($Broken, $Grid)
    $Grid[0] = 13
    [IO.File]::WriteAllBytes($Broken, $Grid)
    Assert-Import { param($R) $R.maps[0].error -like '*level.ai*version 13*' -and $R.maps[1].status -ceq 'compatible' } 'The stock 1.5.3 probe reports a substituted navigation layout rather than treating it as v10.'
    $Grid[0] = 10
    [IO.File]::WriteAllBytes($Broken, $Grid)

    Assert-Import { param($R) $R.maps[0].navigation.crossTableCells -eq 1 -and $R.maps[1].navigation.graphAnchors -eq 1 -and
        $R.maps[0].navigation.graphEdges -eq 1 -and $R.patrols.unassignedPoints -eq 1 -and $R.maps[0].patrols.checkedPoints -eq 2 -and
        $R.maps[0].arrivals[0].destination -ceq 'k00_marsh' -and $R.maps[1].arrivals[0].destination -ceq 'l01_escape' } 'Valid native graph, serialized patrols and compiled arrivals are accounted for in both directions.'

    foreach ($Slot in 0..3) {
        $InvalidGrid = $Grid.Clone()
        $FirstBit = 23 * $Slot
        for ($Bit = 1; $Bit -lt 23; ++$Bit) {
            $BitOffset = $FirstBit + $Bit
            $Byte = 56 + [int] [Math]::Floor($BitOffset / 8)
            $InvalidGrid[$Byte] = $InvalidGrid[$Byte] -band (255 -bxor (1 -shl ($BitOffset % 8)))
        }
        [IO.File]::WriteAllBytes($Broken, $InvalidGrid)
        Assert-Import { param($R) $R.maps[0].error -like "*level.ai*link $Slot*" -and $R.maps[1].status -eq 'compatible' } "Packed link slot $Slot must stay inside the grid, with the no-link sentinel accepted."
    }
    Write-FixtureLevel $Names[0] $CordonId

    foreach ($Case in @(
        @{ fault = 'anchor'; error = '*graph anchor*outside*' }
        @{ fault = 'graph-edge-offset'; error = '*game graph*edge range*' }
        @{ fault = 'graph-edge-target'; error = '*game graph*edge*unknown*' }
        @{ fault = 'patrol-node'; error = '*patrol*node*outside*' }
        @{ fault = 'patrol-owner'; error = '*patrol*source map*' }
        @{ fault = 'patrol-unmapped'; error = '*patrol*unmapped*' }
        @{ fault = 'arrival-owner'; error = '*arrival*destination map*' }
        @{ fault = 'arrival-level-name'; error = '*arrival*destination map*' }
        @{ fault = 'arrival-node'; error = '*arrival*node*outside*' }
        @{ fault = 'arrival-position'; error = '*arrival*finite*' }
    )) {
        Write-FixtureSpawn $GraphId $MarshId -Fault $Case.fault
        Assert-Import { param($R) $R.maps[0].error -like $Case.error -and $R.maps[1].status -eq 'compatible' } "Reject $($Case.fault) on the affected map and continue the other map."
    }
    Write-FixtureSpawn $GraphId $MarshId -Fault 'cross'
    Assert-Import { param($R) $R.maps[0].error -like '*cross-table*map*' -and $R.maps[1].error -like '*arrival*cross-table*' } 'A foreign cross-table cell fails its own navigation and the arrival that directly references it.'
    Write-FixtureSpawn $GraphId $MarshId -Fault 'patrol-edge'
    Assert-Import { param($R) $R.maps[0].error -like '*patrol*edge*unknown*' -and $R.maps[1].status -eq 'compatible' } 'A patrol edge must refer to existing point IDs.'
    Write-FixtureSpawn $GraphId $MarshId

    Write-FixtureRoutes -BadPath 'missing_drop'
    Assert-Import { param($R) $R.maps[0].error -like '*path*missing_drop*' } 'A declared teleport path must exist in the compiled patrol registry.'
    Write-FixtureRoutes
    $RouteConfig = Join-Path $Root 'configs/sr_teleport_sections.ltx'
    (Get-Content $RouteConfig) -replace '^reject_path = esc.*', 'reject_path = missing_reject' | Set-Content $RouteConfig
    Assert-Import { param($R) $R.maps[0].error -like '*reject_path*missing_reject*' -and $R.maps[1].status -eq 'compatible' } 'The cancellation path is checked independently of the drop path.'
    Write-FixtureRoutes

    (Get-Content $RouteConfig) -replace '^path = esc.*', "`$0`nposition = 0, 0, 0" | Set-Content $RouteConfig
    Assert-Import { param($R) $R.maps[0].error -like '*position*overrides*path*' -and $R.maps[1].status -eq 'compatible' } 'The runner cannot certify a configured path that the runtime would bypass in favor of a coordinate override.'
    Write-FixtureRoutes

    Remove-Item -LiteralPath (Join-Path $Root 'levels/k00_marsh/level.geom')
    Assert-Import { param($R) $R.maps[0].status -ceq 'compatible' -and $R.maps[1].error -like '*level.geom*' } 'A missing geometry file cannot pass and preserves the other map result.'
    Write-FixtureLevel $Names[1] $MarshId

    $Incomplete = Get-CoopAnomalyImportEvidence $Root $Names @($Routes[0])
    Assert-Result ($Incomplete.maps[0].status -eq 'compatible' -and $Incomplete.maps[1].error -like '*no configured arrival*') 'The checkpoint must cover a route from both selected maps.'

    $Definition = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'W0.json') | ConvertFrom-Json
    $ConfiguredRoutes = $Definition.CoopImport.routes
    Assert-Result ($ConfiguredRoutes.Count -eq 4 -and @($ConfiguredRoutes | Where-Object { $_.source -eq 'l01_escape' -and $_.destination -eq 'k00_marsh' }).Count -eq 2 -and
        @($ConfiguredRoutes | Where-Object { $_.source -eq 'k00_marsh' -and $_.destination -eq 'l01_escape' }).Count -eq 2) 'The Windows checkpoint declares both stock exits in each direction.'
    function Invoke-CheckpointStep([string] $Name, [string] $Program, [string[]] $Arguments, [string] $WorkingDirectory, [int] $Seconds) {
        Assert-Result ($Name -ceq 'extract-anomaly-maps' -and $Program -like '*xrCompress.exe' -and $Arguments[0] -ceq '-unpack-selected') 'The import path invokes the built archive extractor.'
        Assert-Result ($Arguments[3] -ceq 'levels/l01_escape/' -and $Arguments[4] -ceq 'levels/k00_marsh/' -and
            $Arguments[5] -ceq 'spawns/all.spawn' -and $Arguments[6] -ceq 'gamemtl.xr' -and $Arguments[7] -ceq 'configs/sr_teleport_sections.ltx' -and $Arguments[8] -ceq '--' -and
            $Arguments.Count -eq 11) 'Extraction selects both maps, the matched world spawn and materials from only the stock archives.'
        Assert-Result (Test-Path -LiteralPath (Join-Path $WorkingDirectory $Arguments[1]) -PathType Leaf) 'The extractor receives its isolated filesystem layout.'
        $Payload = New-Item -ItemType Directory -Path $Arguments[2]
        foreach ($Entry in 'levels', 'spawns', 'gamemtl.xr', 'configs') {
            Copy-Item -LiteralPath (Join-Path $Root $Entry) -Destination $Payload.FullName -Recurse
        }
    }
    $Probe = (New-Item -ItemType Directory -Path (Join-Path $Root 'workspace')).FullName
    $Report = @{}
    $FixtureConfig = @{ donor = $Definition.CoopImport.donor; maps = $Names; routes = $Routes; extractTimeoutSeconds = $Definition.CoopImport.extractTimeoutSeconds }
    $Outcome = Invoke-CoopAnomalyImport $Root $FixtureConfig $Probe (Join-Path $Probe 'bin')
    Assert-Result ($Outcome -ceq 'coop_anomaly_preflight_passed' -and $Report.import.evidence.maps.Count -eq 2 -and
        $Report.import.archives.Count -eq 2 -and $Report.import.stage -ceq 'binary preflight complete') 'The entry point stages both maps and reports the verified manifest.'
    Assert-Result (!(Test-Path -LiteralPath (Join-Path $Root 'gamedata'))) 'The donor filesystem remains untouched.'

    foreach ($Variant in @(@{ Wrong = $true; Error = '*spawn*graph*GUID*' }, @{ Wrong = $false; Error = '*chunk*boundary*' })) {
        Write-FixtureSpawn $(if ($Variant.Wrong) { $SpawnId } else { $GraphId }) $MarshId -Truncate:(!$Variant.Wrong)
        $Message = ''
        try { $null = Get-CoopAnomalyImportEvidence $Root $Names $Routes }
        catch { $Message = $_.Exception.Message }
        Assert-Result ($Message -like $Variant.Error) "Reject malformed shared input with $($Variant.Error). Received: $Message"
    }
}
finally { Remove-Item -LiteralPath $Root -Recurse -Force }

if ($Failures.Count) { throw ($Failures -join [Environment]::NewLine) }
Write-Host 'COOP-002 Anomaly import checks passed'

