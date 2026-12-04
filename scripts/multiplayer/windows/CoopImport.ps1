$CoopTravelConfig = 'configs/sr_teleport_sections.ltx'
. (Join-Path $PSScriptRoot 'CoopImportReferences.ps1')

function Read-CoopChunkIndex {
    param([IO.BinaryReader] $Reader, [string] $File, $Parent)

    $Stream = $Reader.BaseStream
    $End = $Stream.Length
    if ($Parent) {
        if ($Parent.compressed) { throw "$File uses unsupported chunk compression." }
        $Stream.Position = $Parent.start
        $End = $Parent.start + $Parent.size
    }
    $Chunks = @{}
    while ($Stream.Position -lt $End) {
        if ($End - $Stream.Position -lt 8) { throw "$File has a truncated chunk boundary." }
        $Tag = $Reader.ReadUInt32()
        $Size = $Reader.ReadUInt32()
        $Id = $Tag -band 0x7fffffff
        $Start = $Stream.Position
        if ($Size -gt $End - $Start) { throw "$File chunk $Id crosses the file boundary." }
        if ($Chunks.ContainsKey($Id)) { throw "$File has a duplicate chunk $Id." }
        $Chunks[$Id] = @{ start = $Start; size = $Size; compressed = ($Tag -ne $Id) }
        $Stream.Position += $Size
    }
    return $Chunks
}

function Read-CoopStringZ {
    param([IO.BinaryReader] $Reader, [long] $End, [string] $Field = 'spawn graph level name or section', [int] $Limit = 256)

    $Value = [Text.StringBuilder]::new()
    while ($Reader.BaseStream.Position -lt $End -and $Value.Length -le $Limit) {
        $Byte = $Reader.ReadByte()
        if ($Byte -eq 0) { return $Value.ToString() }
        $null = $Value.Append([char] $Byte)
    }
    throw "The $Field is unterminated or oversized."
}

function Get-CoopSpawnGraph {
    param([string] $Path)

    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $Stream = $Reader.BaseStream
        $Chunks = Read-CoopChunkIndex $Reader 'spawns/all.spawn'
        foreach ($Id in 0..4) {
            if (!$Chunks.ContainsKey([uint32] $Id) -or !$Chunks[[uint32] $Id].size) { throw "all.spawn is missing a nonempty chunk $Id." }
        }
        $Header = $Chunks[[uint32] 0]
        $Graph = $Chunks[[uint32] 4]
        if ($Header.compressed -or $Graph.compressed -or $Header.size -lt 44 -or $Graph.size -lt 28) {
            throw 'The all.spawn header or embedded graph has an unsupported layout.'
        }
        $Stream.Position = $Header.start
        $SpawnVersion = $Reader.ReadUInt32()
        $Stream.Position += 16
        $SpawnGraphGuid = [Convert]::ToHexString($Reader.ReadBytes(16))
        $SpawnCount = $Reader.ReadUInt32()
        $SpawnLevelCount = $Reader.ReadUInt32()

        $Stream.Position = $Graph.start
        $End = $Graph.start + $Graph.size
        $GraphVersion = $Reader.ReadByte()
        $VertexCount = $Reader.ReadUInt16()
        $EdgeCount = $Reader.ReadUInt32()
        $DeathPointCount = $Reader.ReadUInt32()
        $GraphGuid = [Convert]::ToHexString($Reader.ReadBytes(16))
        $LevelCount = $Reader.ReadByte()
        if ($SpawnVersion -ne 10 -or $GraphVersion -ne 10) { throw "Expected stock v10 Anomaly spawn and graph. Found versions $SpawnVersion and $GraphVersion." }
        if ($SpawnGraphGuid -cne $GraphGuid) { throw 'The all.spawn header and embedded graph GUID differ.' }
        if (!$SpawnCount -or !$VertexCount -or !$LevelCount) {
            throw 'The spawn graph has empty counts.'
        }
        $Levels = @{}
        $Ids = @{}
        for ($Index = 0; $Index -lt $LevelCount; ++$Index) {
            $Name = Read-CoopStringZ $Reader $End
            if ($End - $Stream.Position -lt 30) { throw 'Truncated spawn graph level record.' }
            $Stream.Position += 12
            $Id = $Reader.ReadByte()
            $null = Read-CoopStringZ $Reader $End
            if ($End - $Stream.Position -lt 16 -or !$Name -or $Levels.ContainsKey($Name) -or $Ids.ContainsKey($Id)) {
                throw 'Invalid or duplicate spawn graph level record.'
            }
            $Level = @{ id = $Id; guid = [Convert]::ToHexString($Reader.ReadBytes(16)); table = $null; anchors = [Collections.Generic.List[int]]::new() }
            $Levels[$Name] = $Level
            $Ids[$Id] = $Level
        }
        # Packed graph vertex, edge and death-point records precede the per-level tables in level-ID order.
        $VertexStart = $Stream.Position
        $EdgeStart = 42L * $VertexCount
        $EdgeEnd = $EdgeStart + 6L * $EdgeCount
        $TableOffset = $VertexStart + $EdgeEnd + 20L * $DeathPointCount
        if ($TableOffset -gt $End) { throw 'The spawn graph records exceed its chunk boundary.' }
        $VertexLevels = [byte[]]::new($VertexCount)
        $VertexNodes = [uint32[]]::new($VertexCount)
        $VertexEdgeOffsets = [uint32[]]::new($VertexCount)
        $VertexEdgeCounts = [byte[]]::new($VertexCount)
        for ($Index = 0; $Index -lt $VertexCount; ++$Index) {
            $Stream.Position += 24
            $Packed = $Reader.ReadUInt32()
            $LevelId = [byte] ($Packed -band 0xff)
            if (!$Ids.ContainsKey($LevelId)) { throw "Game graph vertex $Index references unknown map ID $LevelId." }
            $VertexLevels[$Index] = $LevelId
            $VertexNodes[$Index] = $Packed -shr 8
            $Ids[$LevelId].anchors.Add($Index)
            $Stream.Position += 4 # location types
            $VertexEdgeOffsets[$Index] = $Reader.ReadUInt32()
            $Stream.Position += 4 # death-point offset
            $VertexEdgeCounts[$Index] = $Reader.ReadByte()
            ++$Stream.Position # death-point count
        }
        $Stream.Position = $TableOffset
        foreach ($Level in $Levels.Values | Sort-Object -Property { $_.id }) {
            if ($End - $Stream.Position -lt 48) { throw 'Truncated embedded cross-table header.' }
            $Start = $Stream.Position
            $Size = $Reader.ReadUInt32()
            if ($Size -lt 48 -or $Size -gt $End - $Start) { throw 'An embedded cross-table exceeds its chunk boundary.' }
            $Level.table = @{
                size = $Size; version = $Reader.ReadUInt32(); nodes = $Reader.ReadUInt32(); vertices = $Reader.ReadUInt32()
                levelGuid = [Convert]::ToHexString($Reader.ReadBytes(16)); graphGuid = [Convert]::ToHexString($Reader.ReadBytes(16))
            }
            $Level.table.cellsStart = $Stream.Position
            $Level.table.end = $Start + $Size
            $Stream.Position = $Level.table.end
        }
        return @{
            guid = $GraphGuid; levels = $Levels; version = $GraphVersion; vertices = $VertexCount; spawnLevelCount = $SpawnLevelCount
            vertexLevels = $VertexLevels; vertexNodes = $VertexNodes; vertexStart = $VertexStart
            edgeStart = $EdgeStart; edgeEnd = $EdgeEnd; vertexEdgeOffsets = $VertexEdgeOffsets; vertexEdgeCounts = $VertexEdgeCounts
            patrolChunk = $Chunks[[uint32] 3]; entityChunk = $Chunks[[uint32] 1]
        }
    }
    finally { $Reader.Dispose() }
}

function Get-CoopImportFile {
    param([string] $Root, [string] $RelativePath)

    $File = Get-Item -LiteralPath (Join-Path $Root $RelativePath) -ErrorAction SilentlyContinue
    if ($File -isnot [IO.FileInfo] -or !$File.Length -or ($File.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Missing or empty regular input file $RelativePath."
    }
    [ordered] @{ path = $RelativePath; bytes = $File.Length; sha256 = (Get-FileHash -LiteralPath $File.FullName -Algorithm SHA256).Hash }
}

function Get-CoopLevelEvidence {
    param([string] $Root, [string] $Map, $Graph, [IO.BinaryReader] $SpawnReader)

    $Level = $Graph.levels[$Map]
    if (!$Level) { throw "The spawn graph does not contain $Map." }
    $Directory = "levels/$Map"
    $Files = @(foreach ($Name in 'level', 'level.ltx', 'level.geom', 'level.geomx', 'level.cform', 'level.ai') {
        Get-CoopImportFile $Root "$Directory/$Name"
    })

    foreach ($Name in 'level', 'level.geom', 'level.geomx') {
        $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead((Join-Path $Root "$Directory/$Name")))
        try {
            $Header = (Read-CoopChunkIndex $Reader $Name)[[uint32] 1]
            if (!$Header -or $Header.compressed -or $Header.size -ne 4) { throw "$Name has an invalid level header." }
            $Reader.BaseStream.Position = $Header.start
            $Version = $Reader.ReadUInt16()
            if ($Version -ne 14) { throw "$Name has level format version $Version. Expected 14." }
        }
        finally { $Reader.Dispose() }
    }

    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead((Join-Path $Root "$Directory/level.cform")))
    try {
        if ($Reader.BaseStream.Length -lt 36) { throw 'Truncated level.cform header.' }
        $CollisionVersion = $Reader.ReadUInt32()
        $Vertices = $Reader.ReadUInt32()
        $Faces = $Reader.ReadUInt32()
        if ($CollisionVersion -ne 4 -or !$Vertices -or !$Faces -or $Reader.BaseStream.Length -lt 36L + 12L * $Vertices + 16L * $Faces) {
            throw "level.cform has an unsupported version or invalid counts/size. Found version $CollisionVersion."
        }
    }
    finally { $Reader.Dispose() }

    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead((Join-Path $Root "$Directory/level.ai")))
    try {
        if ($Reader.BaseStream.Length -lt 56) { throw 'Truncated level.ai header.' }
        $Version = $Reader.ReadUInt32()
        $Count = $Reader.ReadUInt32()
        if ($Version -ne 10) { throw "level.ai version $Version is outside the stock Anomaly v10 probe." }
        if (!$Count -or $Count -gt 0x7fffff -or $Reader.BaseStream.Length -ne 56L + 23L * $Count) { throw 'level.ai node count does not match the file size.' }
        $Reader.BaseStream.Position = 40
        $Guid = [Convert]::ToHexString($Reader.ReadBytes(16))
        Test-CoopWalkLinks ($Reader.ReadBytes(23 * $Count)) $Count
    }
    finally { $Reader.Dispose() }

    $Table = $Level.table
    if ($Guid -cne $Level.guid -or $Guid -cne $Table.levelGuid -or $Graph.guid -cne $Table.graphGuid) {
        throw 'level.ai, graph level and embedded cross-table GUIDs must agree.'
    }
    if ($Table.version -ne 10 -or $Table.nodes -ne $Count -or $Table.vertices -ne $Graph.vertices -or $Table.size -ne 48L + 6L * $Count) {
        throw 'The embedded cross-table version, counts or payload size do not match the graph and level.ai.'
    }
    Test-CoopCrossTable $SpawnReader $Graph $Level
    $Edges = Test-CoopGameEdges $SpawnReader $Graph $Level
    [ordered] @{
        map = $Map; status = 'compatible'; error = $null; levelId = $Level.id; aiVersion = $Version; aiNodes = $Count; files = $Files
        navigation = [ordered] @{ crossTableCells = $Count; graphAnchors = $Level.anchors.Count; graphEdges = $Edges }
    }
}

function Get-CoopAnomalyImportEvidence {
    param([string] $InputRoot, [string[]] $MapNames, $Routes)

    $Files = @(foreach ($Path in 'spawns/all.spawn', 'gamemtl.xr', $CoopTravelConfig) { Get-CoopImportFile $InputRoot $Path })
    $SpawnPath = Join-Path $InputRoot 'spawns/all.spawn'
    $Graph = Get-CoopSpawnGraph $SpawnPath
    $Reader = [IO.BinaryReader]::new([IO.File]::OpenRead($SpawnPath))
    try {
        $Patrols = Read-CoopPatrols $Reader $Graph
        $Objects = Read-CoopRouteObjects $Reader $Graph.entityChunk $Routes
        $Travel = Read-CoopTravelConfig (Join-Path $InputRoot $CoopTravelConfig) $Routes
        $Maps = @(foreach ($Map in $MapNames) {
            try {
                $Evidence = Get-CoopLevelEvidence $InputRoot $Map $Graph $Reader
                $Evidence.patrols = Get-CoopMapPatrolEvidence $Reader $Graph.levels[$Map] $Patrols.paths
                $Evidence.arrivals = @(foreach ($Route in $Routes) {
                    if ($Route.source -ceq $Map) { Get-CoopArrivalEvidence $Reader $Graph $Route $Patrols.paths $Objects $Travel }
                })
                if (!$Evidence.arrivals.Count) { throw "Map $Map has no configured arrival route." }
                $Evidence
            }
            catch { [ordered] @{ map = $Map; status = 'incompatible'; error = $_.Exception.Message } }
        })
    }
    finally { $Reader.Dispose() }
    [ordered] @{
        graphVersion = $Graph.version; graphGuid = $Graph.guid; spawnLevelCount = $Graph.spawnLevelCount
        files = $Files; maps = $Maps; patrols = [ordered] @{ paths = $Patrols.paths.Count; unassignedPoints = $Patrols.unassignedPoints }
    }
}

function Get-CoopAnomalyArchives {
    param([string] $AnomalyRoot)

    $Database = Join-Path $AnomalyRoot 'db'
    $Stock = @(Get-ChildItem -LiteralPath $Database -ErrorAction Stop | Where-Object { $_.Name -ine 'mods' })
    $Files = @(foreach ($Entry in $Stock) {
        if ($Entry.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Use a physical stock content path for $($Entry.FullName)." }
        if ($Entry.PSIsContainer) { Get-ChildItem -LiteralPath $Entry.FullName -File -Recurse }
        else { $Entry }
    })
    $Archives = @($Files | Where-Object { $_.Extension -match '^\.x?db[0-9]*$' } | Sort-Object FullName)
    if (!$Archives.Count) { throw "No stock Anomaly database archives found under $Database." }
    foreach ($Archive in $Archives) {
        if (!$Archive.Length -or ($Archive.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Use a nonempty physical archive for $($Archive.FullName)."
        }
    }
    return $Archives
}

function Invoke-CoopAnomalyImport {
    param([string] $AnomalyRoot, $Config, [string] $Workspace, [string] $BinaryDirectory, [switch] $IncludeRenderTextures)

    $Report.import = [ordered] @{ donor = $Config.donor; stage = 'archive discovery'; archives = @(); evidence = $null }
    $Root = Get-Item -LiteralPath $AnomalyRoot
    if ($Root -isnot [IO.DirectoryInfo] -or ($Root.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Use a physical stock Anomaly 1.5.3 installation directory.'
    }
    $Archives = @(Get-CoopAnomalyArchives $Root.FullName)
    $Report.import.archives = @($Archives | ForEach-Object {
        [ordered] @{ path = [IO.Path]::GetRelativePath($Root.FullName, $_.FullName); bytes = $_.Length }
    })

    $Scratch = (New-Item -ItemType Directory -Path (Join-Path $Workspace 'import')).FullName
    $Layout = @'
$app_data_root$ = false | false | $fs_root$ | archive_logs\
$logs$ = false | false | $app_data_root$
$game_data$ = false | false | $fs_root$ | gamedata\
$game_levels$ = false | false | $game_data$ | levels\
$game_spawn$ = false | false | $game_data$ | spawns\
$game_config$ = false | false | $game_data$ | configs\
$level$ = false | false | $game_levels$
'@
    [IO.File]::WriteAllText((Join-Path $Scratch 'archive-layout.ltx'), $Layout, [Text.Encoding]::ASCII)
    $null = [IO.Directory]::CreateDirectory((Join-Path $Scratch 'gamedata'))
    $null = [IO.Directory]::CreateDirectory((Join-Path $Scratch 'archive_logs'))
    $Payload = Join-Path $Scratch 'native-inputs'
    $Select = @($Config.maps | ForEach-Object { "levels/$_/" }) + @('spawns/all.spawn', 'gamemtl.xr', $CoopTravelConfig)
    if ($IncludeRenderTextures) { $Select += 'textures/' }
    $Tool = Join-Path $BinaryDirectory 'xrCompress.exe'
    $Arguments = @('-unpack-selected', 'archive-layout.ltx', $Payload) + $Select + '--' + $Archives.FullName

    $Report.import.stage = 'selective extraction'
    $null = Invoke-CheckpointStep 'extract-anomaly-maps' $Tool $Arguments $Scratch $Config.extractTimeoutSeconds
    $Report.import.payloadDirectory = $Payload
    $Report.import.stage = 'binary preflight'
    $Report.import.evidence = Get-CoopAnomalyImportEvidence $Payload $Config.maps $Config.routes
    if ($Report.import.evidence.maps.status -contains 'incompatible') {
        throw 'Anomaly binary preflight rejected at least one map. See import.evidence.maps in report.json.'
    }
    $Report.import.stage = 'binary preflight complete'
    return 'coop_anomaly_preflight_passed'
}

