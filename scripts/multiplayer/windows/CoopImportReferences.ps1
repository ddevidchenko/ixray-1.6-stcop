function Get-CoopRequiredChunk {
    param($Chunks, [uint32] $Id, [string] $Label, [long] $Size = -1)

    $Chunk = $Chunks[$Id]
    if (!$Chunk -or $Chunk.compressed -or ($Size -ge 0 -and $Chunk.size -ne $Size)) {
        throw "$Label has a missing or unsupported chunk $Id."
    }
    return $Chunk
}

function Test-CoopWalkLinks {
    param([byte[]] $Bytes, [int] $Count)

    # NodeCompressed10 packs four consecutive 23-bit links at the start of each 23-byte node.
    $Mask = 0x7fffff
    $ByteOffsets = 0, 2, 5, 8
    $Shifts = 0, 7, 6, 5
    for ($Node = 0; $Node -lt $Count; ++$Node) {
        $Start = 23 * $Node
        for ($Slot = 0; $Slot -lt 4; ++$Slot) {
            $Link = ([BitConverter]::ToUInt32($Bytes, $Start + $ByteOffsets[$Slot]) -shr $Shifts[$Slot]) -band $Mask
            if ($Link -ne $Mask -and $Link -ge $Count) { throw "level.ai node $Node link $Slot ($Link) is outside the grid." }
        }
    }
}

function Test-CoopCrossTable {
    param([IO.BinaryReader] $Reader, $Graph, $Level)

    $Reader.BaseStream.Position = $Level.table.cellsStart
    $Bytes = $Reader.ReadBytes(6 * $Level.table.nodes)
    for ($Node = 0; $Node -lt $Level.table.nodes; ++$Node) {
        $Offset = 6 * $Node
        $Game = [BitConverter]::ToUInt16($Bytes, $Offset)
        $Distance = [BitConverter]::ToSingle($Bytes, $Offset + 2)
        if ($Game -ge $Graph.vertices -or $Graph.vertexLevels[$Game] -ne $Level.id) {
            throw "Cross-table node $Node references a game vertex ($Game) outside its map."
        }
        if (![single]::IsFinite($Distance) -or $Distance -lt 0) { throw "Cross-table node $Node has an invalid distance." }
    }
    if (!$Level.anchors.Count) { throw 'The map has no game graph anchors.' }
    foreach ($Game in $Level.anchors) {
        $Node = $Graph.vertexNodes[$Game]
        if ($Node -ge $Level.table.nodes) { throw "Game graph anchor $Game has a node ($Node) outside its map." }
        if ([BitConverter]::ToUInt16($Bytes, 6 * $Node) -ne $Game) {
            throw "Game graph anchor $Game at node $Node does not resolve back to itself in the cross-table."
        }
    }
}

function Test-CoopGameEdges {
    param([IO.BinaryReader] $Reader, $Graph, $Level)

    $Checked = 0
    foreach ($Vertex in $Level.anchors) {
        $Count = $Graph.vertexEdgeCounts[$Vertex]
        if (!$Count) { continue }
        $Offset = $Graph.vertexEdgeOffsets[$Vertex]
        if ($Offset -lt $Graph.edgeStart -or $Offset + 6L * $Count -gt $Graph.edgeEnd -or ($Offset - $Graph.edgeStart) % 6) {
            throw "Game graph vertex $Vertex has an invalid edge range."
        }
        $Reader.BaseStream.Position = $Graph.vertexStart + $Offset
        for ($Index = 0; $Index -lt $Count; ++$Index) {
            $Target = $Reader.ReadUInt16()
            $Distance = $Reader.ReadSingle()
            if ($Target -ge $Graph.vertices) { throw "Game graph vertex $Vertex edge refers to unknown vertex $Target." }
            if (![single]::IsFinite($Distance) -or $Distance -lt 0) { throw "Game graph edge $Vertex->$Target has an invalid distance." }
            ++$Checked
        }
    }
    return $Checked
}

function Get-CoopCrossTableVertex {
    param([IO.BinaryReader] $Reader, $Level, [uint32] $Node)

    $At = $Level.table.cellsStart + 6L * $Node
    if ($Node -ge $Level.table.nodes -or $At + 6 -gt $Level.table.end) { throw "Cross-table node $Node is outside the embedded table." }
    $Reader.BaseStream.Position = $At
    return $Reader.ReadUInt16()
}

function Read-CoopPatrols {
    param([IO.BinaryReader] $Reader, $Graph)

    $Stream = $Reader.BaseStream
    $Root = Read-CoopChunkIndex $Reader 'patrol registry' $Graph.patrolChunk
    $CountChunk = Get-CoopRequiredChunk $Root 0 'Patrol registry' 4
    $Stream.Position = $CountChunk.start
    $Count = $Reader.ReadUInt32()
    $Entries = Read-CoopChunkIndex $Reader 'patrol paths' (Get-CoopRequiredChunk $Root 1 'Patrol registry')
    if ($Entries.Count -ne $Count) { throw 'Patrol registry count differs from the number of paths.' }

    $Paths = @{}
    $Unassigned = 0
    for ([uint32] $Index = 0; $Index -lt $Count; ++$Index) {
        $PathChunks = Read-CoopChunkIndex $Reader "patrol path $Index" (Get-CoopRequiredChunk $Entries $Index 'Patrol paths')
        $NameChunk = Get-CoopRequiredChunk $PathChunks 0 "Patrol path $Index"
        $Stream.Position = $NameChunk.start
        $Name = Read-CoopStringZ $Reader ($NameChunk.start + $NameChunk.size) "patrol path $Index name"
        if (!$Name -or $Paths.ContainsKey($Name)) { throw "Invalid or duplicate patrol path name '$Name'." }

        $Path = Read-CoopChunkIndex $Reader "patrol $Name" (Get-CoopRequiredChunk $PathChunks 1 "Patrol path $Name")
        $Vertices = Read-CoopChunkIndex $Reader "patrol $Name points" (Get-CoopRequiredChunk $Path 1 "Patrol $Name")
        $Points = @{}
        foreach ($Record in $Vertices.Values) {
            $Parts = Read-CoopChunkIndex $Reader "patrol $Name point" $Record
            $Id = Get-CoopRequiredChunk $Parts 0 "Patrol $Name point ID" 4
            $Stream.Position = $Id.start
            $PointId = $Reader.ReadUInt32()
            if ($Points.ContainsKey($PointId)) { throw "Patrol $Name has duplicate point ID $PointId." }
            $Data = Get-CoopRequiredChunk $Parts 1 "Patrol $Name point $PointId"
            $Stream.Position = $Data.start
            $End = $Data.start + $Data.size
            $PointName = Read-CoopStringZ $Reader $End "patrol $Name point $PointId name"
            if ($End - $Stream.Position -ne 22) { throw "Patrol $Name point $PointId has an invalid payload size." }
            $X = $Reader.ReadSingle()
            $Y = $Reader.ReadSingle()
            $Z = $Reader.ReadSingle()
            $Stream.Position += 4 # flags
            $Node = $Reader.ReadUInt32()
            $Game = $Reader.ReadUInt16()
            $MapId = if ($Game -lt $Graph.vertices) { $Graph.vertexLevels[$Game] } else { ++$Unassigned; $null }
            $Points[$PointId] = @{
                name = $PointName; node = $Node; game = $Game; mapId = $MapId
                finite = [single]::IsFinite($X) -and [single]::IsFinite($Y) -and [single]::IsFinite($Z)
            }
        }

        $EdgeError = $null
        if ($Path.ContainsKey([uint32] 2)) {
            $Edges = Get-CoopRequiredChunk $Path 2 "Patrol $Name edges"
            $Stream.Position = $Edges.start
            $End = $Edges.start + $Edges.size
            while ($Stream.Position -lt $End) {
                if ($End - $Stream.Position -lt 8) { $EdgeError = 'truncated edge header'; break }
                $From = $Reader.ReadUInt32()
                $Links = $Reader.ReadUInt32()
                if (!$Links -or 8L * $Links -gt $End - $Stream.Position) { $EdgeError = 'invalid edge count'; break }
                for ($Link = 0; $Link -lt $Links; ++$Link) {
                    $To = $Reader.ReadUInt32()
                    $Weight = $Reader.ReadSingle()
                    if (!$Points.ContainsKey($From) -or !$Points.ContainsKey($To)) { $EdgeError = "edge $From->$To refers to an unknown point ID"; break }
                    if (![single]::IsFinite($Weight) -or $Weight -lt 0) { $EdgeError = "edge $From->$To has an invalid weight"; break }
                }
                if ($EdgeError) { break }
            }
        }
        $Paths[$Name] = @{ points = $Points; edgeError = $EdgeError }
    }
    return @{ paths = $Paths; unassignedPoints = $Unassigned }
}

function Get-CoopMapPatrolEvidence {
    param([IO.BinaryReader] $Reader, $Level, $Paths)

    $Evidence = [ordered] @{ checkedPoints = 0; unmappedPoints = 0; differingGraphPoints = 0 }
    foreach ($Name in ($Paths.Keys | Sort-Object)) {
        $Path = $Paths[$Name]
        foreach ($Point in $Path.points.Values) {
            if ($Point.mapId -ne $Level.id) { continue }
            if ($Path.edgeError) { throw "Patrol $Name $($Path.edgeError)." }
            if (!$Point.finite) { throw "Patrol $Name point $($Point.name) has a non-finite position." }
            if ($Point.node -eq [uint32]::MaxValue) { ++$Evidence.unmappedPoints; continue }
            if ($Point.node -ge $Level.table.nodes) { throw "Patrol $Name point $($Point.name) has a node ($($Point.node)) outside its map." }
            ++$Evidence.checkedPoints
            if ((Get-CoopCrossTableVertex $Reader $Level $Point.node) -ne $Point.game) { ++$Evidence.differingGraphPoints }
        }
    }
    return $Evidence
}

function Read-CoopRouteObject {
    param([IO.BinaryReader] $Reader, [long] $End, [string] $Name, [string] $Section)

    # CSE_Abstract packet header, followed by CSE_ALifeObject state.
    $Stream = $Reader.BaseStream
    if ($End - $Stream.Position -lt 48) { throw 'truncated spawn header' }
    $Stream.Position += 34
    $Flags = $Reader.ReadUInt16()
    $Version = $Reader.ReadUInt16()
    if (!($Flags -band 32) -or $Version -ne 128) { throw "unsupported stock spawn packet version $Version" }
    $Stream.Position += 4
    $ClientSize = $Reader.ReadUInt16()
    if ($End - $Stream.Position -lt $ClientSize + 22) { throw 'truncated spawn object state' }
    $Stream.Position += $ClientSize + 2 # client data and spawn ID
    $StateStart = $Stream.Position
    if ($Reader.ReadUInt16() -ne $End - $StateStart) { throw 'invalid spawn state size' }
    $Source = $Reader.ReadUInt16()
    $Result = @{ section = $Section; game = $Source; error = $null }
    if ($Section -eq 'space_restrictor') { return $Result }

    # The native level changer appends destination IDs, transform, level and editor point label.
    $Stream.Position += 16
    $null = Read-CoopStringZ $Reader $End "custom data for $Name" ([uint16]::MaxValue)
    if ($End - $Stream.Position -lt 9) { throw 'truncated level changer shape header' }
    $Stream.Position += 8 # story IDs
    $Shapes = $Reader.ReadByte()
    for ($Index = 0; $Index -lt $Shapes; ++$Index) {
        if ($Stream.Position -ge $End) { throw 'truncated level changer shape' }
        $Shape = $Reader.ReadByte()
        switch ($Shape) {
            0 { $Stream.Position += 16 } # sphere
            1 { $Stream.Position += 48 } # box matrix as four vectors
            default { throw "unsupported level changer shape $Shape" }
        }
    }
    if ($End - $Stream.Position -lt 34) { throw 'truncated level changer arrival' }
    $Stream.Position += 1 # restrictor type
    $Result.destinationGame = $Reader.ReadUInt16()
    $Result.destinationNode = $Reader.ReadUInt32()
    $Result.position = @(for ($Axis = 0; $Axis -lt 3; ++$Axis) { $Reader.ReadSingle() })
    $Angles = @(for ($Axis = 0; $Axis -lt 3; ++$Axis) { $Reader.ReadSingle() })
    foreach ($Value in $Result.position + $Angles) {
        if (![single]::IsFinite($Value)) { throw 'arrival transform must be finite' }
    }
    $Result.destinationLevel = Read-CoopStringZ $Reader $End "arrival level for $Name"
    $Result.arrivalLabel = Read-CoopStringZ $Reader $End "arrival label for $Name"
    if (!$Result.destinationLevel -or !$Result.arrivalLabel -or $Stream.Position -ge $End) { throw 'incomplete arrival metadata' }
    return $Result
}

function Read-CoopRouteObjects {
    param([IO.BinaryReader] $Reader, $EntityChunk, $Routes)

    $Wanted = @{}
    foreach ($Route in $Routes) {
        $Wanted[$Route.changer] = 'level_changer'
        $Wanted[$Route.restrictor] = 'space_restrictor'
    }
    $Objects = @{}
    $Stream = $Reader.BaseStream
    $Root = Read-CoopChunkIndex $Reader 'spawn entities' $EntityChunk
    $Entities = Read-CoopChunkIndex $Reader 'spawn entity records' (Get-CoopRequiredChunk $Root 1 'Spawn entities')
    foreach ($Entity in $Entities.Values) {
        $Parts = Read-CoopChunkIndex $Reader 'spawn entity' $Entity
        $Wrapper = Read-CoopChunkIndex $Reader 'spawn entity packet wrapper' (Get-CoopRequiredChunk $Parts 1 'Spawn entity')
        $Packet = Get-CoopRequiredChunk $Wrapper 0 'Spawn packet'
        $Stream.Position = $Packet.start
        $End = $Packet.start + $Packet.size
        if ($Packet.size -lt 6 -or $Reader.ReadUInt16() -ne $Packet.size - 2 -or $Reader.ReadUInt16() -ne 1) {
            throw 'Invalid M_SPAWN packet header or length in all.spawn.'
        }
        $Section = Read-CoopStringZ $Reader $End 'spawn object section'
        if ($Section -notin 'level_changer', 'space_restrictor') { continue }
        $Name = Read-CoopStringZ $Reader $End 'spawn object name'
        if (!$Wanted.ContainsKey($Name)) { continue }
        try {
            if ($Objects.ContainsKey($Name)) { throw 'duplicate object name' }
            if ($Section -cne $Wanted[$Name]) { throw "expected $($Wanted[$Name]), found $Section" }
            $Objects[$Name] = Read-CoopRouteObject $Reader $End $Name $Section
        }
        catch { $Objects[$Name] = @{ error = $_.Exception.Message } }
    }
    return $Objects
}

function Read-CoopTravelConfig {
    param([string] $Path, $Routes)

    $Sections = @{}
    foreach ($Route in $Routes) { $Sections[$Route.restrictor] = @{} }
    $Current = $null
    foreach ($Line in [IO.File]::ReadLines($Path, [Text.Encoding]::Latin1)) {
        $Text = ($Line -split ';', 2)[0].Trim()
        if ($Text -match '^\[([^\]]+)\]') {
            $Current = $Sections[$Matches[1]]
        }
        elseif ($null -ne $Current -and $Text -match '^(path|reject_path|position|reject)\s*=\s*(.*)$') {
            $Key = $Matches[1]
            if ($Key -in 'position', 'reject') {
                $PathKey = if ($Key -eq 'position') { 'path' } else { 'reject_path' }
                $Current.error = "$Key overrides the $PathKey reference"
                continue
            }
            if ($Current.ContainsKey($Key)) { $Current.error = "duplicate $Key entry" }
            $Current[$Key] = $Matches[2].Trim()
        }
    }
    return $Sections
}

function Get-CoopArrivalEvidence {
    param([IO.BinaryReader] $Reader, $Graph, $Route, $Paths, $Objects, $Travel)

    $Source = $Graph.levels[$Route.source]
    $Target = $Graph.levels[$Route.destination]
    $Name = $Route.changer
    foreach ($ObjectName in $Name, $Route.restrictor) {
        $Object = $Objects[$ObjectName]
        if (!$Object) { throw "Arrival $Name is missing source object $ObjectName." }
        if ($Object.error) { throw "Arrival $Name object ${ObjectName}: $($Object.error)." }
        if ($Object.game -ge $Graph.vertices -or $Graph.vertexLevels[$Object.game] -ne $Source.id) {
            throw "Arrival $Name object $ObjectName does not belong to source map $($Route.source)."
        }
    }
    $Changer = $Objects[$Name]
    $Game = $Changer.destinationGame
    $Node = $Changer.destinationNode
    if (!$Target -or $Changer.destinationLevel -cne $Route.destination -or $Game -ge $Graph.vertices -or
        $Graph.vertexLevels[$Game] -ne $Target.id) { throw "Arrival $Name does not reference destination map $($Route.destination)." }
    if ($Node -ge $Target.table.nodes) { throw "Arrival $Name node $Node is outside destination map $($Route.destination)." }
    if ((Get-CoopCrossTableVertex $Reader $Target $Node) -ne $Game) { throw "Arrival $Name does not match the destination cross-table." }

    $Config = $Travel[$Route.restrictor]
    if ($Config.ContainsKey('error')) { throw "Arrival $Name teleport configuration: $($Config.error)." }
    $Result = [ordered] @{
        changer = $Name; restrictor = $Route.restrictor; destination = $Route.destination
        gameVertex = $Game; levelNode = $Node; position = $Changer.position; compiledLabel = $Changer.arrivalLabel
    }
    foreach ($Key in 'path', 'reject_path') {
        $PathName = $Config[$Key]
        if (!$PathName -or !$Paths.ContainsKey($PathName)) { throw "Arrival $Name has a missing $Key patrol path '$PathName'." }
        $Path = $Paths[$PathName]
        if ($Path.edgeError) { throw "Arrival $Name patrol ${PathName}: $($Path.edgeError)." }
        if (!$Path.points.ContainsKey([uint32] 0)) { throw "Arrival $Name patrol $PathName has no starting point." }
        foreach ($Point in $Path.points.Values) {
            if ($null -eq $Point.mapId -or $Point.node -eq [uint32]::MaxValue) { throw "Arrival $Name patrol $PathName has an unmapped point." }
            if ($Point.mapId -ne $Source.id) { throw "Arrival $Name patrol $PathName refers outside its source map." }
            if (!$Point.finite -or (Get-CoopCrossTableVertex $Reader $Source $Point.node) -ne $Point.game) {
                throw "Arrival $Name patrol $PathName has an invalid position or cross-table reference."
            }
        }
        $Result[$Key] = $PathName
    }
    return $Result
}

